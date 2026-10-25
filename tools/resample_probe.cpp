// Raw int16 in, raw int16 out, at a new rate.
//
//   ./resample_probe <in.raw> <from_hz> <to_hz> <out.raw>
//
// Deliberately raw PCM rather than a container: this exercises the resampler
// alone, so a failure cannot be a decode problem wearing a disguise.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "resample.h"

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr,
            "usage: %s <in.raw> <from_hz> <to_hz> <out.raw>\n", argv[0]);
        return 2;
    }
    const int from_hz = std::atoi(argv[2]);
    const int to_hz   = std::atoi(argv[3]);

    std::FILE* in = std::fopen(argv[1], "rb");
    if (in == nullptr) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    std::fseek(in, 0, SEEK_END);
    const long bytes = std::ftell(in);
    std::fseek(in, 0, SEEK_SET);
    std::vector<std::int16_t> samples(bytes / sizeof(std::int16_t));
    if (std::fread(samples.data(), sizeof(std::int16_t), samples.size(), in)
        != samples.size()) {
        std::fprintf(stderr, "short read\n"); std::fclose(in); return 1;
    }
    std::fclose(in);

    const xkl::io::ResampleResult r = xkl::io::Resample(
        samples.data(), static_cast<std::int64_t>(samples.size()),
        from_hz, to_hz);
    if (!r.ok) { std::fprintf(stderr, "resample failed: %s\n", r.error.c_str()); return 1; }

    std::FILE* out = std::fopen(argv[4], "wb");
    if (out == nullptr) { std::fprintf(stderr, "cannot write %s\n", argv[4]); return 1; }
    std::fwrite(r.samples.data(), sizeof(std::int16_t), r.samples.size(), out);
    std::fclose(out);

    std::printf("resampler,%s\nin_frames,%zu\nout_frames,%zu\nrate_hz,%d\n",
                r.resampler.c_str(), samples.size(), r.samples.size(), r.rate_hz);
    return 0;
}
