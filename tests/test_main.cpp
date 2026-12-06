// Small self-checking test program, no framework needed.
// Run: drivecom_tests   (exit code 0 means everything passed)

#include "drive/drive_controller.h"
#include "drive/sim_drive.h"
#include "net/json_lite.h"
#include "net/tcp_server.h"

#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

using namespace std::chrono_literals;

static int g_failed = 0;
static int g_checks = 0;

#define CHECK(condition)                                                         \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(condition)) {                                                      \
            ++g_failed;                                                          \
            std::cerr << "FAILED " << __FILE__ << ":" << __LINE__ << "  " << #condition << "\n"; \
        }                                                                        \
    } while (0)

template <typename Predicate>
static bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return predicate();
}

// ------------------------------------------------------------------ json

static void testJson()
{
    json::Object o;
    std::string error;
    CHECK(json::parseObject(R"({"type":"setpoint","seq":12,"enable":true,"speed":-40.5})", o, error));
    std::string type;
    double number = 0;
    bool flag = false;
    CHECK(json::getString(o, "type", type) && type == "setpoint");
    CHECK(json::getNumber(o, "seq", number) && number == 12);
    CHECK(json::getBool(o, "enable", flag) && flag);
    CHECK(json::getNumber(o, "speed", number) && number == -40.5);
    CHECK(!json::getBool(o, "seq", flag));        // wrong type
    CHECK(!json::getString(o, "missing", type));  // missing key

    CHECK(json::parseObject(R"(  { "a" : "x\"y\\z\nqé" , "b":null }  )", o, error));
    CHECK(json::getString(o, "a", type) && type == "x\"y\\z\nq\xC3\xA9");

    CHECK(json::parseObject("{}", o, error) && o.empty());
    CHECK(!json::parseObject("", o, error));
    CHECK(!json::parseObject("[]", o, error));
    CHECK(!json::parseObject(R"({"a":1)", o, error));
    CHECK(!json::parseObject(R"({"a":1} x)", o, error));
    CHECK(!json::parseObject(R"({"a":{"b":1}})", o, error));
    CHECK(!json::parseObject(R"({"a":[1]})", o, error));
    CHECK(!json::parseObject(R"({"a":"unterminated})", o, error));
    CHECK(!json::parseObject(R"({"a":1.2.3})", o, error));

    json::Writer w;
    w.add("type", "status").add("n", 5).add("big", 123456789012LL).add("ok", true).add("text", "a\"b");
    CHECK(w.str() == R"({"type":"status","n":5,"big":123456789012,"ok":true,"text":"a\"b"})");
    CHECK(json::parseObject(w.str(), o, error));  // what we write, we can read
}

// ------------------------------------------------------------ controller

static bool hasEvent(DriveController& c, const std::string& part)
{
    uint64_t cursor = 0;
    for (const auto& e : c.eventsSince(cursor)) {
        if (e.text.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// Sends the setpoint every 30 ms, like the UI does, until the predicate holds.
template <typename Predicate>
static bool holdUntil(DriveController& c, int speed, Predicate predicate, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        c.setSetpoint(true, speed);
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(30ms);
    }
    return predicate();
}

static void testController()
{
    DriveController c(std::make_unique<SimDrive>(), 200ms, 20ms);
    std::string error;
    CHECK(c.start(error));
    CHECK(waitUntil([&] { return c.status().link_ok; }, 1000ms));
    CHECK(c.status().latched);                      // starts latched
    CHECK(!c.setSetpoint(true, 50));                // ignored while latched
    CHECK(c.status().enabled == false);
    CHECK(hasEvent(c, "Enable ignored"));

    CHECK(c.setSetpoint(false, 0));                 // re-arm
    CHECK(!c.status().latched);
    CHECK(c.setSetpoint(true, 50));
    CHECK(holdUntil(c, 50, [&] { return c.status().enabled && c.status().target_speed == 50; }, 1000ms));
    CHECK(holdUntil(c, 50, [&] { return c.status().current_valid && c.status().milliamps > 250; }, 2000ms));

    // keep it alive for longer than the watchdog time
    for (int i = 0; i < 15; ++i) {
        c.setSetpoint(true, 50);
        std::this_thread::sleep_for(30ms);
    }
    CHECK(c.status().enabled);

    // stop sending: the watchdog must disable and latch
    CHECK(waitUntil([&] { return !c.status().enabled && c.status().latched; }, 1500ms));
    CHECK(hasEvent(c, "Watchdog"));
    CHECK(!c.setSetpoint(true, 50));                // latched until re-armed
    CHECK(c.setSetpoint(false, 0));
    CHECK(c.setSetpoint(true, -30));
    CHECK(holdUntil(c, -30, [&] { return c.status().enabled && c.status().target_speed == -30; }, 1000ms));
    CHECK(holdUntil(c, -30, [&] { return c.status().milliamps < -150; }, 2000ms));   // reverse gives negative current

    c.emergencyStop();
    CHECK(waitUntil([&] { return !c.status().enabled && c.status().latched; }, 1000ms));
    CHECK(c.setSetpoint(false, 0));
    CHECK(c.setSetpoint(true, 20));
    CHECK(holdUntil(c, 20, [&] { return c.status().enabled; }, 1000ms));
    c.clientGone();
    CHECK(waitUntil([&] { return !c.status().enabled && c.status().latched; }, 1000ms));

    CHECK(c.setSetpoint(false, 0));
    CHECK(c.setSetpoint(true, 500));                // clamped to 100
    CHECK(holdUntil(c, 500, [&] { return c.status().target_speed == 100; }, 1000ms));
    c.stop();
}

// ------------------------------------------------------------------- tcp

class TestClient {
public:
    ~TestClient() { close(); }

    bool connectTo(int port)
    {
        netInit();
        socket_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<unsigned short>(port));
        inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        if (::connect(socket_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
            closeSocket(socket_);
            socket_ = kInvalidSocket;
            return false;
        }
        return true;
    }

    void close()
    {
        if (socket_ != kInvalidSocket) {
            closeSocket(socket_);
            socket_ = kInvalidSocket;
        }
    }

    bool send(const std::string& line) { return sendAll(socket_, line + "\n"); }

    // Next message within the timeout. Returns false on timeout or when the server closed.
    bool next(json::Object& out, std::chrono::milliseconds timeout, bool* closed = nullptr)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            const auto newline = buffer_.find('\n');
            if (newline != std::string::npos) {
                const std::string line = buffer_.substr(0, newline);
                buffer_.erase(0, newline + 1);
                std::string error;
                return json::parseObject(line, out, error);
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0) {
                return false;
            }
            if (waitReadable(socket_, static_cast<int>(left)) > 0) {
                char chunk[1024];
                const int n = static_cast<int>(::recv(socket_, chunk, sizeof(chunk), 0));
                if (n <= 0) {
                    if (closed) {
                        *closed = true;
                    }
                    return false;
                }
                buffer_.append(chunk, static_cast<std::size_t>(n));
            }
        }
    }

    // Reads messages until `accept` returns true for one of them.
    bool waitFor(const std::function<bool(const json::Object&)>& accept, std::chrono::milliseconds timeout)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            json::Object message;
            if (next(message, 50ms) && accept(message)) {
                return true;
            }
        }
        return false;
    }

private:
    socket_t socket_ = kInvalidSocket;
    std::string buffer_;
};

static std::string typeOf(const json::Object& m)
{
    std::string type;
    json::getString(m, "type", type);
    return type;
}

static bool boolOf(const json::Object& m, const char* key)
{
    bool v = false;
    json::getBool(m, key, v);
    return v;
}

static double numberOf(const json::Object& m, const char* key)
{
    double v = 0;
    json::getNumber(m, key, v);
    return v;
}

static std::string setpointLine(unsigned seq, bool enable, int speed)
{
    json::Writer w;
    w.add("type", "setpoint").add("seq", static_cast<long long>(seq)).add("enable", enable).add("speed", speed);
    return w.str();
}

static bool connectWithRetry(TestClient& client, int port)
{
    // the server takes a moment to notice that the previous client left
    return waitUntil([&] { return client.connectTo(port); }, 2000ms);
}

static void testTcp()
{
    DriveController controller(std::make_unique<SimDrive>(), 300ms, 20ms);
    std::string error;
    CHECK(controller.start(error));
    TcpServer server(controller, 0, 50);
    CHECK(server.start(error));
    const int port = server.port();
    CHECK(port > 0);

    // ---- client A: full session
    TestClient a;
    CHECK(a.connectTo(port));
    CHECK(a.send(R"({"type":"hello","version":1,"client":"test"})"));
    json::Object m;
    CHECK(a.next(m, 1000ms) && typeOf(m) == "hello_ack");
    std::string drive;
    CHECK(json::getString(m, "drive", drive) && drive == "sim");
    CHECK(numberOf(m, "watchdog_ms") == 300);
    CHECK(numberOf(m, "status_hz") == 50);

    unsigned seq = 1;
    // starts latched: the first enable is ignored
    CHECK(a.send(setpointLine(seq++, true, 40)));
    CHECK(a.waitFor([&](const json::Object& s) {
        return typeOf(s) == "status" && boolOf(s, "latched") && !boolOf(s, "enabled");
    }, 1000ms));

    // re-arm, then enable, and keep sending setpoints as the UI would
    CHECK(a.send(setpointLine(seq++, false, 0)));
    bool enabled = false;
    for (int i = 0; i < 40 && !enabled; ++i) {
        a.send(setpointLine(seq++, true, 40));
        json::Object s;
        if (a.next(s, 50ms) && typeOf(s) == "status") {
            enabled = boolOf(s, "enabled") && numberOf(s, "target") == 40 && !boolOf(s, "latched");
        }
    }
    CHECK(enabled);

    // an old sequence number is ignored
    CHECK(a.send(setpointLine(1, false, 0)));
    for (int i = 0; i < 6; ++i) {
        a.send(setpointLine(seq++, true, 40));
        std::this_thread::sleep_for(20ms);
    }
    CHECK(controller.status().enabled);

    // out-of-range speed gives a warning and changes nothing
    CHECK(a.send(setpointLine(seq++, true, 150)));
    CHECK(a.waitFor([&](const json::Object& s) {
        std::string text;
        return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("out of range") != std::string::npos;
    }, 1000ms));
    CHECK(controller.status().target_speed == 40);

    // ping and pong
    CHECK(a.send(R"({"type":"ping","t":4242})"));
    CHECK(a.waitFor([&](const json::Object& s) { return typeOf(s) == "pong" && numberOf(s, "t") == 4242; }, 1000ms));

    // unknown message type
    CHECK(a.send(R"({"type":"dance"})"));
    CHECK(a.waitFor([&](const json::Object& s) {
        std::string text;
        return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("Unknown") != std::string::npos;
    }, 1000ms));

    // a second client is refused
    {
        TestClient b;
        CHECK(b.connectTo(port));
        json::Object e;
        CHECK(b.next(e, 1000ms) && typeOf(e) == "error");
    }

    // emergency stop
    CHECK(a.send(R"({"type":"estop"})"));
    CHECK(a.waitFor([&](const json::Object& s) {
        return typeOf(s) == "status" && !boolOf(s, "enabled") && boolOf(s, "latched");
    }, 1000ms));

    // the client leaves: the drive stays disabled
    a.close();

    // ---- client B: bad version
    TestClient b;
    CHECK(connectWithRetry(b, port));
    CHECK(b.send(R"({"type":"hello","version":2})"));
    CHECK(b.next(m, 1000ms) && typeOf(m) == "error");
    bool closed = false;
    b.next(m, 1000ms, &closed);
    CHECK(closed);
    b.close();

    // ---- client C: garbage, then the watchdog
    TestClient c;
    CHECK(connectWithRetry(c, port));
    CHECK(c.send("this is not json"));
    CHECK(c.next(m, 1000ms) && typeOf(m) == "error");
    c.close();

    TestClient d;
    CHECK(connectWithRetry(d, port));
    CHECK(d.send(R"({"type":"hello","version":1})"));
    CHECK(d.next(m, 1000ms) && typeOf(m) == "hello_ack");
    seq = 1;
    CHECK(d.send(setpointLine(seq++, false, 0)));
    for (int i = 0; i < 40; ++i) {
        d.send(setpointLine(seq++, true, 30));
        json::Object s;
        d.next(s, 30ms);
        if (controller.status().enabled) {
            break;
        }
    }
    CHECK(controller.status().enabled);
    // now go silent: the daemon must disable on its own and tell us
    CHECK(d.waitFor([&](const json::Object& s) {
        std::string text;
        return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("Watchdog") != std::string::npos;
    }, 2000ms));
    CHECK(d.waitFor([&](const json::Object& s) {
        return typeOf(s) == "status" && !boolOf(s, "enabled") && boolOf(s, "latched");
    }, 1000ms));
    d.close();

    server.stop();
    controller.stop();
}

int main()
{
    testJson();
    testController();
    testTcp();
    std::cout << (g_checks - g_failed) << " of " << g_checks << " checks passed\n";
    return g_failed == 0 ? 0 : 1;
}
