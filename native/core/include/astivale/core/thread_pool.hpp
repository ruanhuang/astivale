#pragma once
// Phase 1 persistent thread pool: replaces spawn-per-call
// parallel_for (measured ~46-370 us/dispatch overhead, see jobs.hpp).
// Determinism contract unchanged: fixed contiguous slices, fn writes
// only inside [begin, end); slice claiming order may vary but slices
// are disjoint, so results never depend on worker count or timing.
//
// Each dispatch is a heap Job held by shared_ptr: a worker that wakes
// late for generation N keeps operating on job N (its slice counter
// is already exhausted) and can never touch job N+1's fields. TSan
// caught the shared-fields version racing exactly there.
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace astivale::core {

class ThreadPool {
 public:
  explicit ThreadPool(int workers) {
    int n = workers < 1 ? 1 : workers;
    for (int i = 1; i < n; ++i)
      threads_.emplace_back([this] { worker_loop(); });
  }
  ~ThreadPool() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      stop_ = true;
      ++generation_;
    }
    cv_.notify_all();
    for (auto& t : threads_) t.join();
  }
  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

  int workers() const { return static_cast<int>(threads_.size()) + 1; }

  template <typename Fn>
  void parallel_for(size_t count, Fn&& fn) {
    if (count == 0) return;
    const size_t slices = threads_.size() + 1;
    if (slices == 1 || count < 4096) {
      fn(size_t{0}, count);
      return;
    }
    auto job = std::make_shared<Job>();
    job->fn = [&fn](size_t b, size_t e) { fn(b, e); };
    job->count = count;
    job->slices = slices;
    {
      std::lock_guard<std::mutex> lk(mu_);
      current_ = job;
      ++generation_;
    }
    cv_.notify_all();
    run_slices(*job);
    std::unique_lock<std::mutex> lk(job->mu);
    job->done_cv.wait(lk, [&job] {
      return job->done_slices.load() >= job->slices;
    });
  }

 private:
  struct Job {
    std::function<void(size_t, size_t)> fn;
    size_t count = 0;
    size_t slices = 0;
    std::atomic<size_t> next_slice{0};
    std::atomic<size_t> done_slices{0};
    std::mutex mu;
    std::condition_variable done_cv;
  };

  static void run_slices(Job& job) {
    const size_t per = (job.count + job.slices - 1) / job.slices;
    for (;;) {
      size_t s = job.next_slice.fetch_add(1);
      if (s >= job.slices) return;
      size_t begin = s * per;
      if (begin < job.count) {
        size_t end = begin + per < job.count ? begin + per : job.count;
        job.fn(begin, end);
      }
      if (job.done_slices.fetch_add(1) + 1 >= job.slices) {
        std::lock_guard<std::mutex> lk(job.mu);
        job.done_cv.notify_all();
      }
    }
  }

  void worker_loop() {
    uint64_t seen = 0;
    for (;;) {
      std::shared_ptr<Job> job;
      {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait(lk, [this, seen] {
          return stop_ || generation_ != seen;
        });
        if (stop_) return;
        seen = generation_;
        job = current_;
      }
      if (job) run_slices(*job);
    }
  }

  std::vector<std::thread> threads_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  uint64_t generation_ = 0;
  std::shared_ptr<Job> current_;
};

}  // namespace astivale::core
