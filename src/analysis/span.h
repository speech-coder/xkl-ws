#pragma once
//
// Resolving a millisecond range onto the absolute sample grid, and widening
// the span an analyzer needs to compute it.
//
// Shared by the controller and the CLI probes so both resolve identically -
// a range-equivalence test that exercised a different resolution from the
// service would prove nothing about the service.
//
#include <algorithm>
#include <cstdint>

#include "registry.h"

namespace xkl::analysis {

struct ResolvedRange {
    std::int64_t from = 0;        // absolute samples, inclusive
    std::int64_t to = 0;          // absolute samples, exclusive
    std::int64_t span_first = 0;  // absolute index of the first sample needed
    std::int64_t span_frames = 0; // how many, clamped to the signal
};

// One documented rounding rule, applied everywhere: round half up. Section 4.3
// requires the resolved sample range be echoed back, because a client must
// never derive frame indices from the milliseconds it sent.
inline std::int64_t MsToSamples(double ms, int rate_hz) {
    return static_cast<std::int64_t>(ms * rate_hz / 1000.0 + 0.5);
}

// `context` is what the analyzer declared it reads either side of a frame.
// The span is widened by it and then clamped to the signal - so frames near a
// range edge see real signal, and frames near the SIGNAL edge see the same
// zero-padding they would have seen in a whole-file run.
inline ResolvedRange ResolveRange(std::int64_t from, std::int64_t to,
                                  std::int64_t total_frames,
                                  std::int64_t context) {
    ResolvedRange r;
    r.from = std::max<std::int64_t>(0, from);
    r.to   = (to <= 0) ? total_frames : std::min(to, total_frames);
    if (r.to < r.from) r.to = r.from;

    const std::int64_t lo = std::max<std::int64_t>(0, r.from - context);
    const std::int64_t hi = std::min(total_frames, r.to + context);
    r.span_first  = lo;
    r.span_frames = std::max<std::int64_t>(0, hi - lo);
    return r;
}

}  // namespace xkl::analysis
