#include "energy.h"

#include <cmath>
#include <string>

namespace xkl::analysis {

std::int64_t EnergyWindowSamples(const EnergyParams& p, int rate) {
    return static_cast<std::int64_t>(p.window_ms * rate / 1000.0 + 0.5);
}
std::int64_t EnergyHopSamples(const EnergyParams& p, int rate) {
    return static_cast<std::int64_t>(p.hop_ms * rate / 1000.0 + 0.5);
}

bool RunEnergy(const AnalysisCtx& ctx, const EnergyParams& p,
               const std::string& layer_id, LayerSink& sink,
               std::string* error) {
    const std::int64_t win = EnergyWindowSamples(p, ctx.sample_rate_hz);
    const std::int64_t hop = EnergyHopSamples(p, ctx.sample_rate_hz);
    if (win <= 0 || hop <= 0) { *error = "window or hop resolves to 0 samples"; return false; }
    if (ctx.total_frames <= 0) { *error = "no signal"; return false; }

    LayerSpec spec;
    spec.layer_id       = layer_id;
    spec.type           = "energy";
    spec.dim            = 1;
    spec.hop_samples    = hop;
    spec.window_samples = win;
    sink.BeginLayer(spec);

    const std::int64_t half     = win / 2;
    const std::int64_t range_to = ctx.RangeEnd();

    // The grid is absolute: frame k is centred at k*hop from sample 0 of the
    // SOURCE, whatever range was asked for. So the first frame to emit is the
    // first grid point at or after range_from - not range_from itself.
    std::int64_t k = (ctx.range_from + hop - 1) / hop;
    if (ctx.range_from <= 0) k = 0;

    for (; k * hop < range_to && k * hop < ctx.total_frames; ++k) {
        const std::int64_t centre = k * hop;
        const std::int64_t lo = centre - half;

        double sum_sq = 0.0;
        for (std::int64_t i = lo; i < lo + win; ++i) {
            std::int16_t v = 0;
            if (!ctx.Sample(i, &v)) {
                // Inside the signal but outside the span: the planner did not
                // widen enough. Failing here is the point - padding instead
                // would make this frame differ from the same frame computed
                // whole-file, which is precisely the seam the
                // range-equivalence property forbids.
                *error = "span does not cover sample " + std::to_string(i) +
                         " needed by frame " + std::to_string(k) +
                         "; context_samples too small";
                return false;
            }
            sum_sq += static_cast<double>(v) * static_cast<double>(v);
        }
        const double rms = std::sqrt(sum_sq / static_cast<double>(win));

        // dB relative to full scale, floored at -100: silence would be -inf,
        // and -100 is a real value a consumer can plot, distinct from anything
        // the signal can produce.
        std::int32_t db = -100;
        if (rms > 0.0) {
            const double d = 20.0 * std::log10(rms / 32768.0);
            db = static_cast<std::int32_t>(d < -100.0 ? -100.0 : std::lround(d));
        }
        sink.EmitFrame(centre, &db, 1);
    }
    sink.EndLayer();
    return true;
}

}  // namespace xkl::analysis
