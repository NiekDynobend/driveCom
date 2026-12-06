#ifndef SIM_DRIVE_H
#define SIM_DRIVE_H

#include "drive/drive.h"

#include <chrono>
#include <random>

// A fake motor: the speed follows the target with a delay, the current grows
// with the speed and carries some noise. Lets the UI be built without hardware.
class SimDrive : public IDrive {
public:
    bool open(std::string& error) override;
    void close() override;
    bool setDrive(bool enable, int speed, int& applied, uint8_t& status) override;
    bool readCurrent(int& milliamps, int& millivolts, bool& valid) override;
    const char* kind() const override { return "sim"; }

private:
    void advance();

    bool opened_ = false;
    bool enabled_ = false;
    int target_ = 0;
    double speed_ = 0.0;
    std::chrono::steady_clock::time_point last_;
    std::minstd_rand random_{12345};
};

#endif
