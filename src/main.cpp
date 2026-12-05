#include <drogon/drogon.h>

#include <cstdio>
#include <exception>

#include "access_log.h"
#include "cli.h"

int main(int argc, char** argv)
{
    xkl::service::CliOptions opt;
    std::string error;
    if (!xkl::service::ParseArgs(argc, argv, &opt, &error)) {
        std::fprintf(stderr, "xkl-ws: %s\n\n%s", error.c_str(), xkl::service::Usage());
        return 2;
    }
    if (opt.help) {
        std::fputs(xkl::service::Usage(), stdout);
        return 0;
    }
    try {
        if (opt.has_listen) {
            // The file for everything but where to listen (see cli.h).
            Json::Value cfg = xkl::service::LoadYamlAsJson(opt.config);
            xkl::service::ReplaceListeners(cfg, opt.host, opt.port);
            drogon::app().loadConfigJson(cfg);
        } else {
            drogon::app().loadConfigFile(opt.config);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "xkl-ws: %s\n", e.what());
        return 1;
    }
    // After the config, because the policy is read from custom_config;
    // before run(), because that never returns.
    xkl::service::InstallAccessLog();
    drogon::app().run();
    return 0;
}
