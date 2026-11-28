#pragma once
//
// xkl-ws's command line, and the one thing it can change in its configuration.
//
//   xkl-ws [--config PATH] [--listen HOST:PORT]
//
// Why this exists. The configuration names where the service listens, and a fixed port in a file
// is the wrong answer for a caller that has to choose: a desktop shell starting its own copy needs
// a port that is free right now, and a deployment wants the address and port in the unit that
// starts it, next to the proxy that points at it. So the file stays the source of everything else
// and the command line may replace the listeners and nothing more.
//
//   --listen HOST:PORT  listen there: 127.0.0.1:3000 for this machine only, 0.0.0.0:3000 for every
//                       interface (HOST may also be a name or [::1]). The address is always spelled
//                       out, so what a unit file or a launcher says is what the service does; there
//                       is no port-only form that would leave the address to a default.
//   --config PATH       the configuration file; default config/config.yaml relative to where the
//                       service runs, as before.
//
// Without --listen the file is loaded exactly as it always was. With it, the file is
// read here (YAML, types kept) and handed to Drogon with its `listeners` replaced by one.
//
#include <json/json.h>

#include <string>

namespace xkl::service {

struct CliOptions {
    std::string config = "config/config.yaml";
    bool has_listen = false;
    std::string host;  // meaningful only when has_listen
    int port = 0;      // meaningful only when has_listen
    bool help = false;
};

/// Parses argv[1..]. False, with a sentence in *error, on a flag it does not know, a missing or
/// bad value, or a port outside 1..65535.
bool ParseArgs(int argc, const char* const* argv, CliOptions* out, std::string* error);

const char* Usage();

/// The YAML file as JSON, for Drogon's loadConfigJson. Quoted scalars stay strings; unquoted
/// true/false, integers, decimals and null become those; everything else is a string. Throws
/// std::runtime_error naming the file if it cannot be read or is not YAML.
Json::Value LoadYamlAsJson(const std::string& path);

/// Replaces cfg["listeners"] with the one listener.
void ReplaceListeners(Json::Value& cfg, const std::string& host, int port);

}  // namespace xkl::service
