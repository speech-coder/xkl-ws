// The per-request log policy: which requests earn a line, and why.
//
// Worth its own test because the rule is easy to state and easy to get subtly
// wrong, and because getting it wrong is invisible - a filter that is slightly
// too eager produces a log that looks fine, and one that is slightly too quiet
// produces a log that looks fine as well. The failure only shows up later, as
// an incident with nothing in the log, or a log nobody reads.
#include <cstdio>
#include <string>

#include "log_policy.h"

namespace {

int failures = 0;

void Check(const std::string& what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

using xkl::service::Classify;
using xkl::service::LogLevel;
using xkl::service::LogPolicy;
using xkl::service::ParseLevel;
using xkl::service::Reason;
using xkl::service::RequestFacts;
using xkl::service::ShouldLog;

RequestFacts Routine() { return RequestFacts{200, 0.0001, 0, 128}; }

}  // namespace

int main() {
    const LogPolicy info{LogLevel::kInfo, 0.5, 1u << 20};
    const LogPolicy warn{LogLevel::kWarn, 0.5, 1u << 20};
    const LogPolicy error{LogLevel::kError, 0.5, 1u << 20};

    // --- classification: severity comes from the request, not the level ---
    Check("a fast small 200 is routine",
          Classify(info, Routine()) == LogLevel::kInfo);
    Check("a slow 200 is a warning",
          Classify(info, RequestFacts{200, 0.75, 0, 128}) == LogLevel::kWarn);
    Check("a big response is a warning",
          Classify(info, RequestFacts{200, 0.01, 0, (1u << 20) + 1}) == LogLevel::kWarn);
    Check("a big request body is a warning",
          Classify(info, RequestFacts{200, 0.01, (1u << 20) + 1, 20}) == LogLevel::kWarn);
    Check("4xx is an error, not a warning",
          Classify(info, RequestFacts{404, 0.001, 0, 40}) == LogLevel::kError);
    Check("5xx is an error",
          Classify(info, RequestFacts{503, 0.001, 0, 40}) == LogLevel::kError);
    Check("classification ignores the configured level",
          Classify(error, Routine()) == Classify(info, Routine()));

    // --- the thresholds are strictly greater ---
    // "more than 0.5 second", "above a certain limit". A request landing
    // exactly on the threshold is under it. Stated as a test because the
    // alternative reading is just as plausible and nothing else would catch
    // a drift from one to the other.
    Check("exactly the slow threshold is not slow",
          Classify(info, RequestFacts{200, 0.5, 0, 0}) == LogLevel::kInfo);
    Check("exactly the byte limit is not large",
          Classify(info, RequestFacts{200, 0.0, 0, 1u << 20}) == LogLevel::kInfo);
    Check("one microsecond over is slow",
          Classify(info, RequestFacts{200, 0.500001, 0, 0}) == LogLevel::kWarn);
    Check("one byte over is large",
          Classify(info, RequestFacts{200, 0.0, 0, (1u << 20) + 1}) == LogLevel::kWarn);

    // --- the level is a floor ---
    // This is the property the whole feature rests on: the polling request
    // that motivated it must be absent at warn and present at info.
    const RequestFacts poll{200, 0.00014, 0, 900};       // GET /capabilities
    const RequestFacts slow{200, 0.8, 0, 4096};
    const RequestFacts failed{400, 0.002, 64, 200};

    Check("info logs the routine poll",   ShouldLog(info, poll));
    Check("warn drops the routine poll",  !ShouldLog(warn, poll));
    Check("error drops the routine poll", !ShouldLog(error, poll));

    Check("info logs a slow request",   ShouldLog(info, slow));
    Check("warn logs a slow request",   ShouldLog(warn, slow));
    Check("error drops a slow request", !ShouldLog(error, slow));

    Check("info logs a failure",  ShouldLog(info, failed));
    Check("warn logs a failure",  ShouldLog(warn, failed));
    Check("error logs a failure", ShouldLog(error, failed));

    // --- the reason ---
    Check("routine requests carry no reason", Reason(info, poll).empty());
    Check("slow says slow", Reason(info, slow) == "slow");
    Check("failed says status", Reason(info, failed) == "status");
    Check("several reasons are joined",
          Reason(info, RequestFacts{500, 2.0, 0, (1u << 20) + 1}) ==
              "status+slow+resp-bytes");

    // --- parsing ---
    bool ok = false;
    Check("info parses",  ParseLevel("info", LogLevel::kError, &ok) == LogLevel::kInfo && ok);
    Check("WARN parses case-insensitively",
          ParseLevel("WARN", LogLevel::kInfo, &ok) == LogLevel::kWarn && ok);
    Check("warning is accepted for warn",
          ParseLevel("warning", LogLevel::kInfo, &ok) == LogLevel::kWarn && ok);
    Check("error parses", ParseLevel("error", LogLevel::kInfo, &ok) == LogLevel::kError && ok);
    // A typo must not stop the service, but it must not silently pass either:
    // the caller reports what it resolved to, which is why `ok` exists.
    Check("a typo falls back and says so",
          ParseLevel("wrn", LogLevel::kInfo, &ok) == LogLevel::kInfo && !ok);
    Check("empty falls back and says so",
          ParseLevel("", LogLevel::kWarn, &ok) == LogLevel::kWarn && !ok);

    // --- thresholds are policy, not constants ---
    const LogPolicy strict{LogLevel::kWarn, 0.05, 1024};
    Check("a tighter slow threshold catches more",
          ShouldLog(strict, RequestFacts{200, 0.1, 0, 0}) &&
          !ShouldLog(warn, RequestFacts{200, 0.1, 0, 0}));
    Check("a tighter byte limit catches more",
          ShouldLog(strict, RequestFacts{200, 0.0, 0, 4096}) &&
          !ShouldLog(warn, RequestFacts{200, 0.0, 0, 4096}));

    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
                failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
