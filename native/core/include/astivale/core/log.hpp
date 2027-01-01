#pragma once
// Phase 1 minimal logging: fixed-size ring buffer, no allocation, no
// platform dependency. Callers drain entries to logcat/file/headless
// stdout; the sim never formats or blocks on I/O. Messages truncate.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astivale::core {

enum class LogLevel : uint8_t { kDebug = 0, kInfo = 1, kWarn = 2, kError = 3 };

inline const char* log_level_name(LogLevel level) {
  switch (level) {
    case LogLevel::kDebug: return "DEBUG";
    case LogLevel::kInfo: return "INFO";
    case LogLevel::kWarn: return "WARN";
    case LogLevel::kError: return "ERROR";
  }
  return "?";
}

struct LogEntry {
  uint64_t seq = 0;
  uint64_t tick = 0;
  LogLevel level = LogLevel::kInfo;
  char tag[16] = {};
  char message[112] = {};
};

template <size_t Capacity = 256>
class LogRing {
 public:
  void set_min_level(LogLevel level) { min_level_ = level; }
  LogLevel min_level() const { return min_level_; }

  // Returns false when filtered out. Overwrites oldest when full and
  // counts the loss in dropped() so gaps are never silent.
  bool push(LogLevel level, uint64_t tick, const char* tag,
            const char* message) {
    if (static_cast<uint8_t>(level) < static_cast<uint8_t>(min_level_))
      return false;
    LogEntry& e = entries_[head_];
    if (size_ == Capacity) ++dropped_; else ++size_;
    e.seq = next_seq_++;
    e.tick = tick;
    e.level = level;
    copy_trunc(e.tag, sizeof(e.tag), tag);
    copy_trunc(e.message, sizeof(e.message), message);
    head_ = (head_ + 1) % Capacity;
    return true;
  }

  size_t size() const { return size_; }
  uint64_t dropped() const { return dropped_; }
  uint64_t next_seq() const { return next_seq_; }

  // Oldest-first access: at(0) is the oldest retained entry.
  const LogEntry& at(size_t i) const {
    size_t start = (head_ + Capacity - size_) % Capacity;
    return entries_[(start + i) % Capacity];
  }

 private:
  static void copy_trunc(char* dst, size_t cap, const char* src) {
    if (!src) src = "";
    size_t n = 0;
    while (n + 1 < cap && src[n]) { dst[n] = src[n]; ++n; }
    dst[n] = '\0';
  }
  std::array<LogEntry, Capacity> entries_{};
  size_t head_ = 0;
  size_t size_ = 0;
  uint64_t next_seq_ = 0;
  uint64_t dropped_ = 0;
  LogLevel min_level_ = LogLevel::kDebug;
};

}  // namespace astivale::core
