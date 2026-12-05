#pragma once
//
// Wires log_policy.h into Drogon. Split from the policy on purpose: the policy
// is arithmetic over four numbers and is tested as such, with no server, no
// port and no framework in the way.
//
// This replaces drogon::plugin::AccessLogger, which can only log every request
// or none. That plugin was added because Drogon logs nothing per request on
// its own and the terminal sat blank while the service worked perfectly; the
// reason still holds, but "every request" turned out to mean a /capabilities
// line every five seconds for as long as the orchestrator is up.
//
#include "log_policy.h"

namespace xkl::service {

// Resolves the policy and registers the advice. Call after loadConfigFile()
// and before run(): the policy is read from custom_config, which does not
// exist until the file is loaded.
//
// Precedence: XKL_LOG_LEVEL beats custom_config.log.level beats info. The
// environment wins so that dev.sh can run this service at one level and the
// orchestrator at another without either of them editing a config file that
// is checked in.
LogPolicy InstallAccessLog();

}  // namespace xkl::service
