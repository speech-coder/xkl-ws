// The work pool: parallelism, bounded queue, and clean shutdown.
//
// C++ for the usual reason - the Python suite drives separate processes and
// cannot reach shared in-process state.
//
// The bound is the property that matters. An unbounded queue turns overload
// into unbounded memory and unbounded latency: the request still runs, just
// long after anyone wanted it. Refusing early is the only answer that tells
// the caller something true.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "work_pool.h"

namespace {
int failures = 0;
void Check(const std::string& what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}
}  // namespace

int main() {
    using xkl::service::WorkPool;
    using namespace std::chrono_literals;

    {
        WorkPool pool(4, 100);
        std::atomic<int> done{0};
        for (int i = 0; i < 40; ++i)
            pool.Submit([&] { std::this_thread::sleep_for(1ms); ++done; });
        for (int i = 0; i < 200 && done.load() < 40; ++i)
            std::this_thread::sleep_for(5ms);
        Check("every submitted job runs", done.load() == 40);
        Check("completions are counted", pool.Stats().completed == 40);
    }

    {
        // Four workers on jobs of 50 ms: serial would be 500 ms, parallel
        // about 125. Anything near serial means the pool is not parallel.
        WorkPool pool(4, 100);
        std::atomic<int> done{0};
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i)
            pool.Submit([&] { std::this_thread::sleep_for(50ms); ++done; });
        while (done.load() < 10) std::this_thread::sleep_for(2ms);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        std::printf("     (10 jobs x 50 ms on 4 workers took %lld ms)\n",
                    static_cast<long long>(ms));
        Check("work runs in parallel, not serially", ms < 300);
    }

    {
        // Bounded queue. One worker held busy, capacity 3: the fourth waiting
        // job must be refused rather than queued.
        WorkPool pool(1, 3);
        std::atomic<bool> release{false};
        pool.Submit([&] { while (!release.load()) std::this_thread::sleep_for(1ms); });
        std::this_thread::sleep_for(20ms);      // let it start

        int accepted = 0, refused = 0;
        for (int i = 0; i < 10; ++i)
            (pool.Submit([] {}) ? accepted : refused)++;

        Check("the queue bound is enforced", accepted == 3);
        Check("excess work is refused, not queued", refused == 7);
        Check("rejections are counted", pool.Stats().rejected == 7);
        release = true;
    }

    {
        // Refusal must be recoverable: once the backlog drains, the pool
        // accepts again. A pool that stays closed after one burst would turn a
        // transient spike into an outage.
        WorkPool pool(2, 2);
        std::atomic<bool> release{false};
        for (int i = 0; i < 2; ++i)
            pool.Submit([&] { while (!release.load()) std::this_thread::sleep_for(1ms); });
        std::this_thread::sleep_for(20ms);
        while (pool.Submit([] {})) {}           // fill the queue
        Check("full pool refuses", !pool.Submit([] {}));
        release = true;
        bool recovered = false;
        for (int i = 0; i < 200; ++i) {
            if (pool.Submit([] {})) { recovered = true; break; }
            std::this_thread::sleep_for(5ms);
        }
        Check("the pool accepts again once the backlog drains", recovered);
    }

    {
        // Destruction must drain rather than abandon: a job already queued
        // when shutdown begins still runs, so a response is never silently
        // dropped.
        std::atomic<int> ran{0};
        {
            WorkPool pool(2, 100);
            for (int i = 0; i < 20; ++i)
                pool.Submit([&] { std::this_thread::sleep_for(2ms); ++ran; });
        }
        Check("shutdown drains the queue rather than abandoning it",
              ran.load() == 20);
    }

    std::printf(failures == 0 ? "\nALL CHECKS PASSED\n"
                              : "\n%d CHECK(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
