#ifndef SERIAL_PORT_H
#define SERIAL_PORT_H

#include <cstdint>
#include <string>
#include <windows.h>

class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort();
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    bool connect(const std::string& port);
    bool disconnect();
    bool write(const uint8_t* data, DWORD size);
    bool read(uint8_t& byte, bool& received);

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

#endif
