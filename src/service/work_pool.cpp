#include "work_pool.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace xkl::service {

struct WorkPool::Impl {
    mutable std::mutex m;
    std::condition_variable cv;
    std::deque<std::function<void()>> queue;
    std::vector<std::thread> workers;
    std::size_t capacity = 0;
    std::size_t running = 0;
    unsigned long long accepted = 0, rejected = 0, completed = 0;
    bool stopping = false;

    void Loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&] { return stopping || !queue.empty(); });
                if (stopping && queue.empty()) return;
                job = std::move(queue.front());
                queue.pop_front();
                ++running;
            }
            // Outside the lock: a job runs for milliseconds, and holding the
            // mutex across it would serialise the pool down to one worker.
            job();
            {
                std::lock_guard<std::mutex> lock(m);
                --running;
                ++completed;
            }
        }
    }
};

WorkPool::WorkPool(std::size_t workers, std::size_t capacity)
    : impl_(new Impl) {
    impl_->capacity = capacity;
    if (workers == 0) workers = 1;
    for (std::size_t i = 0; i < workers; ++i)
        impl_->workers.emplace_back([this] { impl_->Loop(); });
}

WorkPool::~WorkPool() {
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stopping = true;
    }
    impl_->cv.notify_all();
    for (auto& t : impl_->workers) if (t.joinable()) t.join();
}

bool WorkPool::Submit(std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        if (impl_->stopping) return false;
        if (impl_->queue.size() >= impl_->capacity) {
            ++impl_->rejected;
            return false;
        }
        impl_->queue.push_back(std::move(job));
        ++impl_->accepted;
    }
    impl_->cv.notify_one();
    return true;
}

WorkPoolStats WorkPool::Stats() const {
    std::lock_guard<std::mutex> lock(impl_->m);
    WorkPoolStats s;
    s.queued    = impl_->queue.size();
    s.running   = impl_->running;
    s.workers   = impl_->workers.size();
    s.capacity  = impl_->capacity;
    s.accepted  = impl_->accepted;
    s.rejected  = impl_->rejected;
    s.completed = impl_->completed;
    return s;
}

}  // namespace xkl::service
