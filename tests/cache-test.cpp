// The cache: LRU, byte budget, TTL, and correctness under concurrent access.
//
// C++ rather than Python for the same reason as resample-determinism: the
// Python suite drives separate processes and cannot reach shared in-process
// state at all.
//
// The property that matters most is the LAST one. Section 4.6 says the cache
// is "an optimisation, never a correctness requirement", which is what keeps
// the routes stateless - so a cache that ever returns the wrong bytes for a
// key breaks statelessness, not just performance.
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "kv_cache.h"

namespace {

int failures = 0;

void Check(const std::string& what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

}  // namespace

int main() {
    using xkl::analysis::InProcessCache;

    {
        InProcessCache c(1u << 20, 60, 4);
        std::string v;
        Check("miss on an empty cache", !c.Get("a", &v));
        c.Put("a", "alpha");
        Check("hit after put", c.Get("a", &v) && v == "alpha");
        c.Put("a", "beta");
        Check("put replaces rather than duplicating",
              c.Get("a", &v) && v == "beta" && c.Stats().entries == 1);
    }

    {
        // Byte budget. One shard so the arithmetic is exact.
        InProcessCache c(300, 60, 1);
        for (int i = 0; i < 20; ++i)
            c.Put("key" + std::to_string(i), std::string(50, 'x'));
        const auto st = c.Stats();
        Check("byte budget is enforced", st.bytes <= 300);
        Check("eviction happened", st.evictions > 0);

        std::string v;
        Check("the most recent entry survives", c.Get("key19", &v));
        Check("the oldest entry was evicted", !c.Get("key0", &v));
    }

    {
        // LRU order, not insertion order: touching an entry protects it.
        InProcessCache c(200, 60, 1);
        c.Put("old", std::string(50, 'a'));
        c.Put("mid", std::string(50, 'b'));
        std::string v;
        c.Get("old", &v);                       // now the most recent
        c.Put("new1", std::string(50, 'c'));
        c.Put("new2", std::string(50, 'd'));
        Check("a re-read entry outlives an untouched newer one",
              c.Get("old", &v) && !c.Get("mid", &v));
    }

    {
        InProcessCache c(1u << 20, 0, 4);       // ttl 0: expires immediately
        c.Put("k", "v");
        std::string v;
        Check("an expired entry is a miss", !c.Get("k", &v));
        Check("expiry is counted separately from a plain miss",
              c.Stats().expirations == 1);
    }

    {
        // An entry larger than the budget is refused rather than evicting
        // everything to admit something that cannot be kept.
        InProcessCache c(100, 60, 1);
        c.Put("small", "s");
        c.Put("huge", std::string(500, 'x'));
        std::string v;
        Check("an oversized entry is refused, not admitted",
              !c.Get("huge", &v) && c.Get("small", &v));
    }

    {
        // Concurrency. Every thread writes keys only it owns, then reads them
        // back: any value that does not match its key means the cache handed
        // one entry's bytes to another key's lookup.
        InProcessCache c(8u << 20, 60, 16);
        std::atomic<int> wrong{0};
        std::vector<std::thread> ts;
        for (int t = 0; t < 16; ++t) {
            ts.emplace_back([&, t] {
                for (int i = 0; i < 500; ++i) {
                    const std::string k =
                        "t" + std::to_string(t) + "-" + std::to_string(i);
                    c.Put(k, "value-for-" + k);
                    std::string v;
                    if (c.Get(k, &v) && v != "value-for-" + k) ++wrong;
                }
            });
        }
        for (auto& t : ts) t.join();
        Check("16 threads x 500 entries: no key ever returns another's bytes",
              wrong.load() == 0);
    }

    std::printf(failures == 0 ? "\nALL CHECKS PASSED\n"
                              : "\n%d CHECK(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
