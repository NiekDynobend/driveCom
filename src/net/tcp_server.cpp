#include "net/tcp_server.h"
#include "net/json_lite.h"
#include "serial/protocol.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

constexpr int kProtocolVersion = 1;
constexpr std::size_t kMaxLine = 4096;

using Clock = std::chrono::steady_clock;

bool sendLine(socket_t s, const json::Writer& message)
{
    return sendAll(s, message.str() + "\n");
}

json::Writer errorMessage(const std::string& text)
{
    json::Writer message;
    message.add("type", "error").add("text", text);
    return message;
}

// State of one client connection.
struct Session {
    bool hello = false;
    bool have_seq = false;
    uint32_t last_seq = 0;
};

}  // namespace

TcpServer::TcpServer(DriveController& controller, int port, int statusHz)
    : controller_(controller), port_(port), status_hz_(statusHz < 1 ? 1 : statusHz)
{
}

TcpServer::~TcpServer()
{
    stop();
}

bool TcpServer::start(std::string& error)
{
    if (running_) {
        return true;
    }
    if (!netInit()) {
        error = "Could not start the network layer";
        return false;
    }
    listen_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_ == kInvalidSocket) {
        error = "Could not create a socket";
        return false;
    }
    const int yes = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(static_cast<unsigned short>(port_));
    if (::bind(listen_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        ::listen(listen_, 4) != 0) {
        error = "Could not listen on port " + std::to_string(port_) +
                " (is another program using it?)";
        closeSocket(listen_);
        listen_ = kInvalidSocket;
        return false;
    }
    socklen_t length = sizeof(address);
    if (::getsockname(listen_, reinterpret_cast<sockaddr*>(&address), &length) == 0) {
        port_ = ntohs(address.sin_port);
    }

    running_ = true;
    accept_thread_ = std::thread(&TcpServer::acceptLoop, this);
    return true;
}

void TcpServer::stop()
{
    if (!running_.exchange(false)) {
        return;
    }
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }
    if (session_thread_.joinable()) {
        session_thread_.join();
    }
    if (listen_ != kInvalidSocket) {
        closeSocket(listen_);
        listen_ = kInvalidSocket;
    }
}

void TcpServer::acceptLoop()
{
    while (running_) {
        const int ready = waitReadable(listen_, 100);
        if (ready <= 0) {
            continue;
        }
        sockaddr_in from{};
        socklen_t length = sizeof(from);
        const socket_t client = ::accept(listen_, reinterpret_cast<sockaddr*>(&from), &length);
        if (client == kInvalidSocket) {
            continue;
        }
        char text[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &from.sin_addr, text, sizeof(text));
        const std::string peer = text;

        if (busy_.exchange(true)) {
            sendLine(client, errorMessage("Another client is already connected"));
            closeSocket(client);
            std::cerr << "Rejected a second client from " << peer << ".\n";
            continue;
        }
        if (session_thread_.joinable()) {
            session_thread_.join();   // the previous session has finished
        }
        const int one = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
        setSendTimeout(client, 1000);
        session_thread_ = std::thread(&TcpServer::runSession, this, client, peer);
    }
}

void TcpServer::runSession(socket_t client, const std::string& peer)
{
    std::cerr << "Client connected from " << peer << ".\n";
    Session session;
    std::string buffer;
    uint64_t event_cursor = controller_.latestEventId();
    const auto status_period = std::chrono::milliseconds(1000 / status_hz_);
    auto next_status = Clock::now();
    bool open = true;

    auto handleLine = [&](const std::string& line) -> bool {
        json::Object message;
        std::string problem;
        if (!json::parseObject(line, message, problem)) {
            sendLine(client, errorMessage("Bad message: " + problem));
            return false;
        }
        std::string type;
        if (!json::getString(message, "type", type)) {
            sendLine(client, errorMessage("Message without a type"));
            return false;
        }

        if (type == "estop") {
            controller_.emergencyStop();
            return true;
        }
        if (type == "hello") {
            double version = 0;
            json::getNumber(message, "version", version);
            if (static_cast<int>(version) != kProtocolVersion) {
                sendLine(client, errorMessage("Unsupported protocol version, this daemon speaks " +
                                              std::to_string(kProtocolVersion)));
                return false;
            }
            session.hello = true;
            json::Writer ack;
            ack.add("type", "hello_ack")
                .add("version", kProtocolVersion)
                .add("drive", controller_.driveKind())
                .add("watchdog_ms", static_cast<long long>(controller_.watchdog().count()))
                .add("status_hz", status_hz_);
            next_status = Clock::now();
            return sendLine(client, ack);
        }
        if (!session.hello) {
            return true;   // ignored until the handshake
        }
        if (type == "ping") {
            double t = 0;
            json::getNumber(message, "t", t);
            json::Writer pong;
            pong.add("type", "pong").add("t", static_cast<long long>(t));
            return sendLine(client, pong);
        }
        if (type == "profile_start") {
            double id = 0;
            std::string text;
            std::string error;
            Profile profile;
            bool ok = json::getNumber(message, "id", id) && id >= 1 && id <= 2147483647.0 &&
                      json::getString(message, "segments", text);
            if (!ok) {
                error = "profile_start needs id and segments";
            } else {
                ok = Profile::parse(text, profile, error) && controller_.startProfile(static_cast<int>(id), profile, error);
            }
            json::Writer ack;
            ack.add("type", "profile_ack").add("id", static_cast<long long>(id)).add("ok", ok).add("reason", ok ? "" : error);
            return sendLine(client, ack);
        }
        if (type == "profile_abort") {
            controller_.abortProfile();
            return true;
        }
        if (type == "setpoint") {
            double seq = 0;
            double speed = 0;
            double current = 0;
            double resistance = 0;
            bool enable = false;
            std::string mode = "duty";
            json::getString(message, "mode", mode);          // optional, default duty
            const bool current_mode = mode == "current";
            const bool valid = json::getNumber(message, "seq", seq) && json::getBool(message, "enable", enable) &&
                               seq >= 0 && seq <= 4294967295.0 && (current_mode || mode == "duty") &&
                               (current_mode ? json::getNumber(message, "current", current)
                                             : json::getNumber(message, "speed", speed));
            if (!valid) {
                json::Writer event;
                event.add("type", "event").add("level", "warn").add("text", "Invalid setpoint ignored");
                return sendLine(client, event);
            }
            json::getNumber(message, "res_mohm", resistance);   // optional, 0 = the drive's default
            if (speed < -100 || speed > 100) {
                json::Writer event;
                event.add("type", "event").add("level", "warn").add("text", "Setpoint speed out of range, ignored");
                return sendLine(client, event);
            }
            if (current < -CURRENT_SETPOINT_MAX_MA || current > CURRENT_SETPOINT_MAX_MA) {
                json::Writer event;
                event.add("type", "event").add("level", "warn").add("text", "Setpoint current out of range, ignored");
                return sendLine(client, event);
            }
            if (resistance < 0 || resistance > 655350) {
                json::Writer event;
                event.add("type", "event").add("level", "warn").add("text", "Motor resistance out of range, ignored");
                return sendLine(client, event);
            }
            const uint32_t number = static_cast<uint32_t>(seq);
            if (session.have_seq && static_cast<int32_t>(number - session.last_seq) <= 0) {
                return true;   // old or repeated setpoint
            }
            session.have_seq = true;
            session.last_seq = number;
            if (current_mode) {
                controller_.setCurrentSetpoint(enable, static_cast<int>(std::lround(current)),
                                               static_cast<int>(std::lround(resistance)));
            } else {
                controller_.setSetpoint(enable, static_cast<int>(speed));
            }
            return true;
        }
        json::Writer event;
        event.add("type", "event").add("level", "warn").add("text", "Unknown message type: " + type);
        return sendLine(client, event);
    };

    while (open && running_) {
        const auto now = Clock::now();
        int wait_ms = 50;
        if (session.hello) {
            const auto until = std::chrono::duration_cast<std::chrono::milliseconds>(next_status - now).count();
            wait_ms = until < 0 ? 0 : static_cast<int>(until > 50 ? 50 : until);
        }
        const int ready = waitReadable(client, wait_ms);
        if (ready < 0) {
            break;
        }
        if (ready > 0) {
            char chunk[1024];
            const int n = static_cast<int>(::recv(client, chunk, sizeof(chunk), 0));
            if (n <= 0) {
                break;   // closed or failed
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
            std::size_t newline;
            while (open && (newline = buffer.find('\n')) != std::string::npos) {
                std::string line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (line.empty()) {
                    continue;
                }
                if (line.size() > kMaxLine) {
                    sendLine(client, errorMessage("Line too long"));
                    open = false;
                } else if (!handleLine(line)) {
                    open = false;
                }
            }
            if (open && buffer.size() > kMaxLine) {
                sendLine(client, errorMessage("Line too long"));
                open = false;
            }
        }
        if (open && session.hello && Clock::now() >= next_status) {
            next_status += status_period;
            if (next_status < Clock::now()) {
                next_status = Clock::now() + status_period;
            }
            for (const auto& event : controller_.eventsSince(event_cursor)) {
                json::Writer message;
                message.add("type", "event").add("level", event.level).add("text", event.text);
                if (!sendLine(client, message)) {
                    open = false;
                }
            }
            const DriveStatus status = controller_.status();
            json::Writer message;
            message.add("type", "status")
                .add("link", status.link_ok)
                .add("enabled", status.enabled)
                .add("latched", status.latched)
                .add("target", status.target_speed)
                .add("mode", status.current_mode ? "current" : "duty")
                .add("target_current", status.target_current_ma)
                .add("speed", status.applied_speed)
                .add("current_valid", status.current_valid)
                .add("current_ma", status.milliamps)
                .add("voltage_mv", status.millivolts)
                .add("encoder_valid", status.encoder_valid)
                .add("encoder_counts", static_cast<long long>(status.encoder_counts))
                .add("encoder_cps", status.encoder_cps)
                .add("t_ms", static_cast<long long>(status.time_ms))
                .add("profile", status.profile_running)
                .add("profile_id", status.profile_id)
                .add("profile_t_ms", static_cast<long long>(status.profile_elapsed_ms))
                .add("profile_len_ms", static_cast<long long>(status.profile_length_ms))
                .add("seq", static_cast<long long>(session.last_seq));
            if (open && !sendLine(client, message)) {
                open = false;
            }
        }
    }

    controller_.clientGone();
    closeSocket(client);
    std::cerr << "Client " << peer << " disconnected.\n";
    busy_ = false;
}
