#pragma once
//
// Section 5's work pool: DSP off the event loop, with explicit backpressure.
//
// Why this exists, measured rather than assumed (CONTINUING.md): running the
// analysis synchronously in the handler meant Drogon's event loop was blocked
// for the duration. GET /health went from 0.69 ms median idle to 547 ms under
// eight concurrent analyses, peaking at 1.3 s - a liveness probe with a
// one-second timeout would fail under ordinary load and an orchestrator would
// restart a service that is working perfectly. Throughput also plateaued at
// four, the event-loop count, however many clients were waiting.
//
// Two pools, as section 5 specifies:
//   I/O threads   Drogon's own, sized to the cores. HTTP, sockets, disk.
//   work pool     this. CPU-bound DSP only, with a BOUNDED queue.
//
// The bound is the point. An unbounded queue converts overload into unbounded
// memory and unbounded latency - the request still runs, just far too late to
// be wanted. Refusing early with 503 and Retry-After tells the caller
// something true.
//
#include <cstddef>
#include <functional>
#include <memory>

namespace xkl::service {

struct WorkPoolStats {
    std::size_t queued = 0;      // waiting, not yet started
    std::size_t running = 0;
    std::size_t workers = 0;
    std::size_t capacity = 0;
    unsigned long long accepted = 0;
    unsigned long long rejected = 0;   // queue was full
    unsigned long long completed = 0;
};

class WorkPool {
public:
    // `workers` defaults to hardware_concurrency(); `capacity` is the maximum
    // number of jobs waiting, not counting those already running.
    WorkPool(std::size_t workers, std::size_t capacity);
    ~WorkPool();

    WorkPool(const WorkPool&) = delete;
    WorkPool& operator=(const WorkPool&) = delete;

    // Returns false when the queue is full - the caller answers 503 rather
    // than accepting work it cannot do in time.
    bool Submit(std::function<void()> job);

    WorkPoolStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace xkl::service
