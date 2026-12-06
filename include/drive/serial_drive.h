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
    bool readCurrent(int& milliamps, int& millivolts, bool& valid) override;
    const char* kind() const override { return "serial"; }

private:
    std::string port_;
    FrameLink link_;
};

#endif
