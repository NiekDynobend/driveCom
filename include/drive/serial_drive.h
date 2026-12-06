#ifndef SERIAL_DRIVE_H
#define SERIAL_DRIVE_H

#include "drive/drive.h"
#include "serial/frame_link.h"

// The real drive: the STM32 behind a serial port.
class SerialDrive : public IDrive {
public:
    explicit SerialDrive(std::string port);

    bool open(std::string& error) override;
    void close() override;
    bool setDrive(bool enable, int speed, int& applied, uint8_t& status) override;
    bool setDriveCurrent(bool enable, int milliamps, int resistance_mohm, int& applied, uint8_t& status) override;
    bool readCurrent(int& milliamps, int& millivolts, bool& valid) override;
    bool readEncoder(int32_t& counts, int& counts_per_second, bool& valid) override;
    const char* kind() const override { return "serial"; }

private:
    static constexpr uint8_t kEncoderIndex = 0;   // one motor for now: encoder 1 on the STM32

    std::string port_;
    FrameLink link_;
};

#endif
