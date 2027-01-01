#pragma once
// ADR 0018 slice 4 (core): game clock. Converts real frame
// time into whole sim ticks at pause/1x/2x/4x. One tick is
// 1/60 game-second at 1x (3600 ticks = one game month in
// the monthly step). Integer microsecond accumulator: no
// float drift, same frame sequence -> same tick sequence
// on every device. Anti-spiral cap: a long stall (app
// resume, thermal throttle) yields at most kMaxTicksPerFrame
// and drops the backlog visibly via dropped_ticks, so game
// time slows instead of the phone heating to catch up
// (master plan thermal rule). Thermal severe halves speed.
#include <cstdint>

namespace astivale::sim {

enum class GameSpeed : uint32_t {
  kPaused = 0,
  kNormal = 1,
  kFast = 2,
  kVeryFast = 4,
};

class GameClock {
 public:
  static constexpr int64_t kTickMicrosAtNormal = 1000000 / 60;
  static constexpr int64_t kMaxTicksPerFrame = 240;  // 4 s at 1x

  void set_speed(GameSpeed speed) { speed_ = speed; }
  GameSpeed speed() const { return speed_; }
  void set_thermal_severe(bool severe) { thermal_severe_ = severe; }
  bool thermal_severe() const { return thermal_severe_; }
  int64_t dropped_ticks() const { return dropped_; }
  int64_t total_ticks() const { return total_; }

  // Advance by one rendered frame of frame_micros real time;
  // returns whole ticks the caller must run now. Hostile
  // frame times (negative, absurd) clamp.
  int64_t advance(int64_t frame_micros) {
    if (frame_micros < 0) frame_micros = 0;
    if (frame_micros > 60000000) frame_micros = 60000000;
    const int64_t mult = static_cast<int64_t>(speed_);
    if (mult == 0) {
      accumulator_micros_ = 0;  // pause drops no backlog
      return 0;
    }
    // Effective micros of game time this frame.
    __int128 game_micros =
        static_cast<__int128>(frame_micros) * mult;
    if (thermal_severe_) game_micros /= 2;
    accumulator_micros_ += static_cast<int64_t>(game_micros);
    int64_t ticks = accumulator_micros_ / kTickMicrosAtNormal;
    accumulator_micros_ -= ticks * kTickMicrosAtNormal;
    if (ticks > kMaxTicksPerFrame) {
      dropped_ += ticks - kMaxTicksPerFrame;
      ticks = kMaxTicksPerFrame;
      accumulator_micros_ = 0;
    }
    total_ += ticks;
    return ticks;
  }

 private:
  GameSpeed speed_ = GameSpeed::kNormal;
  bool thermal_severe_ = false;
  int64_t accumulator_micros_ = 0;
  int64_t dropped_ = 0;
  int64_t total_ = 0;
};

}  // namespace astivale::sim
