#ifdef _WIN32

#include "serial/serial_port.h"

#include <windows.h>

#include <iostream>

SerialPort::~SerialPort()
{
    disconnect();
}

bool SerialPort::connect(const std::string& port)
{
    if (!disconnect()) {
        return false;
    }
    const std::string device = R"(\\.\)" + port;
    handle_ = CreateFileA(device.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                          nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        std::cerr << "Could not open " << port << " (Windows error "
                  << GetLastError() << ").\n";
        return false;
    }

    DCB settings{};
    settings.DCBlength = sizeof(settings);
    if (!GetCommState(handle_, &settings)) {
        std::cerr << "Could not read settings for " << port << " (Windows error "
                  << GetLastError() << ").\n";
        disconnect();
        return false;
    }
    settings.BaudRate = CBR_115200;
    settings.ByteSize = 8;
    settings.Parity = NOPARITY;
    settings.StopBits = ONESTOPBIT;
    settings.fBinary = TRUE;
    settings.fParity = FALSE;
    settings.fOutxCtsFlow = FALSE;
    settings.fOutxDsrFlow = FALSE;
    settings.fDsrSensitivity = FALSE;
    settings.fOutX = FALSE;
    settings.fInX = FALSE;
    settings.fErrorChar = FALSE;
    settings.fNull = FALSE;
    settings.fAbortOnError = FALSE;
    settings.fDtrControl = DTR_CONTROL_ENABLE;
    settings.fRtsControl = RTS_CONTROL_ENABLE;

    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD; // Return immediately with buffered bytes.
    timeouts.WriteTotalTimeoutConstant = 250;
    if (!SetCommState(handle_, &settings) ||
        !SetCommTimeouts(handle_, &timeouts) ||
        !PurgeComm(handle_, PURGE_RXCLEAR)) {
        std::cerr << "Could not configure " << port << " (Windows error "
                  << GetLastError() << ").\n";
        disconnect();
        return false;
    }
    return true;
}

bool SerialPort::disconnect()
{
    if (handle_ == INVALID_HANDLE_VALUE) {
        return true;
    }
    if (!CloseHandle(handle_)) {
        return false;
    }
    handle_ = INVALID_HANDLE_VALUE;
    return true;
}

bool SerialPort::write(const uint8_t* data, std::size_t size)
{
    DWORD written = 0;
    return handle_ != INVALID_HANDLE_VALUE &&
           WriteFile(handle_, data, static_cast<DWORD>(size), &written, nullptr) &&
           written == size;
}

bool SerialPort::read(uint8_t& byte, bool& received)
{
    DWORD count = 0;
    const bool ok = handle_ != INVALID_HANDLE_VALUE &&
                    ReadFile(handle_, &byte, 1, &count, nullptr);
    received = ok && count == 1;
    return ok;
}

#endif  // _WIN32
