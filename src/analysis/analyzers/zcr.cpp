// zero-crossing.rate.v1 - zero crossings per frame, int32.
//
// A second analyzer, so the planner has something to plan and the
// shared-decode claim has something to share. Trivial by design: the point of
// M3 is the DAG, not the DSP.
#include <cstdint>
#include <string>

#include "registry.h"
#include "span.h"

namespace xkl::analysis {
namespace {

struct ZcrParams : Params {
    double window_ms = 25.0;
    double hop_ms    = 10.0;
};

std::int64_t WinSamples(const ZcrParams& p, int rate) {
    return static_cast<std::int64_t>(p.window_ms * rate / 1000.0 + 0.5);
}
std::int64_t HopSamples(const ZcrParams& p, int rate) {
    return static_cast<std::int64_t>(p.hop_ms * rate / 1000.0 + 0.5);
}

ParamsPtr ParseZcr(const Json::Value& v, std::string* error) {
    auto p = std::make_unique<ZcrParams>();
    if (v.isMember("window_ms")) {
        if (!v["window_ms"].isNumeric()) { *error = "window_ms must be a number"; return nullptr; }
        p->window_ms = v["window_ms"].asDouble();
    }
    if (v.isMember("hop_ms")) {
        if (!v["hop_ms"].isNumeric()) { *error = "hop_ms must be a number"; return nullptr; }
        p->hop_ms = v["hop_ms"].asDouble();
    }
    if (p->window_ms <= 0.0 || p->window_ms > 1000.0) {
        *error = "window_ms out of range (0, 1000]"; return nullptr;
    }
    if (p->hop_ms <= 0.0 || p->hop_ms > p->window_ms) {
        *error = "hop_ms must be in (0, window_ms]"; return nullptr;
    }
    return p;
}

std::string ZcrLayerId(const Params& p, int rate) {
    const auto& z = static_cast<const ZcrParams&>(p);
    return "zero-crossing.rate.v1"
           ".w" + std::to_string(WinSamples(z, rate)) +
           ".h" + std::to_string(HopSamples(z, rate));
}

std::int64_t ZcrContext(const Params& p, int rate) {
    return WinSamples(static_cast<const ZcrParams&>(p), rate) / 2 + 1;
}

bool RunZcr(const AnalysisCtx& ctx, const Params& p, LayerSink& sink,
            std::string* error) {
    const auto& z = static_cast<const ZcrParams&>(p);
    const std::int64_t win = WinSamples(z, ctx.sample_rate_hz);
    const std::int64_t hop = HopSamples(z, ctx.sample_rate_hz);
    if (win <= 1 || hop <= 0) { *error = "window or hop too small"; return false; }

    LayerSpec spec;
    spec.layer_id       = ZcrLayerId(p, ctx.sample_rate_hz);
    spec.type           = "zcr";
    spec.dim            = 1;
    spec.hop_samples    = hop;
    spec.window_samples = win;
    sink.BeginLayer(spec);

    const std::int64_t half = win / 2;
    const std::int64_t range_to = ctx.RangeEnd();

    std::int64_t k = (ctx.range_from + hop - 1) / hop;
    if (ctx.range_from <= 0) k = 0;

    for (; k * hop < range_to && k * hop < ctx.total_frames; ++k) {
        const std::int64_t centre = k * hop;
        const std::int64_t lo = centre - half;

        std::int32_t crossings = 0;
        std::int16_t prev = 0;
        bool have_prev = false;
        for (std::int64_t i = lo; i < lo + win; ++i) {
            std::int16_t v = 0;
            if (!ctx.Sample(i, &v)) {
                *error = "span does not cover sample " + std::to_string(i);
                return false;
            }
            // Zero itself counts as neither sign, so a run through zero is one
            // crossing rather than two.
            if (have_prev && ((prev < 0 && v > 0) || (prev > 0 && v < 0)))
                ++crossings;
            if (v != 0) { prev = v; have_prev = true; }
        }
        sink.EmitFrame(centre, &crossings, 1);
    }
    sink.EndLayer();
    return true;
}

Json::Value ZcrSchema() {
    Json::Value w, h, props, schema;
    w["type"] = "number"; w["exclusiveMinimum"] = 0; w["maximum"] = 1000;
    w["default"] = 25.0; w["description"] = "analysis window, milliseconds";
    h["type"] = "number"; h["exclusiveMinimum"] = 0; h["default"] = 10.0;
    h["description"] = "grid spacing, milliseconds; must not exceed window_ms";
    props["window_ms"] = w; props["hop_ms"] = h;
    schema["type"] = "object";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    return schema;
}

}  // namespace

void RegisterZcr(Registry& r) {
    AnalyzerSpec s;
    s.type            = "zcr";
    s.deps            = {"wave.pcm"};
    s.salient_params  = {"window_ms", "hop_ms"};
    s.salient_short   = {"w", "h"};
    s.param_schema    = ZcrSchema();
    s.parse           = &ParseZcr;
    s.layer_id        = &ZcrLayerId;
    s.context_samples = &ZcrContext;
    s.run             = &RunZcr;
    r.Add(std::move(s));
}

}  // namespace xkl::analysis
