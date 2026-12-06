#include "drive/drive_controller.h"

#include <algorithm>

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
    speed = std::max(-100, std::min(100, speed));
    std::lock_guard<std::mutex> lock(mutex_);
    last_setpoint_ = steady_clock::now();
    if (!enable) {
        target_enable_ = false;
        target_speed_ = 0;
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
    target_speed_ = speed;
    return true;
}

void DriveController::disableAndLatch(const std::string& level, const std::string& text)
{
    target_enable_ = false;
    target_speed_ = 0;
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
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (target_enable_ && steady_clock::now() - last_setpoint_ > watchdog_) {
            disableAndLatch("warn", "Watchdog: no setpoint received, drive disabled");
        }
        enable = target_enable_;
        speed = enable ? target_speed_ : 0;
    }

    // Talk to the drive without holding the lock: an exchange can take a second.
    int applied = 0;
    uint8_t command_status = 0;
    int milliamps = 0;
    int millivolts = 0;
    bool current_valid = false;
    const bool command_ok = drive_->setDrive(enable, speed, applied, command_status);
    const bool current_ok = command_ok && drive_->readCurrent(milliamps, millivolts, current_valid);
    const bool link_ok = command_ok && current_ok;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (link_ok) {
            failures_ = 0;
            if (!status_.link_ok) {
                status_.link_ok = true;
                addEvent("info", "Link to the drive is up");
            }
        } else if (++failures_ == 3) {
            status_.link_ok = false;
            addEvent("error", "No reply from the drive");
        }
        if (command_ok) {
            status_.enabled = enable && command_status == 0;
            status_.target_speed = speed;
            status_.applied_speed = applied;
            if (command_status != 0 && command_status != last_command_status_) {
                addEvent("warn", "The drive refused the command (status " +
                                     std::to_string(command_status) + ")");
            }
            last_command_status_ = command_status;
        }
        if (current_ok) {
            status_.current_valid = current_valid;
            status_.milliamps = milliamps;
            status_.millivolts = millivolts;
        }
    }
}
