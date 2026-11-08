#include "resample.h"

#include <soxr.h>

#include <cmath>
#include <cstring>

namespace xkl::io {
namespace {

// soxr_version() returns "libsoxr-x.y.z"; we want "soxr/x.y.z".
std::string ShortVersion() {
    const char* v = soxr_version();
    if (v == nullptr) return "soxr/unknown";
    const char* dash = std::strrchr(v, '-');
    return std::string("soxr/") + (dash != nullptr ? dash + 1 : v);
}

}  // namespace

std::string ResamplerVersion() { return ShortVersion(); }

ResampleResult Resample(const std::int16_t* in, std::int64_t frames,
                        int from_rate_hz, int to_rate_hz) {
    ResampleResult r;

    if (in == nullptr || frames <= 0) {
        r.error = "no input samples";
        return r;
    }
    if (from_rate_hz <= 0 || to_rate_hz <= 0) {
        r.error = "invalid rate";
        return r;
    }

    if (from_rate_hz == to_rate_hz) {
        r.samples.assign(in, in + frames);
        r.rate_hz   = from_rate_hz;
        r.resampler = "none";
        r.ok        = true;
        return r;
    }

    const double ratio = static_cast<double>(to_rate_hz) / from_rate_hz;
    // +2 for the rounding slack soxr's own examples allow.
    const std::size_t out_max =
        static_cast<std::size_t>(std::ceil(frames * ratio)) + 2;
    r.samples.resize(out_max);

    // int16 in and out: the legacy analysis is an int16 pipeline throughout,
    // so converting to float and back would add a quantisation step that is
    // not in the original signal path.
    soxr_io_spec_t io = soxr_io_spec(SOXR_INT16_I, SOXR_INT16_I);

    // SOXR_NO_DITHER, and this is not optional here.
    //
    // soxr applies TPDF dither by default, and ONLY when the output type is
    // int16 - so choosing int16 out to avoid a quantisation step silently
    // opted into a randomised one. Its RNG is per-thread, which makes the
    // output differ between concurrent calls: measured 8 distinct results
    // from 8 threads, differing by one LSB from about sample 6 onward.
    //
    // Dither is right for audio someone listens to, because it decorrelates
    // quantisation error into noise. It is wrong for measurement. It would
    // make xkl.pcm.sha256 - the field V2.1 says "turns probably reproducible
    // into verifiable" - vary between identical requests, which is worse than
    // publishing no digest at all.
    io.flags = SOXR_NO_DITHER;

    // VHQ, and explicit: soxr_oneshot defaults to SOXR_LQ, which is a cubic
    // interpolator - fine for audio playback, not for something whose output
    // is measured.
    soxr_quality_spec_t q = soxr_quality_spec(SOXR_VHQ, 0);

    // One thread. soxr will otherwise use OpenMP and spawn a pool per call,
    // which under Drogon means every concurrent request multiplying threads.
    soxr_runtime_spec_t rt = soxr_runtime_spec(1);

    std::size_t idone = 0, odone = 0;
    soxr_error_t err = soxr_oneshot(
        from_rate_hz, to_rate_hz, /*num_channels=*/1,
        in, static_cast<std::size_t>(frames), &idone,
        r.samples.data(), out_max, &odone,
        &io, &q, &rt);

    if (err != nullptr) {
        r.samples.clear();
        r.error = std::string("soxr: ") + err;
        return r;
    }
    if (idone != static_cast<std::size_t>(frames)) {
        r.samples.clear();
        r.error = "soxr consumed " + std::to_string(idone) + " of " +
                  std::to_string(frames) + " input samples";
        return r;
    }

    r.samples.resize(odone);
    r.rate_hz   = to_rate_hz;
    r.resampler = ShortVersion() + "/VHQ";
    r.ok        = true;
    return r;
}

}  // namespace xkl::io
