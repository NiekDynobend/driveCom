#ifndef TCP_SERVER_H
#define TCP_SERVER_H

#include "drive/drive_controller.h"
#include "net/socket_compat.h"

#include <atomic>
#include <string>
#include <thread>

// Accepts one UI client at a time and speaks the protocol in
// docs/network_protocol.md. A second client gets an error and is dropped.
class TcpServer {
public:
    TcpServer(DriveController& controller, int port, int statusHz = 20);
    ~TcpServer();
    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    bool start(std::string& error);   // port 0 picks a free port
    void stop();
    int port() const { return port_; }

private:
    void acceptLoop();
    void runSession(socket_t client, const std::string& peer);

    DriveController& controller_;
    int port_;
    const int status_hz_;
    socket_t listen_ = kInvalidSocket;
    std::atomic<bool> running_{false};
    std::atomic<bool> busy_{false};
    std::thread accept_thread_;
    std::thread session_thread_;
};

#endif
