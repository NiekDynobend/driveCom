#ifndef DRIVE_H
#define DRIVE_H

#include <cstdint>
#include <string>

// What the daemon knows about the drive at one moment.
struct DriveStatus {
    bool link_ok = false;        // false when the drive does not answer
    bool enabled = false;        // the drive confirmed it is enabled
    bool latched = true;         // enable requests are ignored until a setpoint with enable=false arrives
    int target_speed = 0;        // what the daemon asks the drive for, -100..100 (duty cycle mode)
    bool current_mode = false;   // wanted mode: the drive holds a current instead of a duty cycle
    int target_current_ma = 0;   // what the daemon asks for in current mode, signed mA
    int applied_speed = 0;       // what the drive reports as applied
    bool current_valid = false;  // false when the current sensor failed
    int milliamps = 0;
    int millivolts = 0;
    bool encoder_valid = false;  // false when the drive has no working encoder (or the firmware has no encoder support)
    int32_t encoder_counts = 0;  // position, 4 counts per encoder pulse, counted since the STM32 started
    int encoder_cps = 0;         // speed in counts per second, measured by the STM32 over 10 ms
    int64_t time_ms = 0;         // when this status was measured, ms since the daemon started
    bool profile_running = false;       // a timed profile is playing; the daemon sets the speed
    int profile_id = 0;                 // id of the profile that is running or ran last (0 = none yet)
    int64_t profile_elapsed_ms = 0;     // time since that profile started (stops counting when it ends)
    int64_t profile_length_ms = 0;      // its total length
};

// One drive behind the daemon. Implemented by SerialDrive (the STM32) and
// SimDrive (a fake motor for developing the UI without hardware).
// All calls come from one thread (the DriveController worker).
class IDrive {
public:
    virtual ~IDrive() = default;

    virtual bool open(std::string& error) = 0;
    virtual void close() = 0;

    // Returns false when the link failed (no reply). status is the drive's
    // answer: 0 means OK, anything else means the drive refused the command.
    virtual bool setDrive(bool enable, int speed, int& applied, uint8_t& status) = 0;

    // Current control: the drive holds `milliamps` (signed, the sign is the direction) with its own
    // loop. `resistance_mohm` is the winding resistance of the motor, which only sets how fast the
    // loop reacts. `applied` is the duty cycle (percent) the loop uses at that moment. Returns false
    // when the link failed; status is 0 when the drive accepted it. A drive that has no current
    // control refuses (status 1).
    virtual bool setDriveCurrent(bool enable, int milliamps, int resistance_mohm, int& applied, uint8_t& status)
    {
        (void)enable;
        (void)milliamps;
        (void)resistance_mohm;
        applied = 0;
        status = 1;
        return true;
    }

    // Returns false when the link failed. valid is false when the sensor failed.
    virtual bool readCurrent(int& milliamps, int& millivolts, bool& valid) = 0;

    // Encoder of this drive's motor. Returns false when the link failed (no
    // reply). valid is false when the drive reports no working encoder.
    // counts: position since the drive started, 4 per encoder pulse.
    // counts_per_second: speed, signed.
    virtual bool readEncoder(int32_t& counts, int& counts_per_second, bool& valid) = 0;

    virtual const char* kind() const = 0;   // "serial" or "sim"
};

#endif
