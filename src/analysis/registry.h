#pragma once
//
// The analyzer registry: type string -> how to parse, name and run an analysis.
//
// This is section 4.4's AnalyzerSpec, with three deliberate differences from
// the sketch there. All three are recorded because the sketch is what a reader
// will compare against.
//
//   1. Json::Value, not nlohmann::json. Only jsoncpp is available, and Drogon
//      already parses request bodies into Json::Value - so this is the type
//      that avoids a conversion at the HTTP boundary.
//
//   2. No `serialized` flag. It existed as an escape hatch for lspecto's ~80
//      mutable globals, and lspecto is no longer in libxkl-core; the shipped
//      library measures zero. Third-party analyzers register as separate web
//      services rather than linking in, so nothing in or out of tree needs
//      in-process serialization.
//
//   3. `context_samples` is a function of params and rate, not a constant.
//      The signal an analyzer needs either side of a range depends on its
//      window, and the window is given in milliseconds against the file's own
//      rate - so it cannot be known when the analyzer is registered.
//
// `cache_key` is absent: content-addressed keys belong to the planner (4.6),
// which is M3.
//
#include <json/value.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "layer_sink.h"

namespace xkl::analysis {

// What an analyzer is given. PCM at the canonical rate, already decoded and
// resampled - an analyzer never opens a file or sees a container.
struct AnalysisCtx {
    const std::int16_t* samples = nullptr;
    std::int64_t        frames = 0;
    int                 sample_rate_hz = 0;
};

// Base for each analyzer's own parameter struct.
struct Params {
    virtual ~Params() = default;
};
using ParamsPtr = std::unique_ptr<Params>;

struct AnalyzerSpec {
    std::string              type;            // "energy"
    std::vector<std::string> deps;            // {"wave.pcm"}
    std::vector<std::string> salient_params;  // enter the layer id, in order
    Json::Value              param_schema;    // JSON Schema, served by /capabilities

    // Validate and apply defaults. Returns null and sets error on bad input.
    ParamsPtr (*parse)(const Json::Value&, std::string* error);

    // Canonical name for the emitted layer, e.g. "energy.rms.v1".
    std::string (*layer_id)(const Params&);

    // Signal needed either side of a requested range (C9 / section 1.9).
    std::int64_t (*context_samples)(const Params&, int sample_rate_hz);

    bool (*run)(const AnalysisCtx&, const Params&, LayerSink&,
                std::string* error);
};

class Registry {
public:
    void Add(AnalyzerSpec spec);
    const AnalyzerSpec* Find(const std::string& type) const;
    std::vector<std::string> Types() const;

    // The body of GET /capabilities: every analyzer, its dependencies, its
    // salient parameters and its JSON Schema. This is what lets a client build
    // parameter forms instead of hardcoding them, and what lets both client
    // and concierge compute an expected layer id without calling the service.
    Json::Value Capabilities() const;

private:
    std::map<std::string, AnalyzerSpec> by_type_;
};

// Explicit registration, deliberately not a self-registering singleton.
//
// Static initialisers that populate a global registry run in unspecified order
// across translation units, and reintroduce exactly the mutable global state
// this codebase spent considerable effort removing. Registration order here is
// visible, deterministic, and testable.
void RegisterBuiltinAnalyzers(Registry& r);

}  // namespace xkl::analysis
