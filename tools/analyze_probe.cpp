// Decode a waveform, run the energy analyzer, write Arrow. The M2 chain
// end to end, minus HTTP.
//
//   ./analyze_probe <wavfile> <outdir> [window_ms] [hop_ms] [resample_to_hz]
//
// Per C16 the default is the source's native rate; resample_to is explicit.
//
// Prints the manifest to stdout as CSV. The layer goes to
// <outdir>/energy.rms.v1.arrow.
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>

#include "analyzers/energy.h"
#include "arrow_sink.h"
#include "csv_sink.h"
#include "audio_decode.h"
#include "resample.h"
#include "digest.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr,
            "usage: %s <wavfile> <outdir> [window_ms] [hop_ms]\n", argv[0]);
        return 2;
    }
    const std::string path = argv[1];
    const std::string outdir = argv[2];

    xkl::analysis::EnergyParams p;
    if (argc > 3) p.window_ms = std::atof(argv[3]);
    if (argc > 4) p.hop_ms    = std::atof(argv[4]);
    const int resample_to = (argc > 5) ? std::atoi(argv[5]) : 0;

    const xkl::io::DecodeResult d = xkl::io::DecodeFile(path);
    if (!d.ok) {
        std::fprintf(stderr, "decode failed: %s\n", d.error.c_str());
        return 1;
    }

    // C16: native unless asked otherwise.
    const int target = (resample_to > 0) ? resample_to : d.sample_rate_hz;
    const xkl::io::ResampleResult rs = xkl::io::Resample(
        d.samples.data(), d.frames, d.sample_rate_hz, target);
    if (!rs.ok) {
        std::fprintf(stderr, "resample failed: %s\n", rs.error.c_str());
        return 1;
    }

    xkl::analysis::SourceInfo src;
    src.source_uri           = "file://" + path;
    src.source_sha256        = xkl::io::Sha256File(path);
    src.capture_rate_hz      = d.sample_rate_hz;
    src.container            = xkl::io::ContainerName(d.container);
    // No resampling yet: the canonical rate is the source rate, and the
    // resampler field says so rather than being left empty. When the versioned
    // resampler lands this becomes e.g. "soxr/0.1.3/VHQ" (V2.1).
    src.pcm_sample_rate      = rs.rate_hz;
    src.pcm_duration_samples = static_cast<std::int64_t>(rs.samples.size());
    // Digest the canonical PCM as analysed, not the container: it is the
    // signal a consumer needs to prove it has (V2.1). With resampler "none"
    // these differ only by the header, but once a resampler is in the chain
    // the PCM digest is the only thing that pins what was analysed.
    src.pcm_sha256 = xkl::io::Sha256Bytes(
        rs.samples.data(), rs.samples.size() * sizeof(std::int16_t));
    src.resampler            = rs.resampler;

    // Both encodings from ONE analyzer run, so a mismatch can only be the
    // encoding and never a difference between two runs.
    xkl::analysis::ArrowLayerSink sink(outdir, src);
    xkl::analysis::CsvLayerSink   csv(outdir);
    xkl::analysis::TeeLayerSink   tee;
    tee.Add(&sink);
    tee.Add(&csv);

    xkl::analysis::RunEnergy(rs.samples.data(),
                             static_cast<std::int64_t>(rs.samples.size()),
                             rs.rate_hz, p, tee);

    if (!csv.error().empty()) {
        std::fprintf(stderr, "csv sink failed: %s\n", csv.error().c_str());
        return 1;
    }
    if (!sink.error().empty()) {
        std::fprintf(stderr, "sink failed: %s\n", sink.error().c_str());
        return 1;
    }

    std::printf("key,value\n");
    std::printf("container,%s\n", src.container.c_str());
    std::printf("capture_rate_hz,%d\n", src.capture_rate_hz);
    std::printf("pcm_sample_rate,%d\n", src.pcm_sample_rate);
    std::printf("duration_samples,%lld\n",
                static_cast<long long>(src.pcm_duration_samples));
    std::printf("duration_s,%.4f\n",
                static_cast<double>(src.pcm_duration_samples) /
                src.pcm_sample_rate);
    std::printf("resampler,%s\n", src.resampler.c_str());
    std::printf("layer,energy.rms.v1\n");
    std::printf("frames,%lld\n",
                static_cast<long long>(sink.frames_written()));
    return 0;
}
