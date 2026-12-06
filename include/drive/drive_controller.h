#ifndef DRIVE_CONTROLLER_H
#define DRIVE_CONTROLLER_H

#include "drive/drive.h"
#include "drive/profile.h"
#include "thread/thread_timer.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Owns the drive. A ThreadTimer (thread/thread_timer.h) calls tick() every
// `period`; each tick resends the wanted state to the drive, reads the
// current and the encoder, and applies the safety rules:
//  - no setpoint for `watchdog` while enabled: disable and latch
//  - emergency stop and client disconnect: disable and latch
//  - while latched, enable requests are ignored until a setpoint with
//    enable=false arrives (the client must re-arm explicitly)
// Only the timer thread talks to the drive. Everything else is thread-safe.
class DriveController {
public:
    struct Event {
        uint64_t id;
        std::string level;   // "info", "warn" or "error"
        std::string text;
    };

    DriveController(std::unique_ptr<IDrive> drive,
                    std::chrono::milliseconds watchdog,
                    std::chrono::milliseconds period = std::chrono::milliseconds(50));
    ~DriveController();
    DriveController(const DriveController&) = delete;
    DriveController& operator=(const DriveController&) = delete;

    bool start(std::string& error);
    void stop();   // disables the drive, stops the thread, closes the drive

    // Wanted drive state from the client. Returns false when an enable request
    // was ignored because the controller is latched.
    bool setSetpoint(bool enable, int speed);

    // The same for current control: the drive holds `milliamps` (signed, max 2500) itself.
    // resistance_mohm is the winding resistance of the motor (0 = default). Profiles need the
    // duty cycle mode; while one plays, the mode and values of setpoints are ignored.
    bool setCurrentSetpoint(bool enable, int milliamps, int resistance_mohm);
    void emergencyStop();
    void clientGone();

    // Play a profile: the controller sets the speed itself while it runs and ignores the
    // speed of the setpoints. The drive must be enabled and the link up. It ends by itself
    // (speed 0, drive stays enabled), or at once on abortProfile(), emergency stop,
    // watchdog, client disconnect, enable=false or link loss. Returns false with `error` set
    // when it cannot start.
    bool startProfile(int id, const Profile& profile, std::string& error);
    void abortProfile();

    DriveStatus status() const;
    const char* driveKind() const { return drive_->kind(); }
    std::chrono::milliseconds watchdog() const { return watchdog_; }

    // Events with an id above `cursor`; cursor moves to the newest id.
    std::vector<Event> eventsSince(uint64_t& cursor) const;
    uint64_t latestEventId() const;

private:
    void tick();   // one cycle, called by timer_
    bool applySetpoint(bool enable, bool current_mode, int speed, int milliamps, int resistance_mohm);
    void addEvent(const std::string& level, const std::string& text);  // mutex_ must be held
    void disableAndLatch(const std::string& level, const std::string& text);  // mutex_ must be held
    void endProfile(const std::string& how);   // mutex_ must be held; no-op when none is running

    std::unique_ptr<IDrive> drive_;
    const std::chrono::milliseconds watchdog_;
    const std::chrono::milliseconds period_;

    mutable std::mutex mutex_;
    std::atomic<bool> running_{false};

    bool target_enable_ = false;
    int target_speed_ = 0;
    bool target_current_mode_ = false;
    int target_current_ma_ = 0;
    int motor_resistance_mohm_ = 10000;
    bool latched_ = true;
    bool ignored_reported_ = false;
    std::chrono::steady_clock::time_point last_setpoint_;
    const std::chrono::steady_clock::time_point created_ = std::chrono::steady_clock::now();

    Profile profile_;
    bool profile_active_ = false;
    int profile_id_ = 0;
    std::chrono::steady_clock::time_point profile_start_;
    int64_t profile_start_ms_ = 0;    // on the daemon clock, as time_ms
    int64_t profile_length_ms_ = 0;

    DriveStatus status_;
    int failures_ = 0;
    uint8_t last_command_status_ = 0;
    // Firmware without encoder support never answers an encoder request. After
    // a few misses while the rest of the link works, stop asking until the
    // link comes back, so the cycle is not slowed down by timeouts.
    bool encoder_supported_ = true;
    int encoder_misses_ = 0;
    std::vector<Event> events_;
    uint64_t next_event_id_ = 1;

    ThreadTimer timer_;   // last member: it is stopped first when the object goes away
};

#endif
