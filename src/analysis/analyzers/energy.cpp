#include "energy.h"

#include <cmath>

namespace xkl::analysis {

void RunEnergy(const std::int16_t* samples, std::int64_t frames,
               int sample_rate_hz, const EnergyParams& p, LayerSink& sink) {
    const std::int64_t win = static_cast<std::int64_t>(
        p.window_ms * sample_rate_hz / 1000.0 + 0.5);
    const std::int64_t hop = static_cast<std::int64_t>(
        p.hop_ms * sample_rate_hz / 1000.0 + 0.5);
    if (win <= 0 || hop <= 0 || frames <= 0) return;

    LayerSpec spec;
    spec.layer_id       = "energy.rms.v1";
    spec.type           = "energy";
    spec.dim            = 1;
    spec.hop_samples    = hop;
    spec.window_samples = win;
    sink.BeginLayer(spec);

    const std::int64_t half = win / 2;

    // Frame k is centred at k*hop, from sample 0 - the absolute grid. A frame
    // is emitted while its centre is inside the signal, so the grid does not
    // depend on where the signal happens to end.
    for (std::int64_t k = 0; k * hop < frames; ++k) {
        const std::int64_t centre = k * hop;
        const std::int64_t lo = centre - half;
        const std::int64_t hi = lo + win;

        // Edge frames are zero-padded rather than skipped or shortened.
        // Shortening would make a frame's value depend on its position in the
        // file, which breaks the range-equivalence property M3 tests: the same
        // absolute frame must produce the same number whether it was computed
        // from a whole-file request or a windowed one.
        double sum_sq = 0.0;
        for (std::int64_t i = lo; i < hi; ++i) {
            if (i < 0 || i >= frames) continue;
            const double v = static_cast<double>(samples[i]);
            sum_sq += v * v;
        }
        const double rms = std::sqrt(sum_sq / static_cast<double>(win));

        // dB relative to full scale. Silence would be -inf, so it is floored
        // at -100 dB: a real reading a consumer can plot, and distinct from
        // any value the signal can actually produce.
        std::int32_t db = -100;
        if (rms > 0.0) {
            const double d = 20.0 * std::log10(rms / 32768.0);
            db = static_cast<std::int32_t>(d < -100.0 ? -100.0
                                                      : std::lround(d));
        }
        sink.EmitFrame(centre, &db, 1);
    }
    sink.EndLayer();
}

}  // namespace xkl::analysis
