#ifndef _WIN32

#include "serial/serial_port.h"

#include <cerrno>
#include <cstring>
#include <iostream>

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

SerialPort::~SerialPort()
{
    disconnect();
}

bool SerialPort::connect(const std::string& port)
{
    if (!disconnect()) {
        return false;
    }
    // Pass a device path such as /dev/ttyUSB0 or /dev/serial0.
    fd_ = ::open(port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd_ < 0) {
        std::cerr << "Could not open " << port << " (" << std::strerror(errno) << ").\n";
        return false;
    }

    termios settings{};
    if (tcgetattr(fd_, &settings) != 0) {
        std::cerr << "Could not read settings for " << port << " (" << std::strerror(errno) << ").\n";
        disconnect();
        return false;
    }
    cfmakeraw(&settings);
    cfsetispeed(&settings, B115200);
    cfsetospeed(&settings, B115200);
    settings.c_cflag &= ~(PARENB | CSTOPB | CSIZE | CRTSCTS);
    settings.c_cflag |= CS8 | CLOCAL | CREAD;
    settings.c_cc[VMIN] = 0;   // read() returns at once with whatever is buffered
    settings.c_cc[VTIME] = 0;
    if (tcsetattr(fd_, TCSANOW, &settings) != 0) {
        std::cerr << "Could not configure " << port << " (" << std::strerror(errno) << ").\n";
        disconnect();
        return false;
    }
    tcflush(fd_, TCIFLUSH);
    return true;
}

bool SerialPort::disconnect()
{
    if (fd_ < 0) {
        return true;
    }
    const int result = ::close(fd_);
    fd_ = -1;
    return result == 0;
}

bool SerialPort::write(const uint8_t* data, std::size_t size)
{
    if (fd_ < 0) {
        return false;
    }
    std::size_t done = 0;
    while (done < size) {
        const ssize_t n = ::write(fd_, data + done, size - done);
        if (n > 0) {
            done += static_cast<std::size_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            pollfd waiting{fd_, POLLOUT, 0};
            if (poll(&waiting, 1, 250) <= 0) {
                return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

bool SerialPort::read(uint8_t& byte, bool& received)
{
    received = false;
    if (fd_ < 0) {
        return false;
    }
    const ssize_t n = ::read(fd_, &byte, 1);
    if (n == 1) {
        received = true;
        return true;
    }
    return n == 0 || errno == EAGAIN || errno == EINTR;
}

#endif  // !_WIN32
