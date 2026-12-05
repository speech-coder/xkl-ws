#include "log_policy.h"

#include <algorithm>
#include <cctype>

namespace xkl::service {

const char* LevelName(LogLevel level) {
    switch (level) {
        case LogLevel::kInfo:  return "info";
        case LogLevel::kWarn:  return "warn";
        case LogLevel::kError: return "error";
    }
    return "info";
}

LogLevel ParseLevel(const std::string& text, LogLevel fallback, bool* ok) {
    std::string lower;
    lower.reserve(text.size());
    for (char c : text)
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

    if (ok) *ok = true;
    if (lower == "info")  return LogLevel::kInfo;
    if (lower == "warn" || lower == "warning") return LogLevel::kWarn;
    if (lower == "error") return LogLevel::kError;
    if (ok) *ok = false;
    return fallback;
}

LogLevel Classify(const LogPolicy& policy, const RequestFacts& facts) {
    // 4xx counts as an error, not a warning. It is a request that did not get
    // what it asked for, and at `error` level the question being asked is "is
    // anything failing" - a wall of 404s answers it.
    if (facts.status >= 400) return LogLevel::kError;
    if (facts.seconds > policy.slow_seconds) return LogLevel::kWarn;
    if (facts.request_bytes  > policy.large_bytes) return LogLevel::kWarn;
    if (facts.response_bytes > policy.large_bytes) return LogLevel::kWarn;
    return LogLevel::kInfo;
}

std::string Reason(const LogPolicy& policy, const RequestFacts& facts) {
    std::string out;
    auto add = [&out](const char* what) {
        if (!out.empty()) out += '+';
        out += what;
    };
    if (facts.status >= 400) add("status");
    if (facts.seconds > policy.slow_seconds) add("slow");
    if (facts.request_bytes  > policy.large_bytes) add("req-bytes");
    if (facts.response_bytes > policy.large_bytes) add("resp-bytes");
    return out;
}

}  // namespace xkl::service
