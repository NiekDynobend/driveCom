#ifndef DRIVE_H
#define DRIVE_H

#include <cstdint>
#include <string>

// What the daemon knows about the drive at one moment.
struct DriveStatus {
    bool link_ok = false;        // false when the drive does not answer
    bool enabled = false;        // the drive confirmed it is enabled
    bool latched = true;         // enable requests are ignored until a setpoint with enable=false arrives
    int target_speed = 0;        // what the daemon asks the drive for, -100..100
    int applied_speed = 0;       // what the drive reports as applied
    bool current_valid = false;  // false when the current sensor failed
    int milliamps = 0;
    int millivolts = 0;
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

    // Returns false when the link failed. valid is false when the sensor failed.
    virtual bool readCurrent(int& milliamps, int& millivolts, bool& valid) = 0;

    virtual const char* kind() const = 0;   // "serial" or "sim"
};

#endif
