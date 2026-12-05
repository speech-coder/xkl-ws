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
//
// `samples` may be a WINDOW onto a longer signal, widened by context_samples
// so that frames near a range edge are computed from real signal (1.9). Three
// coordinate systems meet here and confusing them is the whole hazard:
//
//   absolute      sample index from the start of the source. All times in the
//                 API and every t0 emitted are in these.
//   span-relative samples[i] is absolute sample first_sample + i.
//   grid          frame k is centred at absolute k * hop, ALWAYS - anchored at
//                 sample 0 of the source, never at the request's t0 (C9).
//
// total_frames is the length of the whole signal, which is what distinguishes
// "the span ends here" from "the signal ends here". An analyzer must zero-pad
// only at the latter; padding at a span edge is exactly the seam bug that
// range-equivalence forbids.
struct AnalysisCtx {
    const std::int16_t* samples = nullptr;
    std::int64_t        frames = 0;          // length of the span
    int                 sample_rate_hz = 0;

    std::int64_t        first_sample = 0;    // absolute index of samples[0]
    std::int64_t        total_frames = 0;    // length of the whole signal

    // Emit frames whose CENTRE falls in [range_from, range_to). Defaults
    // select every grid point in the signal.
    std::int64_t        range_from = 0;
    std::int64_t        range_to = 0;        // 0 means "to the end"

    // Absolute sample -> span index. Returns false when the span does not
    // cover it, which is a planner bug rather than an edge: the analyzer must
    // fail rather than silently substitute zero.
    bool Sample(std::int64_t absolute, std::int16_t* out) const {
        if (absolute < 0 || absolute >= total_frames) { *out = 0; return true; }
        const std::int64_t i = absolute - first_sample;
        if (i < 0 || i >= frames) return false;
        *out = samples[i];
        return true;
    }

    std::int64_t RangeEnd() const {
        return range_to > 0 ? range_to : total_frames;
    }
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
    std::vector<std::string> salient_short;   // their short names, same order
    Json::Value              param_schema;    // JSON Schema, served by /capabilities

    // Validate and apply defaults. Returns null and sets error on bad input.
    ParamsPtr (*parse)(const Json::Value&, std::string* error);

    // Canonical name for the emitted layer, e.g. "energy.rms.v1.w250.h100".
    //
    // Takes the rate because 1.9 builds the id from RESOLVED SAMPLES, not from
    // the millisecond parameters - its own example turns hop_ms=16 into h256.
    // The grid lives in samples, so two rates with one window_ms are different
    // layers and must not share an id. Section 4.4 declares this without the
    // rate, for the same reason it declares context_samples as a constant.
    std::string (*layer_id)(const Params&, int sample_rate_hz);

    // Signal needed either side of a requested range (C9 / section 1.9).
    std::int64_t (*context_samples)(const Params&, int sample_rate_hz);

    // Optional second validation pass, once the rate is known.
    //
    // parse() cannot see the rate, so a constraint between a parameter in
    // milliseconds and one in samples - a window that must fit inside a DFT,
    // say - is not decidable there. Without this hook such a request survives
    // parsing and fails inside run(), where the controller can only call it a
    // 500: the service blaming itself for the caller's typo, and paging
    // somebody for it. Returning false here makes it the 400 it is.
    //
    // May be null, which means there is nothing further to check.
    bool (*validate)(const Params&, int sample_rate_hz, std::string* error) = nullptr;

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
