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

// 1.9: the id is type plus salient params, as <shortname><value> segments in
// the analyzer's declared order, joined by ".". Values are RESOLVED SAMPLES,
// not the millisecond parameters - 1.9's own example turns hop_ms=16 into
// h256, because the grid lives in samples.
//
// This matters for correctness, not tidiness: a constant id would give two
// analyses with different windows the same cache key and the same ETag.
std::string EnergyLayerId(const Params& p, int rate) {
    const auto& e = static_cast<const EnergyParamsBox&>(p).p;
    return "energy.rms.v1"
           ".w" + std::to_string(EnergyWindowSamples(e, rate)) +
           ".h" + std::to_string(EnergyHopSamples(e, rate));
}

// Half a window either side. Frames near a range edge must be computed from
// real signal, or analyze(range) and analyze(whole)[range] disagree at the
// seams - the property M3's range-equivalence test exists to hold.
std::int64_t EnergyContext(const Params& p, int rate) {
    // Half a window either side. A frame centred at t reads [t-win/2, t+win/2).
    return EnergyWindowSamples(static_cast<const EnergyParamsBox&>(p).p, rate) / 2
           + 1;   // +1 absorbs the rounding in win/2 for odd windows
}

bool RunEnergySpec(const AnalysisCtx& ctx, const Params& p, LayerSink& sink,
                   std::string* error) {
    if (ctx.samples == nullptr || ctx.frames <= 0) {
        *error = "no samples"; return false;
    }
    const auto& e = static_cast<const EnergyParamsBox&>(p).p;
    return RunEnergy(ctx, e, EnergyLayerId(p, ctx.sample_rate_hz), sink, error);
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

void RegisterZcr(Registry& r);   // analyzers/zcr.cpp
void RegisterSpectrogram(Registry& r);  // analyzers/spectrogram.cpp
void RegisterF0(Registry& r);           // analyzers/f0.cpp

void RegisterBuiltinAnalyzers(Registry& r) {
    AnalyzerSpec energy;
    energy.type            = "energy";
    energy.deps            = {"wave.pcm"};
    energy.salient_params  = {"window_ms", "hop_ms"};
    // 1.9: /capabilities publishes the short names so a client or the
    // concierge can compute an expected layer_id without calling the service.
    energy.salient_short   = {"w", "h"};
    energy.param_schema    = EnergySchema();
    energy.parse           = &ParseEnergy;
    energy.layer_id        = &EnergyLayerId;
    energy.context_samples = &EnergyContext;
    energy.run             = &RunEnergySpec;
    r.Add(std::move(energy));

    // wave.pcm: the DAG root. It emits NO layer - the waveform travels by URL,
    // not as rows (xkl-arrow-schema.md V2.0) - but it must be registered so
    // dependency expansion can resolve it and so /capabilities describes the
    // graph honestly rather than naming a node nobody can find.
    AnalyzerSpec pcm;
    pcm.type            = "wave.pcm";
    pcm.deps            = {};
    // A well-formed schema even though it takes no parameters: a client
    // generating forms from /capabilities should find an empty properties
    // object, not a missing one.
    {
        Json::Value schema;
        schema["type"] = "object";
        schema["properties"] = Json::Value(Json::objectValue);
        schema["additionalProperties"] = false;
        schema["description"] = "decoded, resampled PCM; the DAG root. "
                                "Emits no layer - the waveform travels by URL "
                                "(xkl-arrow-schema.md V2.0).";
        pcm.param_schema = schema;
    }
    pcm.parse           = [](const Json::Value&, std::string*) -> ParamsPtr {
        struct Empty : Params {};
        return std::make_unique<Empty>();
    };
    pcm.layer_id        = [](const Params&, int) { return std::string("wave.pcm"); };
    pcm.context_samples = [](const Params&, int) -> std::int64_t { return 0; };
    pcm.run             = [](const AnalysisCtx&, const Params&, LayerSink&,
                             std::string*) { return true; };   // decode already happened
    r.Add(std::move(pcm));

    RegisterZcr(r);
    RegisterSpectrogram(r);
    RegisterF0(r);
}

}  // namespace xkl::analysis
