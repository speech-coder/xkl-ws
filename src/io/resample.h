#pragma once
//
// Sample-rate conversion.
//
// The resampler is PART OF THE ANALYSIS, not a preprocessing detail: change it
// and the numbers change. That is why xkl-arrow-schema.md V2.1 records
// implementation, version and quality in xkl.resampler, and why
// xkl.pcm.sha256 covers the resampled signal - together they let a consumer
// check that it holds the exact samples an analysis ran on, rather than
// something it could plausibly reconstruct.
//
#include <cstdint>
#include <string>
#include <vector>

namespace xkl::io {

struct ResampleResult {
    bool         ok = false;
    std::string  error;
    std::vector<std::int16_t> samples;
    int          rate_hz = 0;

    // "soxr/0.1.3/VHQ", or "none" when no conversion was needed. Never empty:
    // an empty field cannot be distinguished from one nobody filled in.
    std::string  resampler;
};

// Convert to to_rate_hz. When the rates already match this copies nothing and
// reports "none" - a no-op is recorded as a no-op, not as a resample.
ResampleResult Resample(const std::int16_t* in, std::int64_t frames,
                        int from_rate_hz, int to_rate_hz);

// "soxr/0.1.3" - the library actually linked, queried at runtime.
std::string ResamplerVersion();

}  // namespace xkl::io
