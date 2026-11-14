#include "planner.h"

#include <algorithm>
#include <set>

#include "digest.h"

namespace xkl::analysis {
namespace {

// The layer_id already encodes the salient params canonically, in the
// analyzer's declared order (1.9). Reusing it here is what keeps the node key
// independent of JSON key order without a second canonicalisation to keep in
// step with the first.
std::string NodeKey(const std::string& source_key,
                    const std::string& type,
                    const std::string& layer_id,
                    const std::vector<std::string>& dep_keys) {
    std::string material = source_key + "\x1f" + type + "\x1f" + layer_id;
    std::vector<std::string> sorted = dep_keys;
    std::sort(sorted.begin(), sorted.end());
    for (const auto& d : sorted) material += "\x1f" + d;
    return xkl::io::Sha256Bytes(material.data(), material.size());
}

}  // namespace

Plan PlanRequest(const Registry& registry,
                 const std::vector<Request>& requested,
                 const std::string& source_key,
                 int sample_rate_hz) {
    Plan plan;

    // Depth-first expansion with an explicit visiting set, so a dependency
    // cycle is reported rather than recursing until the stack gives out.
    std::map<std::string, std::string> key_of;   // type -> node key
    std::set<std::string> done, visiting;

    struct Frame { std::string type; const Json::Value* params; };

    std::function<bool(const std::string&, const Json::Value&)> visit =
        [&](const std::string& type, const Json::Value& params) -> bool {
        if (done.count(type)) return true;
        if (visiting.count(type)) {
            plan.error = "dependency cycle through " + type;
            return false;
        }
        const AnalyzerSpec* spec = registry.Find(type);
        if (spec == nullptr) {
            plan.error = "unknown analyzer: " + type;
            return false;
        }
        visiting.insert(type);

        std::vector<std::string> dep_keys;
        for (const auto& dep : spec->deps) {
            // A dependency is resolved with ITS defaults, not the dependent's
            // params - wave.pcm has no window_ms to be given one.
            if (!visit(dep, Json::Value(Json::objectValue))) return false;
            dep_keys.push_back(key_of[dep]);
        }
        visiting.erase(type);

        std::string perr;
        ParamsPtr parsed = spec->parse(params, &perr);
        if (parsed == nullptr) {
            plan.error = "invalid params for " + type + ": " + perr;
            return false;
        }

        PlanNode node;
        node.type        = type;
        node.spec        = spec;
        node.layer_id    = spec->layer_id(*parsed, sample_rate_hz);
        node.key         = NodeKey(source_key, type, node.layer_id, dep_keys);
        node.emits_layer = (type != "wave.pcm");
        node.params      = std::move(parsed);

        plan.max_context = std::max(
            plan.max_context, spec->context_samples(*node.params, sample_rate_hz));

        key_of[type] = node.key;
        done.insert(type);
        plan.nodes.push_back(std::move(node));   // dependencies first
        return true;
    };

    for (const auto& r : requested) {
        if (!visit(r.type, r.params)) { plan.nodes.clear(); return plan; }
    }
    return plan;
}

}  // namespace xkl::analysis
