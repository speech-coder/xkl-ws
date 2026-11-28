#include "cli.h"

#include <yaml-cpp/yaml.h>

#include <cerrno>
#include <cstdlib>
#include <regex>
#include <stdexcept>

namespace xkl::service {
namespace {

bool ParsePort(const std::string& s, int* out) {
    if (s.empty() || s.size() > 5) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    int v = std::atoi(s.c_str());
    if (v < 1 || v > 65535) return false;
    *out = v;
    return true;
}

// HOST:PORT, HOST being a name, an IPv4 address, or an IPv6 address in brackets.
bool ParseListen(const std::string& s, std::string* host, int* port) {
    auto colon = s.rfind(':');
    if (colon == std::string::npos || colon == 0) return false;
    std::string h = s.substr(0, colon);
    if (h.size() >= 2 && h.front() == '[' && h.back() == ']') h = h.substr(1, h.size() - 2);
    if (h.empty() || h.find_first_of(" \t[]") != std::string::npos) return false;
    if (!ParsePort(s.substr(colon + 1), port)) return false;
    *host = h;
    return true;
}

Json::Value ScalarToJson(const YAML::Node& n) {
    const std::string& s = n.Scalar();
    // yaml-cpp marks a quoted scalar with the non-specific tag "!": it was written as a string.
    if (n.Tag() == "!") return Json::Value(s);
    if (s.empty() || s == "~" || s == "null" || s == "Null" || s == "NULL") return Json::Value();
    if (s == "true" || s == "True" || s == "TRUE") return Json::Value(true);
    if (s == "false" || s == "False" || s == "FALSE") return Json::Value(false);
    static const std::regex integer(R"(^[-+]?[0-9]+$)");
    static const std::regex decimal(R"(^[-+]?([0-9]*\.[0-9]+|[0-9]+\.[0-9]*)([eE][-+]?[0-9]+)?$|^[-+]?[0-9]+[eE][-+]?[0-9]+$)");
    if (std::regex_match(s, integer)) {
        errno = 0;
        char* end = nullptr;
        long long v = std::strtoll(s.c_str(), &end, 10);
        if (errno == 0 && *end == '\0') return Json::Value(static_cast<Json::Int64>(v));
        return Json::Value(s);  // out of range: keep the text rather than lose digits
    }
    if (std::regex_match(s, decimal)) return Json::Value(std::strtod(s.c_str(), nullptr));
    return Json::Value(s);
}

Json::Value ToJson(const YAML::Node& n) {
    switch (n.Type()) {
        case YAML::NodeType::Map: {
            Json::Value o(Json::objectValue);
            for (auto it = n.begin(); it != n.end(); ++it) o[it->first.as<std::string>()] = ToJson(it->second);
            return o;
        }
        case YAML::NodeType::Sequence: {
            Json::Value a(Json::arrayValue);
            for (auto it = n.begin(); it != n.end(); ++it) a.append(ToJson(*it));
            return a;
        }
        case YAML::NodeType::Scalar:
            return ScalarToJson(n);
        default:
            return Json::Value();
    }
}

}  // namespace

const char* Usage() {
    return "usage: xkl-ws [--config PATH] [--listen HOST:PORT]\n"
           "  --config PATH       configuration file (default config/config.yaml)\n"
           "  --listen HOST:PORT  listen there, replacing the file's listeners:\n"
           "                      127.0.0.1:3000 this machine only, 0.0.0.0:3000 every interface\n"
           "                      (HOST may also be a name or [::1])\n"
           "  -h, --help          this text\n";
}

bool ParseArgs(int argc, const char* const* argv, CliOptions* out, std::string* error) {
    CliOptions o;
    auto fail = [&](const std::string& m) {
        *error = m;
        return false;
    };
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i], value;
        bool inline_value = false;
        if (a.rfind("--", 0) == 0) {
            auto eq = a.find('=');
            if (eq != std::string::npos) {
                value = a.substr(eq + 1);
                a = a.substr(0, eq);
                inline_value = true;
            }
        }
        if (a == "-h" || a == "--help") {
            o.help = true;
            continue;
        }
        if (a != "--config" && a != "--listen") return fail("unknown argument: " + std::string(argv[i]));
        if (!inline_value) {
            if (i + 1 >= argc) return fail(a + " needs a value");
            value = argv[++i];
        }
        if (a == "--config") {
            if (value.empty()) return fail("--config needs a path");
            o.config = value;
        } else {
            if (!ParseListen(value, &o.host, &o.port)) return fail("--listen needs HOST:PORT (port 1 to 65535), got '" + value + "'");
            o.has_listen = true;
        }
    }
    *out = o;
    return true;
}

Json::Value LoadYamlAsJson(const std::string& path) {
    try {
        YAML::Node root = YAML::LoadFile(path);
        if (!root.IsMap()) throw std::runtime_error("the top level is not a mapping");
        return ToJson(root);
    } catch (const std::exception& e) {
        throw std::runtime_error("cannot read configuration " + path + ": " + e.what());
    }
}

void ReplaceListeners(Json::Value& cfg, const std::string& host, int port) {
    Json::Value l(Json::objectValue);
    l["address"] = host;
    l["port"] = port;
    l["https"] = false;
    Json::Value arr(Json::arrayValue);
    arr.append(l);
    cfg["listeners"] = arr;
}

}  // namespace xkl::service
