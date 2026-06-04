#pragma once

#include <cstdint>
#include <chrono>

namespace game {

class DayNightClock {
  public:
    DayNightClock() noexcept;

    void tick() noexcept;
    uint8_t daylight() const noexcept;   // 0 = night, 255 = day
    float light_level() const noexcept;   // 0.0 - 1.0 for rendering
    float time_of_day_24h() const noexcept;  // 0.0 - 24.0 (simulated clock)

    uint64_t days_elapsed() const noexcept;  // number of full 0-24h cycles completed
    double elapsed_in_day_seconds() const noexcept;  // seconds within current day-night cycle (for save)
    void set_days_elapsed(uint64_t days) noexcept;
    void set_elapsed(double seconds) noexcept;  // set elapsed_in_day and adjust start_time_

  private:
    void load_config() noexcept;

    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Duration = std::chrono::duration<double>;

    TimePoint start_time_;
    double elapsed_in_day_ = 0.0;
    double day_length_ = 720.0;
    double day_duration_ = 360.0;
    double night_duration_ = 360.0;
    double transition_seconds_ = 30.0;
    uint8_t daylight_ = 255;
    uint64_t days_elapsed_ = 0;
};

} // namespace game
