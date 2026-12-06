#ifndef SOCKET_COMPAT_H
#define SOCKET_COMPAT_H

// Thin layer over Winsock and POSIX sockets, so the server code is the same
// on the laptop (Windows) and on the Raspberry Pi (Linux).

#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
inline const socket_t kInvalidSocket = INVALID_SOCKET;
inline int closeSocket(socket_t s) { return ::closesocket(s); }
inline bool netInit()
{
    static const bool ok = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}
inline void setSendTimeout(socket_t s, int milliseconds)
{
    const DWORD value = static_cast<DWORD>(milliseconds);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&value), sizeof(value));
}
inline int lastSocketError() { return WSAGetLastError(); }
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using socket_t = int;
inline const socket_t kInvalidSocket = -1;
inline int closeSocket(socket_t s) { return ::close(s); }
inline bool netInit() { return true; }
inline void setSendTimeout(socket_t s, int milliseconds)
{
    timeval value{};
    value.tv_sec = milliseconds / 1000;
    value.tv_usec = (milliseconds % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &value, sizeof(value));
}
inline int lastSocketError() { return errno; }
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

// Sends all of `data`. Returns false if the connection failed or timed out.
inline bool sendAll(socket_t s, const std::string& data)
{
    std::size_t done = 0;
    while (done < data.size()) {
        const int n = static_cast<int>(
            ::send(s, data.data() + done, static_cast<int>(data.size() - done), MSG_NOSIGNAL));
        if (n <= 0) {
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    return true;
}

// Waits until the socket can be read. Returns >0 readable, 0 timeout, <0 error.
inline int waitReadable(socket_t s, int timeoutMilliseconds)
{
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(s, &readSet);
    timeval timeout{};
    timeout.tv_sec = timeoutMilliseconds / 1000;
    timeout.tv_usec = (timeoutMilliseconds % 1000) * 1000;
    return ::select(static_cast<int>(s) + 1, &readSet, nullptr, nullptr, &timeout);
}

#endif
