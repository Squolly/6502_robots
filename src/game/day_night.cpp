#include "game/day_night.hpp"

#include <cmath>
#include <fstream>
#include <regex>
#include <sstream>

namespace game {

namespace {

double parse_json_double(const std::string& json, const std::string& key, double fallback) noexcept {
    std::smatch m;
    const std::regex re("\"" + key + "\"\\s*:\\s*([0-9eE+\\-.]+)");
    if (!std::regex_search(json, m, re) || m.size() < 2) {
        return fallback;
    }
    try {
        return std::stod(m[1].str());
    } catch (...) {
        return fallback;
    }
}

} // namespace

DayNightClock::DayNightClock() noexcept : start_time_(Clock::now()) {
    load_config();
}

void DayNightClock::load_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();

    size_t day_night_pos = json.find("\"daylight\"");
    if (day_night_pos == std::string::npos) {
        day_night_pos = json.find("\"day_night\"");
    }
    if (day_night_pos != std::string::npos) {
        const std::string fragment = json.substr(day_night_pos);
        day_length_ = parse_json_double(fragment, "day_length_seconds", 720.0);
        day_duration_ = parse_json_double(fragment, "day_duration_seconds", 360.0);
        night_duration_ = parse_json_double(fragment, "night_duration_seconds", 360.0);
        transition_seconds_ = parse_json_double(fragment, "transition_seconds", 30.0);
    }
}

void DayNightClock::tick() noexcept {
    const auto now = Clock::now();
    double elapsed = std::chrono::duration<double>(now - start_time_).count();

    // Phase layout: day -> transition -> night -> transition -> day
    const double day_end = day_duration_;
    const double trans1_end = day_end + transition_seconds_;
    const double night_end = trans1_end + night_duration_;
    const double trans2_end = night_end + transition_seconds_;
    const double cycle_length = trans2_end;

    while (elapsed >= cycle_length) {
        start_time_ += std::chrono::duration_cast<Clock::duration>(Duration(cycle_length));
        elapsed -= cycle_length;
        ++days_elapsed_;
    }
    elapsed_in_day_ = elapsed;

    double level;
    if (elapsed < day_end) {
        level = 1.0;  // full day
    } else if (elapsed < trans1_end) {
        const double t = (elapsed - day_end) / transition_seconds_;
        level = 1.0 - t * t * (3.0 - 2.0 * t);  // smoothstep: ease-in-out
    } else if (elapsed < night_end) {
        level = 0.0;  // full night
    } else if (elapsed < trans2_end) {
        const double t = (elapsed - night_end) / transition_seconds_;
        level = t * t * (3.0 - 2.0 * t);  // smoothstep: ease-in-out
    } else {
        level = 1.0;  // wrap
    }

    daylight_ = static_cast<uint8_t>(std::clamp(static_cast<int>(level * 255.0 + 0.5), 0, 255));
}

uint8_t DayNightClock::daylight() const noexcept {
    return daylight_;
}

float DayNightClock::light_level() const noexcept {
    return static_cast<float>(daylight_) / 255.0f;
}

float DayNightClock::time_of_day_24h() const noexcept {
    const double cycle = day_duration_ + transition_seconds_ + night_duration_ + transition_seconds_;
    if (cycle <= 0.0) {
        return 6.0f;
    }
    const float frac = static_cast<float>(elapsed_in_day_ / cycle);
    return std::fmod(frac * 24.0f + 6.0f, 24.0f);  // 6:00 at start of day
}

uint64_t DayNightClock::days_elapsed() const noexcept {
    return days_elapsed_;
}

double DayNightClock::elapsed_in_day_seconds() const noexcept {
    return elapsed_in_day_;
}

void DayNightClock::set_days_elapsed(uint64_t days) noexcept {
    days_elapsed_ = days;
}

void DayNightClock::set_elapsed(double seconds) noexcept {
    const double cycle = day_duration_ + transition_seconds_ + night_duration_ + transition_seconds_;
    if (cycle <= 0.0) {
        return;
    }
    elapsed_in_day_ = std::fmod(seconds, cycle);
    if (elapsed_in_day_ < 0.0) {
        elapsed_in_day_ += cycle;
    }
    start_time_ = Clock::now() - std::chrono::duration_cast<Clock::duration>(Duration(elapsed_in_day_));
}

} // namespace game
