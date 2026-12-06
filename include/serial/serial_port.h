#ifndef SERIAL_PORT_H
#define SERIAL_PORT_H

#include <cstddef>
#include <cstdint>
#include <string>

// Serial port at 115200 8N1. serial_port.cpp is the Windows version and
// serial_port_posix.cpp is the Linux version (for the Raspberry Pi).
// Each file compiles to nothing on the other platform.
class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort();
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    bool connect(const std::string& port);
    bool disconnect();
    bool write(const uint8_t* data, std::size_t size);
    bool read(uint8_t& byte, bool& received);

private:
#ifdef _WIN32
    void* handle_ = reinterpret_cast<void*>(static_cast<std::intptr_t>(-1));  // INVALID_HANDLE_VALUE
#else
    int fd_ = -1;
#endif
};

#endif
