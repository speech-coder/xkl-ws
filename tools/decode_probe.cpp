// Decode a waveform and report what came out, as CSV on stdout.
//
// Exists so tests/python can exercise src/io/audio_decode across every
// container format without linking C++ - the same pattern characterize uses.
//
//   ./decode_probe <wavfile> [<wavfile> ...]
//   ./decode_probe --pcm <out.raw> <wavfile> [target_rate_hz]
//
// --pcm writes the decoded samples as raw int16 little-endian, so a test can
// read them with numpy and compute an independent answer. Python cannot decode
// these files itself: the native Klatt container defeats the stdlib wave
// module, which is the reason audio_decode exists.
//
// Prints one row per file. Exits non-zero if any file failed to decode.
#include <cstdint>
#include <cstdio>
#include <string>

#include "audio_decode.h"
#include "resample.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <wavfile> [<wavfile> ...]\n"
                             "       %s --pcm <out.raw> <wavfile>\n",
                     argv[0], argv[0]);
        return 2;
    }

    if (std::string(argv[1]) == "--pcm") {
        if (argc != 4 && argc != 5) {
            std::fprintf(stderr,
                "usage: %s --pcm <out.raw> <wavfile> [target_rate_hz]\n", argv[0]);
            return 2;
        }
        const xkl::io::DecodeResult r = xkl::io::DecodeFile(argv[3]);
        if (!r.ok) {
            std::fprintf(stderr, "decode failed: %s\n", r.error.c_str());
            return 1;
        }
        // C16: native rate by default; resample only when asked.
        const int target = (argc == 5) ? std::atoi(argv[4]) : r.sample_rate_hz;
        const xkl::io::ResampleResult rs = xkl::io::Resample(
            r.samples.data(), r.frames, r.sample_rate_hz, target);
        if (!rs.ok) {
            std::fprintf(stderr, "resample failed: %s\n", rs.error.c_str());
            return 1;
        }

        std::FILE* out = std::fopen(argv[2], "wb");
        if (out == nullptr) {
            std::fprintf(stderr, "cannot write %s\n", argv[2]);
            return 1;
        }
        std::fwrite(rs.samples.data(), sizeof(std::int16_t),
                    rs.samples.size(), out);
        std::fclose(out);
        std::printf("container,%s\ncapture_rate_hz,%d\nrate_hz,%d\n"
                    "frames,%zu\nresampler,%s\n",
                    xkl::io::ContainerName(r.container), r.sample_rate_hz,
                    rs.rate_hz, rs.samples.size(), rs.resampler.c_str());
        return 0;
    }

    std::printf("path,ok,container,rate_hz,frames,first,last,error\n");
    int failures = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string path = argv[i];
        const xkl::io::DecodeResult r = xkl::io::DecodeFile(path);

        if (!r.ok) {
            ++failures;
            std::printf("%s,false,%s,0,0,0,0,%s\n", path.c_str(),
                        xkl::io::ContainerName(r.container), r.error.c_str());
            continue;
        }
        std::printf("%s,true,%s,%d,%lld,%d,%d,\n", path.c_str(),
                    xkl::io::ContainerName(r.container), r.sample_rate_hz,
                    static_cast<long long>(r.frames),
                    static_cast<int>(r.samples.front()),
                    static_cast<int>(r.samples.back()));
    }
    return failures == 0 ? 0 : 1;
}
