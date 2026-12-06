#include "drive/serial_drive.h"
#include "serial/protocol.h"

SerialDrive::SerialDrive(std::string port) : port_(std::move(port)) {}

bool SerialDrive::open(std::string& error)
{
    if (!link_.connect(port_)) {
        error = "Could not open serial port " + port_;
        return false;
    }
    return true;
}

void SerialDrive::close()
{
    link_.disconnect();
}

bool SerialDrive::setDrive(bool enable, int speed, int& applied, uint8_t& status)
{
    return link_.setDrive(enable ? CW_ENABLE : CW_DISABLE, speed, status, applied);
}

bool SerialDrive::setDriveCurrent(bool enable, int milliamps, int resistance_mohm, int& applied, uint8_t& status)
{
    if (!enable) {
        return link_.setDrive(CW_DISABLE, 0, status, applied);   // a disable stops the loop in the drive
    }
    return link_.setDriveCurrent(milliamps, resistance_mohm, status, applied);
}

bool SerialDrive::readCurrent(int& milliamps, int& millivolts, bool& valid)
{
    uint8_t status = 0;
    if (!link_.requestCurrent(status, milliamps, millivolts)) {
        return false;
    }
    valid = status == CURRENT_STATUS_OK;
    return true;
}

bool SerialDrive::readEncoder(int32_t& counts, int& counts_per_second, bool& valid)
{
    uint8_t status = 0;
    if (!link_.requestEncoder(kEncoderIndex, status, counts, counts_per_second)) {
        return false;
    }
    valid = status == ENCODER_STATUS_OK;
    return true;
}
