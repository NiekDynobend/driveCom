#include "drive/sim_drive.h"

#include <algorithm>
#include <cmath>

bool SimDrive::open(std::string&)
{
    opened_ = true;
    last_ = std::chrono::steady_clock::now();
    return true;
}

void SimDrive::close()
{
    opened_ = false;
    enabled_ = false;
    target_ = 0;
    speed_ = 0.0;
    position_ = 0.0;
}

void SimDrive::advance()
{
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - last_).count();
    last_ = now;
    const double step = std::min(1.0, dt / 0.3);   // time constant about 0.3 s
    const double before = speed_;
    speed_ += (target_ - speed_) * step;
    position_ += 0.5 * (before + speed_) * kCountsPerSecondPerPercent * dt;
}

bool SimDrive::setDrive(bool enable, int speed, int& applied, uint8_t& status)
{
    if (!opened_) {
        return false;
    }
    advance();
    if (speed < -100 || speed > 100) {
        applied = 0;
        status = 1;   // COMMAND_STATUS_INVALID
        return true;
    }
    enabled_ = enable;
    target_ = enable ? speed : 0;
    applied = target_;
    status = 0;
    return true;
}

bool SimDrive::readCurrent(int& milliamps, int& millivolts, bool& valid)
{
    if (!opened_) {
        return false;
    }
    advance();
    const int noise = static_cast<int>(random_() % 11) - 5;
    const int magnitude = static_cast<int>(std::lround(std::fabs(speed_) * 6.0)) + (enabled_ ? 40 : 0);
    milliamps = (speed_ < 0 ? -magnitude : magnitude) + (enabled_ ? noise : 0);
    millivolts = 12000;
    valid = true;
    return true;
}

bool SimDrive::readEncoder(int32_t& counts, int& counts_per_second, bool& valid)
{
    if (!opened_) {
        return false;
    }
    advance();
    counts = static_cast<int32_t>(std::llround(position_));
    counts_per_second = static_cast<int>(std::lround(speed_ * kCountsPerSecondPerPercent));
    valid = true;
    return true;
}
