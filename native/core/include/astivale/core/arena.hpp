#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

namespace astivale::core {

// Phase 1 core: bump arena. Deterministic allocation order, no
// per-object free; reset() rewinds for the next tick/frame epoch.
// Overflow returns nullptr (caller decides; Memory Governor later),
// never throws and never silently grows past the budget cap.
class Arena {
 public:
  explicit Arena(size_t capacity_bytes)
      : capacity_(capacity_bytes),
        base_(static_cast<uint8_t*>(std::malloc(capacity_bytes))) {}
  ~Arena() { std::free(base_); }
  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;

  void* alloc(size_t bytes, size_t align = alignof(void*)) {
    if (!base_ || align == 0 || (align & (align - 1)) != 0) return nullptr;
    // Align the absolute address, not the offset: malloc only
    // guarantees 16 B, so offset alignment breaks for align > 16
    // whenever the base is not itself aligned (found 2027-01-01:
    // ASan masked it, plain malloc exposed it).
    uintptr_t cur = reinterpret_cast<uintptr_t>(base_ + used_);
    uintptr_t aligned_addr = (cur + align - 1) & ~(uintptr_t)(align - 1);
    size_t aligned = used_ + static_cast<size_t>(aligned_addr - cur);
    if (aligned > capacity_ || bytes > capacity_ - aligned) return nullptr;
    void* p = base_ + aligned;
    used_ = aligned + bytes;
    if (used_ > high_water_) high_water_ = used_;
    return p;
  }

  template <typename T>
  T* alloc_array(size_t count) {
    if (count > SIZE_MAX / sizeof(T)) return nullptr;
    return static_cast<T*>(alloc(count * sizeof(T), alignof(T)));
  }

  void reset() { used_ = 0; }
  size_t used() const { return used_; }
  size_t capacity() const { return capacity_; }
  size_t high_water() const { return high_water_; }
  bool ok() const { return base_ != nullptr; }

 private:
  size_t capacity_;
  uint8_t* base_;
  size_t used_ = 0;
  size_t high_water_ = 0;
};

// Fixed-capacity pool with deterministic LIFO free list: allocation
// order depends only on the alloc/free sequence, never on addresses
// handed out by the OS (indices are the stable handle).
template <typename T, size_t Capacity>
class Pool {
 public:
  // Returns index or -1 when full.
  int32_t alloc() {
    if (free_count_ > 0) return free_list_[--free_count_];
    if (next_ >= Capacity) return -1;
    return static_cast<int32_t>(next_++);
  }
  void free(int32_t index) {
    if (index < 0 || static_cast<size_t>(index) >= next_) return;
    if (free_count_ < Capacity) free_list_[free_count_++] = index;
  }
  T& operator[](int32_t index) { return items_[index]; }
  const T& operator[](int32_t index) const { return items_[index]; }
  size_t live() const { return next_ - free_count_; }
  static constexpr size_t capacity() { return Capacity; }

 private:
  T items_[Capacity];
  int32_t free_list_[Capacity];
  size_t next_ = 0;
  size_t free_count_ = 0;
};

}  // namespace astivale::core
