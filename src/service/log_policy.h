#pragma once
//
// What a log line is worth, decided from the request alone.
//
// The problem this solves: at DEBUG everything is logged, and a service that
// is polled every few seconds buries the one line that mattered under six
// hundred that did not. `GET /capabilities -> 200 0.00014 s`, fifty times a
// minute, is not information - it is the shape of a healthy timer, and nobody
// reads it. But turning the logging down normally also turns off the startup
// lines, which are the ones you actually want kept.
//
// So the level here is NOT a severity filter over everything the process says.
// It filters PER-REQUEST lines only. Startup messages are emitted outside this
// path and appear at every level, because "which port, which corpus, how many
// work threads" is the context every later line is read against.
//
// A request's severity comes from the request, not from the configured level:
//
//     error   the request failed          (status >= 400)
//     warn    it was slow, or it was big  (> slow_seconds, > large_bytes)
//     info    it was routine
//
// and the configured level is the floor. So `warn` shows exactly what the
// name suggests - the requests something could be wrong with - and `info`
// shows all of them. One rule, readable in both directions.
//
#include <cstddef>
#include <string>

namespace xkl::service {

enum class LogLevel { kInfo = 0, kWarn = 1, kError = 2 };

const char* LevelName(LogLevel level);

// Unknown text falls back rather than failing: a typo in a config file or an
// environment variable should not stop a service from starting, but it must
// be visible, so the caller is expected to log what it resolved to.
LogLevel ParseLevel(const std::string& text, LogLevel fallback, bool* ok = nullptr);

struct LogPolicy {
    LogLevel level = LogLevel::kInfo;

    // "More than half a second" - the point where an interactive request stops
    // feeling immediate. The waveform lanes issue one analysis per cursor move,
    // so this is the threshold at which the UI starts to feel it.
    double slow_seconds = 0.5;

    // C13's inline limit, deliberately the same number. This service already
    // reasons about 1 MiB as "too big to inline"; a second, different size
    // meaning "big" would make two answers to one question.
    std::size_t large_bytes = 1u << 20;
};

struct RequestFacts {
    int status = 0;
    double seconds = 0.0;
    std::size_t request_bytes = 0;
    std::size_t response_bytes = 0;
};

// Strictly greater on both thresholds: "takes more than 0.5 second", "above a
// certain limit". A request that lands exactly on the threshold is under it.
LogLevel Classify(const LogPolicy& policy, const RequestFacts& facts);

inline bool ShouldLog(const LogPolicy& policy, const RequestFacts& facts) {
    return Classify(policy, facts) >= policy.level;
}

// Why this request was worth a line - "status", "slow", "bytes", or several.
// Empty for a routine request. Without it a lone WARN in the log is a puzzle:
// the numbers are all on the line, but which one crossed a threshold is left
// for the reader to work out against limits they would have to go and look up.
std::string Reason(const LogPolicy& policy, const RequestFacts& facts);

}  // namespace xkl::service
