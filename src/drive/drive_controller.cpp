#include "drive/drive_controller.h"

#include <algorithm>
#include <cmath>

#include "serial/protocol.h"

namespace {
constexpr int kDefaultResistanceMohm = 10000;   // what the firmware assumes when it gets 0
}

using std::chrono::steady_clock;

DriveController::DriveController(std::unique_ptr<IDrive> drive,
                                 std::chrono::milliseconds watchdog,
                                 std::chrono::milliseconds period)
    : drive_(std::move(drive)), watchdog_(watchdog), period_(period),
      timer_(period, [this] { tick(); })
{
}

DriveController::~DriveController()
{
    stop();
}

bool DriveController::start(std::string& error)
{
    if (running_) {
        return true;
    }
    if (!drive_->open(error)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_setpoint_ = steady_clock::now();
        latched_ = true;
        target_enable_ = false;
        target_speed_ = 0;
        target_current_mode_ = false;
        target_current_ma_ = 0;
    }
    running_ = true;
    timer_.start();
    return true;
}

void DriveController::stop()
{
    if (!running_.exchange(false)) {
        return;
    }
    timer_.stop();   // waits for a running tick to finish
    int applied = 0;
    uint8_t status = 0;
    drive_->setDrive(false, 0, applied, status);   // best effort
    drive_->close();
}

bool DriveController::setSetpoint(bool enable, int speed)
{
    return applySetpoint(enable, false, std::max(-100, std::min(100, speed)), 0, 0);
}

bool DriveController::setCurrentSetpoint(bool enable, int milliamps, int resistance_mohm)
{
    milliamps = std::max(-CURRENT_SETPOINT_MAX_MA, std::min(CURRENT_SETPOINT_MAX_MA, milliamps));
    resistance_mohm = resistance_mohm <= 0 ? kDefaultResistanceMohm
                                           : std::max(10, std::min(655350, resistance_mohm));
    return applySetpoint(enable, true, 0, milliamps, resistance_mohm);
}

bool DriveController::applySetpoint(bool enable, bool current_mode, int speed, int milliamps, int resistance_mohm)
{
    std::lock_guard<std::mutex> lock(mutex_);
    last_setpoint_ = steady_clock::now();
    if (!enable) {
        endProfile("the drive was switched off");
        target_enable_ = false;
        target_speed_ = 0;
        target_current_ma_ = 0;
        target_current_mode_ = current_mode;   // the client's chosen mode, also while the drive is off
        latched_ = false;            // the client re-armed
        ignored_reported_ = false;
        return true;
    }
    if (latched_) {
        if (!ignored_reported_) {
            ignored_reported_ = true;
            addEvent("warn", "Enable ignored: send a setpoint with enable=false first");
        }
        return false;
    }
    target_enable_ = true;
    if (!profile_active_) {          // while a profile plays, tick() sets the speed (duty cycle mode only)
        target_current_mode_ = current_mode;
        if (current_mode) {
            target_speed_ = 0;
            target_current_ma_ = milliamps;
            motor_resistance_mohm_ = resistance_mohm;
        } else {
            target_speed_ = speed;
            target_current_ma_ = 0;
        }
    }
    return true;
}

void DriveController::endProfile(const std::string& how)
{
    if (!profile_active_) {
        return;
    }
    profile_active_ = false;
    target_speed_ = 0;
    addEvent("warn", "Profile " + std::to_string(profile_id_) + " aborted: " + how);
}

bool DriveController::startProfile(int id, const Profile& profile, std::string& error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (profile_active_) {
        error = "A profile is already running";
        return false;
    }
    if (latched_ || !target_enable_) {
        error = "Switch the drive on first";
        return false;
    }
    if (target_current_mode_) {
        error = "Profiles need the duty cycle mode";
        return false;
    }
    if (!status_.link_ok) {
        error = "No link to the drive";
        return false;
    }
    profile_ = profile;
    profile_active_ = true;
    profile_id_ = id;
    profile_start_ = steady_clock::now();
    profile_start_ms_ = std::chrono::duration_cast<std::chrono::milliseconds>(profile_start_ - created_).count();
    profile_length_ms_ = static_cast<int64_t>(profile.totalSeconds() * 1000.0 + 0.5);
    target_speed_ = 0;
    status_.profile_running = true;
    status_.profile_id = id;
    status_.profile_length_ms = profile_length_ms_;
    status_.profile_elapsed_ms = 0;
    addEvent("info", "Profile " + std::to_string(id) + " started, " +
                         std::to_string(profile.totalSeconds()).substr(0, 5) + " s");
    return true;
}

void DriveController::abortProfile()
{
    std::lock_guard<std::mutex> lock(mutex_);
    endProfile("stopped by the user");
}

void DriveController::disableAndLatch(const std::string& level, const std::string& text)
{
    endProfile(text);
    target_enable_ = false;
    target_speed_ = 0;
    target_current_ma_ = 0;
    latched_ = true;
    ignored_reported_ = false;
    addEvent(level, text);
}

void DriveController::emergencyStop()
{
    std::lock_guard<std::mutex> lock(mutex_);
    disableAndLatch("warn", "Emergency stop");
}

void DriveController::clientGone()
{
    std::lock_guard<std::mutex> lock(mutex_);
    disableAndLatch("info", "Client disconnected, drive disabled");
}

DriveStatus DriveController::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    DriveStatus copy = status_;
    copy.latched = latched_;
    return copy;
}

std::vector<DriveController::Event> DriveController::eventsSince(uint64_t& cursor) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Event> result;
    for (const Event& event : events_) {
        if (event.id > cursor) {
            result.push_back(event);
            cursor = event.id;
        }
    }
    return result;
}

uint64_t DriveController::latestEventId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return next_event_id_ - 1;
}

void DriveController::addEvent(const std::string& level, const std::string& text)
{
    events_.push_back(Event{next_event_id_++, level, text});
    if (events_.size() > 100) {
        events_.erase(events_.begin());
    }
}

void DriveController::tick()
{
    bool enable = false;
    int speed = 0;
    bool current_mode = false;
    int current_ma = 0;
    int resistance_mohm = kDefaultResistanceMohm;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (target_enable_ && steady_clock::now() - last_setpoint_ > watchdog_) {
            disableAndLatch("warn", "Watchdog: no setpoint received, drive disabled");
        }
        if (profile_active_) {
            const double elapsed = std::chrono::duration<double>(steady_clock::now() - profile_start_).count();
            if (elapsed >= profile_.totalSeconds()) {
                profile_active_ = false;
                target_speed_ = 0;
                addEvent("info", "Profile " + std::to_string(profile_id_) + " finished");
            } else {
                target_speed_ = static_cast<int>(std::lround(profile_.speedAt(elapsed)));
            }
        }
        enable = target_enable_;
        speed = enable ? target_speed_ : 0;
        current_mode = enable && target_current_mode_;
        current_ma = current_mode ? target_current_ma_ : 0;
        resistance_mohm = motor_resistance_mohm_;
    }

    // Talk to the drive without holding the lock: an exchange can take a second.
    int applied = 0;
    uint8_t command_status = 0;
    int milliamps = 0;
    int millivolts = 0;
    bool current_valid = false;
    const bool command_ok = current_mode
        ? drive_->setDriveCurrent(true, current_ma, resistance_mohm, applied, command_status)
        : drive_->setDrive(enable, speed, applied, command_status);
    const bool current_ok = command_ok && drive_->readCurrent(milliamps, millivolts, current_valid);
    const bool link_ok = command_ok && current_ok;

    // The encoder does not count towards the link state: firmware without
    // encoder support still drives the motor. encoder_supported_ is only
    // touched by this thread.
    int32_t encoder_counts = 0;
    int encoder_cps = 0;
    bool encoder_valid = false;
    const bool ask_encoder = link_ok && encoder_supported_;
    const bool encoder_ok = ask_encoder && drive_->readEncoder(encoder_counts, encoder_cps, encoder_valid);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (link_ok) {
            failures_ = 0;
            if (!status_.link_ok) {
                status_.link_ok = true;
                addEvent("info", "Link to the drive is up");
                encoder_supported_ = true;   // the firmware may have changed: ask again
                encoder_misses_ = 0;
            }
        } else if (++failures_ == 3) {
            status_.link_ok = false;
            addEvent("error", "No reply from the drive");
            endProfile("no link to the drive");
        }
        if (command_ok) {
            status_.enabled = enable && command_status == 0;
            status_.target_speed = speed;
            status_.current_mode = target_current_mode_;
            status_.target_current_ma = current_ma;
            status_.applied_speed = applied;
            if (command_status != 0 && command_status != last_command_status_) {
                if (current_mode && command_status == COMMAND_STATUS_SENSOR_ERROR) {
                    addEvent("warn", "The drive cannot hold a current: its current sensor does not work");
                } else if (current_mode && command_status == COMMAND_STATUS_INVALID) {
                    addEvent("warn", "The drive refused current control (firmware without current control?)");
                } else {
                    addEvent("warn", "The drive refused the command (status " +
                                         std::to_string(command_status) + ")");
                }
            }
            last_command_status_ = command_status;
        }
        if (current_ok) {
            status_.current_valid = current_valid;
            status_.milliamps = milliamps;
            status_.millivolts = millivolts;
        }
        if (encoder_ok) {
            encoder_misses_ = 0;
            status_.encoder_valid = encoder_valid;
            status_.encoder_counts = encoder_counts;
            status_.encoder_cps = encoder_cps;
        } else if (ask_encoder && ++encoder_misses_ == 3) {
            encoder_supported_ = false;
            status_.encoder_valid = false;
            addEvent("warn", "The drive does not answer encoder requests (firmware without "
                             "encoder support?). Encoder readout is off until the link is restored.");
        }
        // Stamp the status with the time of this cycle, so a client can place
        // every sample on a real time axis (recording, step responses).
        status_.time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(steady_clock::now() - created_).count();
        status_.profile_running = profile_active_;
        if (profile_active_) {
            status_.profile_elapsed_ms = std::min(status_.time_ms - profile_start_ms_, profile_length_ms_);
        }
    }
}
