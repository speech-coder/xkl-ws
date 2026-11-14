// Decode a waveform, run the energy analyzer, write Arrow. The M2 chain
// end to end, minus HTTP.
//
//   ./analyze_probe <wavfile> <outdir> [window_ms] [hop_ms] [resample_to_hz] [t0_ms] [t1_ms]
//
// Per C16 the default is the source's native rate; resample_to is explicit.
//
// Prints the manifest to stdout as CSV. The layer goes to
// <outdir>/energy.rms.v1.arrow.
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>

#include <json/json.h>

#include <sstream>
#include <vector>

#include "arrow_sink.h"
#include "planner.h"
#include "registry.h"
#include "span.h"
#include "csv_sink.h"
#include "audio_decode.h"
#include "resample.h"
#include "digest.h"

int main(int argc, char** argv) {
    // Analyzers are looked up by type, exactly as POST /analyze will resolve
    // the `analyses` array. Registration is explicit rather than a static
    // initialiser - see the note in registry.h.
    xkl::analysis::Registry registry;
    xkl::analysis::RegisterBuiltinAnalyzers(registry);

    // Plan only: no file, no analysis. Lets the offline suite test dependency
    // expansion, ordering and the content-addressed keys, which are core logic
    // and should not be reachable only through a running service.
    if (argc == 5 && std::string(argv[1]) == "--plan") {
        const std::string source_key = argv[2];
        const int rate = std::atoi(argv[3]);

        Json::Value analyses;
        Json::CharReaderBuilder rb;
        std::string jerr;
        std::istringstream in(argv[4]);
        if (!Json::parseFromStream(rb, in, &analyses, &jerr) ||
            !analyses.isArray()) {
            std::fprintf(stderr, "analyses must be a JSON array: %s\n",
                         jerr.c_str());
            return 2;
        }
        std::vector<xkl::analysis::Request> requested;
        for (const Json::Value& a : analyses) {
            xkl::analysis::Request r;
            r.type   = a["type"].asString();
            r.params = a.isMember("params") ? a["params"]
                                            : Json::Value(Json::objectValue);
            requested.push_back(std::move(r));
        }

        const xkl::analysis::Plan plan = xkl::analysis::PlanRequest(
            registry, requested, source_key, rate);
        if (!plan.ok()) {
            std::fprintf(stderr, "%s\n", plan.error.c_str());
            return 1;
        }
        std::printf("order,type,layer_id,key,emits_layer\n");
        int i = 0;
        for (const auto& n : plan.nodes) {
            std::printf("%d,%s,%s,%s,%s\n", i++, n.type.c_str(),
                        n.layer_id.c_str(), n.key.c_str(),
                        n.emits_layer ? "true" : "false");
        }
        std::printf("max_context,%lld\n",
                    static_cast<long long>(plan.max_context));
        return 0;
    }

    if (argc == 2 && std::string(argv[1]) == "--capabilities") {
        Json::StreamWriterBuilder w;
        w["indentation"] = "  ";
        std::printf("%s\n",
            Json::writeString(w, registry.Capabilities()).c_str());
        return 0;
    }

    if (argc < 3) {
        std::fprintf(stderr,
            "usage: %s <wavfile> <outdir> [window_ms] [hop_ms]\n", argv[0]);
        return 2;
    }
    const std::string path = argv[1];
    const std::string outdir = argv[2];

    Json::Value params;
    if (argc > 3) params["window_ms"] = std::atof(argv[3]);
    if (argc > 4) params["hop_ms"]    = std::atof(argv[4]);
    const int resample_to = (argc > 5) ? std::atoi(argv[5]) : 0;
    const double t0_ms = (argc > 6) ? std::atof(argv[6]) : -1.0;
    const double t1_ms = (argc > 7) ? std::atof(argv[7]) : -1.0;

    const xkl::analysis::AnalyzerSpec* spec = registry.Find("energy");
    if (spec == nullptr) {
        std::fprintf(stderr, "no analyzer registered for 'energy'\n");
        return 1;
    }
    std::string perr;
    xkl::analysis::ParamsPtr parsed = spec->parse(params, &perr);
    if (parsed == nullptr) {
        std::fprintf(stderr, "invalid parameters: %s\n", perr.c_str());
        return 2;
    }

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

    xkl::analysis::AnalysisCtx ctx;
    ctx.samples        = rs.samples.data();
    ctx.frames         = static_cast<std::int64_t>(rs.samples.size());
    ctx.sample_rate_hz = rs.rate_hz;
    const std::int64_t total = static_cast<std::int64_t>(rs.samples.size());
    const std::int64_t context = spec->context_samples(*parsed, rs.rate_hz);
    const std::int64_t from = (t0_ms >= 0.0)
        ? xkl::analysis::MsToSamples(t0_ms, rs.rate_hz) : 0;
    const std::int64_t to = (t1_ms >= 0.0)
        ? xkl::analysis::MsToSamples(t1_ms, rs.rate_hz) : 0;
    const xkl::analysis::ResolvedRange rr =
        xkl::analysis::ResolveRange(from, to, total, context);

    ctx.samples        = rs.samples.data() + rr.span_first;
    ctx.frames         = rr.span_frames;
    ctx.first_sample   = rr.span_first;
    ctx.total_frames   = total;
    ctx.range_from     = rr.from;
    ctx.range_to       = rr.to;

    std::string rerr;
    if (!spec->run(ctx, *parsed, tee, &rerr)) {
        std::fprintf(stderr, "analysis failed: %s\n", rerr.c_str());
        return 1;
    }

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
    std::printf("layer,%s\n", spec->layer_id(*parsed, rs.rate_hz).c_str());
    std::printf("range_from,%lld\n", static_cast<long long>(rr.from));
    std::printf("range_to,%lld\n", static_cast<long long>(rr.to));
    std::printf("span_first,%lld\n", static_cast<long long>(rr.span_first));
    std::printf("span_frames,%lld\n", static_cast<long long>(rr.span_frames));
    std::printf("context_samples,%lld\n",
                static_cast<long long>(
                    spec->context_samples(*parsed, rs.rate_hz)));
    std::printf("frames,%lld\n",
                static_cast<long long>(sink.frames_written()));
    return 0;
}
