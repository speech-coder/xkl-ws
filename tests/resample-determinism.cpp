// The resampler must produce identical bytes from concurrent threads.
//
// This needs to be a C++ test rather than a Python one: every resample_probe
// invocation is a separate process, so no amount of driving it from Python
// exercises shared in-process state. The bug this guards against was invisible
// to the entire Python suite.
//
// What it caught: soxr applies TPDF dither by default, and ONLY when the
// output type is int16 - so choosing int16 out to avoid a quantisation step
// silently opted into a randomised one. Its RNG is per-thread, so eight
// threads produced eight different results, differing by one LSB from around
// sample 6 onward. Serial runs were perfectly deterministic, which is why
// nothing noticed.
//
// It matters because xkl.pcm.sha256 is what V2.1 calls the thing that "turns
// probably reproducible into verifiable". A digest that varies between
// identical requests is worse than no digest.
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "digest.h"
#include "resample.h"

namespace {

std::vector<std::int16_t> Tone(int rate, double seconds, double hz) {
    std::vector<std::int16_t> v(static_cast<std::size_t>(rate * seconds));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<std::int16_t>(
            9000.0 * std::sin(2.0 * M_PI * hz * static_cast<double>(i) / rate));
    return v;
}

int failures = 0;

void Check(const char* what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) ++failures;
}

}  // namespace

int main() {
    struct Case { int from, to; const char* name; };
    const Case cases[] = {
        {10000,  8000, "10k -> 8k"},
        {44100, 16000, "44.1k -> 16k (LaMIT to TIMIT rate)"},
        {16000, 44100, "16k -> 44.1k (upsample)"},
    };

    for (const Case& c : cases) {
        const std::vector<std::int16_t> in = Tone(c.from, 1.0, 220.0);

        auto once = [&] {
            const auto r = xkl::io::Resample(in.data(),
                                             static_cast<std::int64_t>(in.size()),
                                             c.from, c.to);
            if (!r.ok) return std::string("FAILED: ") + r.error;
            return xkl::io::Sha256Bytes(r.samples.data(),
                                        r.samples.size() * sizeof(std::int16_t));
        };

        const std::string serial = once();

        std::set<std::string> seen;
        std::mutex m;
        std::vector<std::thread> threads;
        for (int t = 0; t < 16; ++t) {
            threads.emplace_back([&] {
                for (int k = 0; k < 8; ++k) {
                    const std::string d = once();
                    std::lock_guard<std::mutex> lock(m);
                    seen.insert(d);
                }
            });
        }
        for (auto& t : threads) t.join();

        char msg[160];
        std::snprintf(msg, sizeof msg,
                      "%s: 16 threads x 8 runs give one digest, equal to serial"
                      " (saw %zu)", c.name, seen.size());
        Check(msg, seen.size() == 1 && *seen.begin() == serial);
    }

    std::printf(failures == 0 ? "\nALL CHECKS PASSED\n"
                              : "\n%d CHECK(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
