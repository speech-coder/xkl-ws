#include "access_log.h"

#include <drogon/drogon.h>
#include <trantor/utils/Date.h>
#include <trantor/utils/Logger.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace xkl::service {
namespace {

std::string HumanBytes(std::size_t n) {
    char buf[32];
    if (n < 1024u) {
        std::snprintf(buf, sizeof buf, "%zuB", n);
    } else if (n < 1024u * 1024u) {
        std::snprintf(buf, sizeof buf, "%.1fK", static_cast<double>(n) / 1024.0);
    } else {
        std::snprintf(buf, sizeof buf, "%.1fM",
                      static_cast<double>(n) / (1024.0 * 1024.0));
    }
    return buf;
}

std::string Fixed(double v, int places) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", places, v);
    return buf;
}

}  // namespace

LogPolicy InstallAccessLog() {
    LogPolicy policy;
    std::string source = "default";

    const auto& custom = drogon::app().getCustomConfig();
    if (custom.isMember("log")) {
        const auto& cfg = custom["log"];
        if (cfg.isMember("level")) {
            bool ok = false;
            policy.level = ParseLevel(cfg["level"].asString(), policy.level, &ok);
            source = ok ? "config" : "default (config level not recognised)";
        }
        if (cfg.isMember("slow_ms"))
            policy.slow_seconds = cfg["slow_ms"].asDouble() / 1000.0;
        if (cfg.isMember("large_bytes"))
            policy.large_bytes = cfg["large_bytes"].asUInt64();
    }
    if (const char* env = std::getenv("XKL_LOG_LEVEL"); env && *env) {
        bool ok = false;
        policy.level = ParseLevel(env, policy.level, &ok);
        source = ok ? "XKL_LOG_LEVEL" : source + " (XKL_LOG_LEVEL not recognised)";
    }

    // Drogon's own lines are stamped UTC by default while these are local,
    // which puts two clocks four hours apart in one file and makes the order
    // of events unreadable. One clock, the local one, for everything.
    trantor::Logger::setDisplayLocalTime(true);

    // preSending rather than postHandling: it also sees responses that never
    // reached a handler - 404s for an unrouted path, and anything a filter
    // rejected - which are precisely the requests worth keeping at `error`.
    drogon::app().registerPreSendingAdvice(
        [policy](const drogon::HttpRequestPtr& req,
                 const drogon::HttpResponsePtr& resp) {
            RequestFacts facts;
            facts.status = static_cast<int>(resp->statusCode());
            facts.seconds =
                static_cast<double>(trantor::Date::now().microSecondsSinceEpoch() -
                                    req->creationDate().microSecondsSinceEpoch()) /
                1'000'000.0;
            facts.request_bytes  = req->body().size();
            facts.response_bytes = resp->body().size();
            // A response streamed from a file carries no body here, so take
            // the header it advertised instead - otherwise every large static
            // response reads as zero bytes and never trips the size rule.
            if (facts.response_bytes == 0) {
                const std::string& len = resp->getHeader("content-length");
                if (!len.empty())
                    facts.response_bytes = std::strtoull(len.c_str(), nullptr, 10);
            }

            if (!ShouldLog(policy, facts)) return;

            const LogLevel at = Classify(policy, facts);
            // Microseconds and the same local clock as the framework's own
            // lines, so the two interleave in one file and still sort. The
            // level is padded rather than tabbed: a tab lands differently
            // depending on what precedes it, which is exactly the column a
            // reader scans.
            char level_field[8];
            std::snprintf(level_field, sizeof level_field, "%-5s", LevelName(at));
            std::string line =
                trantor::Date::now().toFormattedStringLocal(true) + " " +
                level_field + " " +
                req->methodString() + " " + req->path() +
                " " + std::to_string(facts.status) +
                " " + Fixed(facts.seconds, 3) + "s" +
                " " + HumanBytes(facts.response_bytes);
            if (facts.request_bytes > 0)
                line += " in:" + HumanBytes(facts.request_bytes);
            if (const std::string why = Reason(policy, facts); !why.empty())
                line += "  " + why;

            // RAW, because trantor's LOG_* prefixes a second timestamp and a
            // source location, and neither says anything about the request.
            LOG_RAW << line << "\n";
        });

    // Always, at every level. The level filters requests; it does not hide
    // what the process is, which is the context every later line is read
    // against - including a level that is not what the reader expected.
    LOG_INFO << "request log: level=" << LevelName(policy.level)
             << " (" << source << ")"
             << " slow>" << Fixed(policy.slow_seconds, 3) << "s"
             << " large>" << HumanBytes(policy.large_bytes);
    return policy;
}

}  // namespace xkl::service
