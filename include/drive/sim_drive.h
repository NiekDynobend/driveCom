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
    bool setDriveCurrent(bool enable, int milliamps, int resistance_mohm, int& applied, uint8_t& status) override;
    bool readCurrent(int& milliamps, int& millivolts, bool& valid) override;
    bool readEncoder(int32_t& counts, int& counts_per_second, bool& valid) override;
    const char* kind() const override { return "sim"; }

    // Encoder speed at 100 %: roughly the JGA25-371 (126 rpm, about 1630 counts per output turn).
    static constexpr double kCountsPerSecondPerPercent = 34.0;

private:
    void advance();

    bool opened_ = false;
    bool enabled_ = false;
    bool current_mode_ = false;      // the simulated drive holds a current (a simple integrating loop)
    int current_target_ma_ = 0;
    double duty_ = 0.0;              // percent, magnitude, of that loop
    int target_ = 0;
    double speed_ = 0.0;
    double position_ = 0.0;   // encoder counts
    std::chrono::steady_clock::time_point last_;
    std::minstd_rand random_{12345};
};

#endif
