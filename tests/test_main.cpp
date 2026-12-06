// Small self-checking test program, no framework needed.
// Run: drivecom_tests   (exit code 0 means everything passed)

#include "drive/drive_controller.h"
#include "drive/sim_drive.h"
#include "net/json_lite.h"
#include "net/tcp_server.h"
#include "serial/frame_link.h"
#include "serial/protocol.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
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
    // the simulated encoder counts forward at a positive speed
    CHECK(holdUntil(c, 50, [&] { return c.status().encoder_valid && c.status().encoder_cps > 1000; }, 2000ms));
    const int32_t counts_before = c.status().encoder_counts;
    CHECK(holdUntil(c, 50, [&] { return c.status().encoder_counts > counts_before + 300; }, 1000ms));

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
    CHECK(holdUntil(c, -30, [&] { return c.status().encoder_cps < -500; }, 2000ms));  // and a negative encoder speed
    const int32_t counts_reverse = c.status().encoder_counts;
    CHECK(holdUntil(c, -30, [&] { return c.status().encoder_counts < counts_reverse - 100; }, 1000ms));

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

// ---------------------------------------------------------------- encoder

static void testEncoderReply()
{
    CanFrame reply{MSG_ENCODER_RESPONSE, ENCODER_RESPONSE_LEN,
                   {ENCODER_STATUS_OK, 1, 0xFB, 0xFF, 0xFF, 0xFF, 0xD4, 0xFE}};   // -5 counts, -300 counts/s
    uint8_t status = 9;
    uint8_t index = 9;
    int32_t counts = 0;
    int cps = 0;
    CHECK(FrameLink::parseEncoderReply(reply, status, index, counts, cps));
    CHECK(status == ENCODER_STATUS_OK && index == 1 && counts == -5 && cps == -300);

    reply = CanFrame{MSG_ENCODER_RESPONSE, ENCODER_RESPONSE_LEN,
                     {ENCODER_STATUS_OK, 0, 0x40, 0xE2, 0x01, 0x00, 0xA0, 0x0F}};       // 123456 counts, 4000 counts/s
    CHECK(FrameLink::parseEncoderReply(reply, status, index, counts, cps));
    CHECK(index == 0 && counts == 123456 && cps == 4000);

    reply = CanFrame{MSG_ENCODER_RESPONSE, ENCODER_RESPONSE_LEN,
                     {ENCODER_STATUS_OK, 0, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0x7F}};       // largest values
    CHECK(FrameLink::parseEncoderReply(reply, status, index, counts, cps));
    CHECK(counts == 2147483647 && cps == 32767);

    reply.len = 5;                                       // wrong length
    CHECK(!FrameLink::parseEncoderReply(reply, status, index, counts, cps));
    reply = CanFrame{MSG_CURRENT_RESPONSE, ENCODER_RESPONSE_LEN, {}};   // wrong id
    CHECK(!FrameLink::parseEncoderReply(reply, status, index, counts, cps));
}

// A drive whose firmware has no encoder support: commands and current work,
// encoder requests never get a reply.
class NoEncoderDrive : public IDrive {
public:
    explicit NoEncoderDrive(std::atomic<int>& encoder_calls) : encoder_calls_(encoder_calls) {}
    bool open(std::string&) override { return true; }
    void close() override {}
    bool setDrive(bool enable, int speed, int& applied, uint8_t& status) override
    {
        applied = enable ? speed : 0;
        status = 0;
        return true;
    }
    bool readCurrent(int& milliamps, int& millivolts, bool& valid) override
    {
        milliamps = 0;
        millivolts = 12000;
        valid = true;
        return true;
    }
    bool readEncoder(int32_t&, int&, bool&) override
    {
        ++encoder_calls_;
        return false;
    }
    const char* kind() const override { return "test"; }

private:
    std::atomic<int>& encoder_calls_;
};

static void testEncoderNotSupported()
{
    std::atomic<int> calls{0};
    DriveController c(std::make_unique<NoEncoderDrive>(calls), 500ms, 10ms);
    std::string error;
    CHECK(c.start(error));
    CHECK(waitUntil([&] { return hasEvent(c, "encoder requests"); }, 1000ms));
    const int calls_after_event = calls;
    CHECK(calls_after_event == 3);                         // gave up after 3 misses
    std::this_thread::sleep_for(100ms);                    // about 10 more cycles
    CHECK(calls == calls_after_event);                     // and stopped asking
    CHECK(c.status().link_ok);                             // the link itself is fine
    CHECK(!c.status().encoder_valid);
    c.stop();
}

// ------------------------------------------------------- current control

// Sends the current setpoint every 30 ms, like the UI does, until the predicate holds.
template <typename Predicate>
static bool holdCurrentUntil(DriveController& c, int milliamps, Predicate predicate, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        c.setCurrentSetpoint(true, milliamps, 10000);
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(30ms);
    }
    return predicate();
}

static void testCurrentFrame()
{
    // -450 mA, 17.00 ohm, counter 7
    const CanFrame f = FrameLink::buildCurrentCommand(7, -450, 17000);
    CHECK(f.id == MSG_COMMAND && f.len == COMMAND_LEN_CURRENT);
    CHECK(f.data[0] == 0x03 && f.data[1] == 0x00);       // enable + current mode
    CHECK(f.data[2] == 7 && f.data[3] == 0);
    CHECK(f.data[4] == 0x3E && f.data[5] == 0xFE);       // -450 = 0xFE3E
    CHECK(f.data[6] == 0xA4 && f.data[7] == 0x06);       // 1700 = 0x06A4 (units of 10 mohm)
    const CanFrame g = FrameLink::buildCurrentCommand(0, 2500, 10000);
    CHECK(g.data[4] == 0xC4 && g.data[5] == 0x09);       // 2500 = 0x09C4
    CHECK(g.data[6] == 0xE8 && g.data[7] == 0x03);       // 1000
}

static void testCurrentController()
{
    DriveController c(std::make_unique<SimDrive>(), 200ms, 20ms);
    std::string error;
    CHECK(c.start(error));
    CHECK(waitUntil([&] { return c.status().link_ok; }, 1000ms));
    CHECK(!c.setCurrentSetpoint(true, 300, 10000));         // latched, like the duty cycle mode
    CHECK(c.setCurrentSetpoint(false, 0, 10000));           // re-arm, in current mode
    CHECK(waitUntil([&] { return c.status().current_mode; }, 1000ms));   // the chosen mode shows while off
    CHECK(!c.status().enabled);

    // the drive holds 300 mA (the simulated drive has its own loop)
    CHECK(holdCurrentUntil(c, 300, [&] {
        const DriveStatus s = c.status();
        return s.enabled && s.current_mode && s.target_current_ma == 300 && std::abs(s.milliamps - 300) < 45;
    }, 10000ms));
    CHECK(c.status().target_speed == 0);                    // no duty target in current mode
    CHECK(c.status().applied_speed > 10);                   // the duty the loop uses

    // a profile needs the duty cycle mode
    Profile profile;
    CHECK(Profile::parse("step:50:0.4", profile, error));
    CHECK(!c.startProfile(1, profile, error));
    CHECK(error.find("duty cycle") != std::string::npos);

    // the other direction: the current is signed
    CHECK(holdCurrentUntil(c, -200, [&] { return c.status().milliamps < -150 && c.status().milliamps > -250; }, 10000ms));

    // back to the duty cycle mode
    CHECK(holdUntil(c, 20, [&] {
        const DriveStatus s = c.status();
        return !s.current_mode && s.target_speed == 20 && s.target_current_ma == 0;
    }, 2000ms));

    // and a profile works again
    CHECK(c.startProfile(2, profile, error));
    c.abortProfile();

    // switching off keeps the mode and zeroes the targets
    CHECK(holdCurrentUntil(c, 100, [&] { return c.status().current_mode && c.status().target_current_ma == 100; }, 2000ms));
    CHECK(c.setCurrentSetpoint(false, 0, 10000));
    CHECK(waitUntil([&] { return !c.status().enabled && c.status().target_current_ma == 0; }, 1000ms));
    CHECK(c.status().current_mode);

    // an emergency stop works in current mode too
    CHECK(holdCurrentUntil(c, 100, [&] { return c.status().enabled && c.status().target_current_ma == 100; }, 2000ms));
    c.emergencyStop();
    CHECK(waitUntil([&] { return !c.status().enabled && c.status().target_current_ma == 0; }, 1000ms));
    c.stop();
}

// A drive without current control refuses the command.
static void testCurrentNotSupported()
{
    std::atomic<int> calls{0};
    DriveController c(std::make_unique<NoEncoderDrive>(calls), 500ms, 10ms);
    std::string error;
    CHECK(c.start(error));
    CHECK(c.setCurrentSetpoint(false, 0, 0));
    CHECK(holdCurrentUntil(c, 300, [&] { return hasEvent(c, "refused current control"); }, 2000ms));
    CHECK(!c.status().enabled);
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

static void testProfile()
{
    Profile p;
    std::string error;
    CHECK(Profile::parse("step:40:2;sine:50:0.5:0:6;ramp:40:0:2;pause:1", p, error));
    CHECK(std::fabs(p.totalSeconds() - 11.0) < 1e-9);
    CHECK(std::fabs(p.speedAt(0.5) - 40) < 1e-9);          // step
    CHECK(std::fabs(p.speedAt(2.5) - 50) < 1e-9);          // sine peak: 0.5 Hz, quarter period at 0.5 s
    CHECK(std::fabs(p.speedAt(3.0)) < 1e-9);               // sine zero crossing
    CHECK(std::fabs(p.speedAt(9.0) - 20) < 1e-9);          // halfway down the ramp
    CHECK(p.speedAt(10.5) == 0);                           // pause
    CHECK(p.speedAt(11.0) == 0 && p.speedAt(-1) == 0);     // outside

    Profile q;
    CHECK(!Profile::parse("", q, error));
    CHECK(!Profile::parse("step:120:1", q, error));        // above 100 percent
    CHECK(!Profile::parse("sine:80:1:30:2", q, error));    // offset + amplitude above 100
    CHECK(!Profile::parse("sine:10:9:0:2", q, error));     // too fast
    CHECK(!Profile::parse("step:10", q, error));           // incomplete
    CHECK(!Profile::parse("jump:10:1", q, error));         // unknown
    CHECK(!Profile::parse("step:10:abc", q, error));       // not a number
    CHECK(!Profile::parse("step:10:0.01", q, error));      // too short
    CHECK(!Profile::parse("pause:200;pause:200", q, error));   // too long
    CHECK(q.empty());
}

static void testProfileController()
{
    DriveController c(std::make_unique<SimDrive>(), 400ms, 20ms);
    std::string error;
    CHECK(c.start(error));
    CHECK(waitUntil([&] { return c.status().link_ok; }, 1000ms));

    Profile p;
    CHECK(Profile::parse("step:50:0.4;pause:0.2", p, error));
    CHECK(!c.startProfile(1, p, error));                    // latched, drive not enabled
    CHECK(c.setSetpoint(false, 0));
    CHECK(!c.startProfile(1, p, error));                    // armed but not enabled
    CHECK(c.setSetpoint(true, 0));

    CHECK(c.startProfile(1, p, error));
    CHECK(!c.startProfile(2, p, error));                    // one at a time
    // the setpoint speed is ignored while it plays; keep the heartbeat going
    CHECK(holdUntil(c, 10, [&] { return c.status().target_speed == 50; }, 1000ms));
    CHECK(holdUntil(c, 10, [&] { return !c.status().profile_running; }, 1500ms));
    CHECK(c.status().profile_id == 1);
    CHECK(c.status().profile_length_ms == 600);
    CHECK(holdUntil(c, 0, [&] { return c.status().enabled && c.status().target_speed == 0; }, 1000ms));   // still enabled, at 0
    CHECK(hasEvent(c, "Profile 1 finished"));

    // an emergency stop ends a running profile
    CHECK(c.startProfile(3, p, error));
    CHECK(c.status().profile_running);
    c.emergencyStop();
    CHECK(waitUntil([&] { return !c.status().profile_running && !c.status().enabled; }, 1000ms));
    CHECK(hasEvent(c, "Profile 3 aborted"));

    // abort leaves the drive enabled at 0
    CHECK(c.setSetpoint(false, 0));
    CHECK(c.setSetpoint(true, 0));
    CHECK(c.startProfile(4, p, error));
    c.abortProfile();
    CHECK(waitUntil([&] { return !c.status().profile_running; }, 1000ms));
    CHECK(hasEvent(c, "Profile 4 aborted"));
    CHECK(c.status().target_speed == 0 || waitUntil([&] { return c.status().target_speed == 0; }, 500ms));
    c.stop();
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

    // every status carries the daemon clock, and it moves forward
    double first_t = -1;
    double last_t = -1;
    for (int i = 0; i < 30 && last_t - first_t < 100; ++i) {
        json::Object s;
        if (a.next(s, 100ms) && typeOf(s) == "status") {
            const double t = numberOf(s, "t_ms");
            if (t <= 0) {
                continue;   // before the first drive cycle
            }
            last_t = t;
            if (first_t < 0) {
                first_t = t;
            }
        }
    }
    CHECK(first_t > 0);
    CHECK(last_t - first_t >= 100);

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

    // the status carries the encoder: valid, and moving forward at a positive speed
    bool encoder_moving = false;
    for (int i = 0; i < 60 && !encoder_moving; ++i) {
        a.send(setpointLine(seq++, true, 40));
        json::Object s;
        if (a.next(s, 50ms) && typeOf(s) == "status") {
            encoder_moving = boolOf(s, "encoder_valid") && numberOf(s, "encoder_cps") > 500 &&
                             numberOf(s, "encoder_counts") > 0;
        }
    }
    CHECK(encoder_moving);

    // profiles: a bad one is refused with a reason, a good one starts and shows in the status
    CHECK(a.send(R"({"type":"profile_start","id":7,"segments":"step:500:1"})"));
    CHECK(a.waitFor([&](const json::Object& s) {
        std::string reason;
        return typeOf(s) == "profile_ack" && !boolOf(s, "ok") && numberOf(s, "id") == 7 &&
               json::getString(s, "reason", reason) && !reason.empty();
    }, 1000ms));
    CHECK(a.send(R"({"type":"profile_start","id":8,"segments":"step:30:0.6;pause:0.2"})"));
    bool ack_ok = false;
    bool running = false;
    for (int i = 0; i < 40 && !(ack_ok && running); ++i) {
        a.send(setpointLine(seq++, true, 40));
        json::Object s;
        if (a.next(s, 50ms)) {
            if (typeOf(s) == "profile_ack") {
                ack_ok = boolOf(s, "ok") && numberOf(s, "id") == 8;
            } else if (typeOf(s) == "status") {
                running = boolOf(s, "profile") && numberOf(s, "profile_id") == 8 && numberOf(s, "profile_len_ms") == 800;
            }
        }
    }
    CHECK(ack_ok);
    CHECK(running);
    CHECK(a.send(R"({"type":"profile_abort"})"));
    bool stopped = false;
    for (int i = 0; i < 40 && !stopped; ++i) {
        a.send(setpointLine(seq++, true, 40));
        json::Object s;
        if (a.next(s, 50ms) && typeOf(s) == "status") {
            stopped = !boolOf(s, "profile");
        }
    }
    CHECK(stopped);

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

    // current control over the network: the setpoint carries a mode and a current
    {
        const auto currentLine = [&](unsigned n, double ma) {
            return std::string(R"({"type":"setpoint","seq":)") + std::to_string(n) +
                   R"(,"enable":true,"mode":"current","current":)" + std::to_string(ma) + R"(,"res_mohm":10000})";
        };
        bool in_current = false;
        for (int i = 0; i < 300 && !in_current; ++i) {
            a.send(currentLine(seq++, 250));
            json::Object s;
            if (a.next(s, 50ms) && typeOf(s) == "status") {
                std::string mode;
                in_current = json::getString(s, "mode", mode) && mode == "current" &&
                             numberOf(s, "target_current") == 250 && numberOf(s, "speed") > 5 && boolOf(s, "enabled");
            }
        }
        CHECK(in_current);
        CHECK(controller.status().target_speed == 0);

        // bad modes and values are ignored with a warning
        CHECK(a.send(R"({"type":"setpoint","seq":900000,"enable":true,"mode":"banana","speed":10})"));
        CHECK(a.waitFor([&](const json::Object& s) {
            std::string text;
            return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("Invalid setpoint") != std::string::npos;
        }, 1000ms));
        CHECK(a.send(R"({"type":"setpoint","seq":900001,"enable":true,"mode":"current"})"));   // no current
        CHECK(a.waitFor([&](const json::Object& s) {
            std::string text;
            return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("Invalid setpoint") != std::string::npos;
        }, 1000ms));
        CHECK(a.send(currentLine(900002, 3000)));
        CHECK(a.waitFor([&](const json::Object& s) {
            std::string text;
            return typeOf(s) == "event" && json::getString(s, "text", text) && text.find("current out of range") != std::string::npos;
        }, 1000ms));
        seq = 900003;

        // a setpoint without a mode is duty cycle, as before
        bool in_duty = false;
        for (int i = 0; i < 100 && !in_duty; ++i) {
            a.send(setpointLine(seq++, true, 30));
            json::Object s;
            if (a.next(s, 50ms) && typeOf(s) == "status") {
                std::string mode;
                in_duty = json::getString(s, "mode", mode) && mode == "duty" && numberOf(s, "target") == 30 &&
                          numberOf(s, "target_current") == 0;
            }
        }
        CHECK(in_duty);
    }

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
    testEncoderReply();
    testEncoderNotSupported();
    testProfile();
    testProfileController();
    testCurrentFrame();
    testCurrentController();
    testCurrentNotSupported();
    testTcp();
    std::cout << (g_checks - g_failed) << " of " << g_checks << " checks passed\n";
    return g_failed == 0 ? 0 : 1;
}
