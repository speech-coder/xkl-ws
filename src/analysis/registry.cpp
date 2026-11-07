#include "registry.h"

namespace xkl::analysis {

void Registry::Add(AnalyzerSpec spec) {
    const std::string type = spec.type;
    by_type_[type] = std::move(spec);
}

const AnalyzerSpec* Registry::Find(const std::string& type) const {
    const auto it = by_type_.find(type);
    return it == by_type_.end() ? nullptr : &it->second;
}

std::vector<std::string> Registry::Types() const {
    std::vector<std::string> out;
    out.reserve(by_type_.size());
    for (const auto& kv : by_type_) out.push_back(kv.first);
    return out;
}

Json::Value Registry::Capabilities() const {
    Json::Value analyzers(Json::arrayValue);
    for (const auto& kv : by_type_) {
        const AnalyzerSpec& s = kv.second;
        Json::Value a;
        a["type"] = s.type;

        Json::Value deps(Json::arrayValue);
        for (const auto& d : s.deps) deps.append(d);
        a["deps"] = deps;

        Json::Value salient(Json::arrayValue);
        for (const auto& p : s.salient_params) salient.append(p);
        a["salient_params"] = salient;

        Json::Value shortnames(Json::arrayValue);
        for (const auto& n : s.salient_short) shortnames.append(n);
        a["salient_short"] = shortnames;

        a["param_schema"] = s.param_schema;
        analyzers.append(a);
    }
    Json::Value root;
    root["analyzers"] = analyzers;
    return root;
}

}  // namespace xkl::analysis
