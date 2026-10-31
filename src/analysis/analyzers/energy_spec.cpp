// energy, as an AnalyzerSpec. The adapter between the registry and RunEnergy.
#include <cmath>
#include <string>

#include "energy.h"
#include "registry.h"

namespace xkl::analysis {
namespace {

struct EnergyParamsBox : Params {
    EnergyParams p;
};

// Reject rather than silently clamp. A request that asks for something the
// analyzer will not do should say so - quietly substituting a different window
// produces numbers that do not match what was asked for, and nothing in the
// output records the substitution.
ParamsPtr ParseEnergy(const Json::Value& v, std::string* error) {
    auto box = std::make_unique<EnergyParamsBox>();

    if (v.isMember("window_ms")) {
        if (!v["window_ms"].isNumeric()) { *error = "window_ms must be a number"; return nullptr; }
        box->p.window_ms = v["window_ms"].asDouble();
    }
    if (v.isMember("hop_ms")) {
        if (!v["hop_ms"].isNumeric()) { *error = "hop_ms must be a number"; return nullptr; }
        box->p.hop_ms = v["hop_ms"].asDouble();
    }
    if (box->p.window_ms <= 0.0 || box->p.window_ms > 1000.0) {
        *error = "window_ms out of range (0, 1000]"; return nullptr;
    }
    if (box->p.hop_ms <= 0.0 || box->p.hop_ms > box->p.window_ms) {
        *error = "hop_ms must be in (0, window_ms]"; return nullptr;
    }
    return box;
}

std::string EnergyLayerId(const Params&) { return "energy.rms.v1"; }

// Half a window either side. Frames near a range edge must be computed from
// real signal, or analyze(range) and analyze(whole)[range] disagree at the
// seams - the property M3's range-equivalence test exists to hold.
std::int64_t EnergyContext(const Params& p, int rate) {
    const auto& e = static_cast<const EnergyParamsBox&>(p).p;
    return static_cast<std::int64_t>(e.window_ms * rate / 1000.0 + 0.5) / 2;
}

bool RunEnergySpec(const AnalysisCtx& ctx, const Params& p, LayerSink& sink,
                   std::string* error) {
    if (ctx.samples == nullptr || ctx.frames <= 0) {
        *error = "no samples"; return false;
    }
    const auto& e = static_cast<const EnergyParamsBox&>(p).p;
    RunEnergy(ctx.samples, ctx.frames, ctx.sample_rate_hz, e, sink);
    return true;
}

Json::Value EnergySchema() {
    Json::Value window;
    window["type"] = "number";
    window["exclusiveMinimum"] = 0;
    window["maximum"] = 1000;
    window["default"] = 25.0;
    window["description"] = "analysis window, milliseconds";

    Json::Value hop;
    hop["type"] = "number";
    hop["exclusiveMinimum"] = 0;
    hop["default"] = 10.0;
    hop["description"] = "grid spacing, milliseconds; must not exceed window_ms";

    Json::Value props;
    props["window_ms"] = window;
    props["hop_ms"] = hop;

    Json::Value schema;
    schema["type"] = "object";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    return schema;
}

}  // namespace

void RegisterBuiltinAnalyzers(Registry& r) {
    AnalyzerSpec energy;
    energy.type            = "energy";
    energy.deps            = {"wave.pcm"};
    energy.salient_params  = {"window_ms", "hop_ms"};
    energy.param_schema    = EnergySchema();
    energy.parse           = &ParseEnergy;
    energy.layer_id        = &EnergyLayerId;
    energy.context_samples = &EnergyContext;
    energy.run             = &RunEnergySpec;
    r.Add(std::move(energy));
}

}  // namespace xkl::analysis
