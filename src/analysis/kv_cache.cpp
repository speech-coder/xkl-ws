#include "kv_cache.h"

#include <chrono>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace xkl::analysis {
namespace {

std::int64_t NowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::size_t HashKey(const std::string& k) {
    return std::hash<std::string>{}(k);
}

}  // namespace

struct InProcessCache::Impl {
    struct Entry {
        std::string key;
        std::string value;
        std::int64_t expires_at;
    };

    struct Shard {
        mutable std::mutex m;
        std::list<Entry> lru;                       // front = most recent
        std::unordered_map<std::string, std::list<Entry>::iterator> index;
        std::size_t bytes = 0;
        std::uint64_t hits = 0, misses = 0, evictions = 0, expirations = 0;
    };

    std::vector<Shard> shards;
    std::size_t max_bytes_per_shard;
    std::int64_t ttl;

    Impl(std::size_t max_bytes, std::int64_t ttl_seconds, int n)
        : shards(static_cast<std::size_t>(n)),
          max_bytes_per_shard(max_bytes / static_cast<std::size_t>(n)),
          ttl(ttl_seconds) {}

    Shard& For(const std::string& key) {
        return shards[HashKey(key) % shards.size()];
    }

    static void Drop(Shard& s, std::list<Entry>::iterator it) {
        s.bytes -= it->key.size() + it->value.size();
        s.index.erase(it->key);
        s.lru.erase(it);
    }
};

InProcessCache::InProcessCache(std::size_t max_bytes, std::int64_t ttl_seconds,
                               int shards)
    : impl_(new Impl(max_bytes, ttl_seconds, shards < 1 ? 1 : shards)) {}

InProcessCache::~InProcessCache() { delete impl_; }

bool InProcessCache::Get(const std::string& key, std::string* value) {
    Impl::Shard& s = impl_->For(key);
    std::lock_guard<std::mutex> lock(s.m);

    const auto it = s.index.find(key);
    if (it == s.index.end()) { ++s.misses; return false; }

    if (it->second->expires_at <= NowSeconds()) {
        Impl::Drop(s, it->second);
        ++s.expirations;
        ++s.misses;
        return false;
    }
    *value = it->second->value;
    s.lru.splice(s.lru.begin(), s.lru, it->second);   // most recently used
    ++s.hits;
    return true;
}

void InProcessCache::Put(const std::string& key, std::string value) {
    Impl::Shard& s = impl_->For(key);
    std::lock_guard<std::mutex> lock(s.m);

    const auto existing = s.index.find(key);
    if (existing != s.index.end()) Impl::Drop(s, existing->second);

    const std::size_t cost = key.size() + value.size();
    // An entry larger than the whole shard budget is not cached rather than
    // evicting everything to make room for something that will itself be
    // evicted by the next Put.
    if (cost > impl_->max_bytes_per_shard) return;

    s.lru.push_front(Impl::Entry{key, std::move(value),
                                 NowSeconds() + impl_->ttl});
    s.index[key] = s.lru.begin();
    s.bytes += cost;

    while (s.bytes > impl_->max_bytes_per_shard && !s.lru.empty()) {
        Impl::Drop(s, std::prev(s.lru.end()));
        ++s.evictions;
    }
}

CacheStats InProcessCache::Stats() const {
    CacheStats out;
    for (const auto& s : impl_->shards) {
        std::lock_guard<std::mutex> lock(s.m);
        out.hits += s.hits;
        out.misses += s.misses;
        out.evictions += s.evictions;
        out.expirations += s.expirations;
        out.entries += s.index.size();
        out.bytes += s.bytes;
    }
    return out;
}

void InProcessCache::Clear() {
    for (auto& s : impl_->shards) {
        std::lock_guard<std::mutex> lock(s.m);
        s.lru.clear();
        s.index.clear();
        s.bytes = 0;
    }
}

}  // namespace xkl::analysis
