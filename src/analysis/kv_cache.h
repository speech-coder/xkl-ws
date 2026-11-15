#pragma once
//
// Section 5's cache: keyed by content-addressed node key, never by session.
//
// An interface plus an in-process implementation, because the keys are already
// replica-safe (4.6) - so a Redis backing can be dropped in later without
// changing what a key means.
//
// Two things go in it, and the second matters more than it looks:
//
//   layer results   Arrow IPC bytes, keyed by the planner's node key. This is
//                   what GET /results/{key} serves, and it is immutable by
//                   construction - the key is derived from the bytes' inputs.
//
//   decoded PCM     keyed by source digest plus target rate. Section 5 says to
//                   cache this "aggressively" because decode and resample are
//                   the most expensive repeated step in interactive use -
//                   scrubbing a cursor re-analyses constantly but re-decodes
//                   the same file every time. Measured: 18.8 ms for an 18.7 s
//                   44.1 kHz file, nearly all of it decode and resample.
//
// `session_id` is a hint that scopes eviction priority and nothing else. It
// must never affect what a lookup returns: the cache is an optimisation, never
// a correctness requirement, which is what keeps the routes stateless (4.6).
//
#include <cstddef>
#include <cstdint>
#include <string>

namespace xkl::analysis {

struct CacheStats {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;
    std::uint64_t expirations = 0;
    std::size_t   entries = 0;
    std::size_t   bytes = 0;
};

class KvCache {
public:
    virtual ~KvCache() = default;

    // Returns false on miss. A hit copies into `value`.
    virtual bool Get(const std::string& key, std::string* value) = 0;
    virtual void Put(const std::string& key, std::string value) = 0;

    virtual CacheStats Stats() const = 0;
    virtual void Clear() = 0;
};

// Sharded LRU with a byte budget and a TTL. Sharded so that concurrent
// requests for different keys do not serialise on one mutex - which would
// reintroduce, at the cache, the head-of-line blocking measured at the event
// loop (CONTINUING.md).
//
// Expiry is checked on read rather than swept by a background thread. A
// sweeper is another thread to reason about for no correctness gain: an
// expired entry that is never read again is evicted by the byte budget in due
// course, and one that IS read is caught at that read.
class InProcessCache : public KvCache {
public:
    InProcessCache(std::size_t max_bytes, std::int64_t ttl_seconds,
                   int shards = 16);
    ~InProcessCache() override;

    bool Get(const std::string& key, std::string* value) override;
    void Put(const std::string& key, std::string value) override;
    CacheStats Stats() const override;
    void Clear() override;

private:
    struct Impl;
    Impl* impl_;
};

}  // namespace xkl::analysis
