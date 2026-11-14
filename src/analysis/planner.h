#pragma once
//
// Section 4.6. Expand requested analyses with their transitive dependencies,
// order them, and give each node a content-addressed key.
//
// The point is stated in 4.1: one request for formants + F0 + spectrogram must
// decode and resample ONCE and share wave.pcm across all three. One analysis
// per request either recomputes that shared prefix every time or rebuilds the
// sharing inside the cache anyway.
//
// What is here and what is not:
//
//   here      dependency expansion, cycle detection, topological order,
//             content-addressed node keys, and the span widening that the
//             widest context in the resolved set requires.
//   not here  the work pool (section 5, and measured as urgent - see
//             CONTINUING.md), resume_from as a set difference, and eviction.
//             Those need the cache to exist first.
//
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "registry.h"

namespace xkl::analysis {

struct PlanNode {
    std::string type;
    std::string layer_id;
    std::string key;          // content-addressed; see PlanRequest
    ParamsPtr   params;
    const AnalyzerSpec* spec = nullptr;
    bool        emits_layer = true;   // wave.pcm does not
};

struct Plan {
    std::vector<PlanNode> nodes;      // in dependency order
    std::int64_t max_context = 0;     // widest context over the resolved set
    std::string  error;

    bool ok() const { return error.empty(); }
};

// One requested analysis, before expansion.
struct Request {
    std::string type;
    Json::Value params;
};

// Expand, order and key. `source_key` is whatever identifies the input bytes -
// the PCM digest - so that two requests for the same analysis of the same
// signal produce the same node keys on any replica.
//
// The key is sha256(source_key, type, canonical params, sorted dep keys), per
// 4.6. Canonical means the salient params in the analyzer's declared order,
// never JSON order: two clients sending identical params with different key
// ordering must produce the same key.
Plan PlanRequest(const Registry& registry,
                 const std::vector<Request>& requested,
                 const std::string& source_key,
                 int sample_rate_hz);

}  // namespace xkl::analysis
