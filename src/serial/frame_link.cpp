#include "serial/frame_link.h"
#include "serial/protocol.h"

#include <chrono>
#include <iostream>
#include <thread>

bool FrameLink::connect(const std::string& port)
{
    decoder_ = {};
    return serial_.connect(port);
}

bool FrameLink::disconnect()
{
    decoder_ = {};
    return serial_.disconnect();
}

bool FrameLink::ping()
{
    CanFrame request{MSG_PING, PING_LEN, {pingCounter_++}};
    CanFrame reply{};
    return exchange(request, reply, MSG_PONG, PING_LEN, 0, request.data[0]);
}

bool FrameLink::requestCurrent(uint8_t& status, int& milliamps, int& millivolts)
{
    CanFrame request{MSG_CURRENT_REQUEST, CURRENT_REQUEST_LEN, {}};
    CanFrame reply{};
    if (!exchange(request, reply, MSG_CURRENT_RESPONSE, CURRENT_RESPONSE_LEN)) {
        return false;
    }
    status = reply.data[0];
    const auto encoded = get_u16(reply.data + 1);
    milliamps = encoded < 0x8000 ? encoded : encoded - 0x10000;
    millivolts = get_u16(reply.data + 3);
    return true;
}

bool FrameLink::parseEncoderReply(const CanFrame& reply, uint8_t& status, uint8_t& index,
                                  int32_t& counts, int& countsPerSecond)
{
    if (reply.id != MSG_ENCODER_RESPONSE || reply.len != ENCODER_RESPONSE_LEN) {
        return false;
    }
    status = reply.data[0];
    index = reply.data[1];
    const int64_t position = get_u32(reply.data + 2);
    counts = static_cast<int32_t>(position < 0x80000000LL ? position : position - 0x100000000LL);
    const int velocity = get_u16(reply.data + 6);
    countsPerSecond = velocity < 0x8000 ? velocity : velocity - 0x10000;
    return true;
}

bool FrameLink::requestEncoder(uint8_t index, uint8_t& status, int32_t& counts, int& countsPerSecond)
{
    CanFrame request{MSG_ENCODER_REQUEST, ENCODER_REQUEST_LEN, {index}};
    CanFrame reply{};
    // Short timeout: the STM32 answers within a few ms, and firmware without
    // encoder support never answers, which must not stall the daemon's cycle.
    using namespace std::chrono_literals;
    if (!exchange(request, reply, MSG_ENCODER_RESPONSE, ENCODER_RESPONSE_LEN, 1, index, 200ms)) {
        return false;
    }
    uint8_t echoedIndex = 0;
    return parseEncoderReply(reply, status, echoedIndex, counts, countsPerSecond);
}

bool FrameLink::setDrive(uint16_t controlword, int speed, uint8_t& status, int& appliedSpeed)
{
    if (speed < -100 || speed > 100) {
        return false;
    }
    CanFrame request{MSG_COMMAND, COMMAND_LEN, {}};
    put_u16(request.data, controlword);
    request.data[2] = commandCounter_++;
    request.data[3] = static_cast<uint8_t>(speed);

    CanFrame reply{};
    if (!exchange(request, reply, MSG_COMMAND_RESPONSE, COMMAND_RESPONSE_LEN,
                  1, request.data[2])) {
        return false;
    }
    status = reply.data[0];
    appliedSpeed = reply.data[2] < 0x80 ? reply.data[2] : reply.data[2] - 0x100;
    return true;
}

CanFrame FrameLink::buildCurrentCommand(uint8_t counter, int milliamps, int resistanceMohm)
{
    CanFrame request{MSG_COMMAND, COMMAND_LEN_CURRENT, {}};
    put_u16(request.data, CW_ENABLE | CW_CURRENT_MODE);
    request.data[2] = counter;
    request.data[3] = 0;
    put_u16(request.data + 4, static_cast<uint16_t>(static_cast<int16_t>(milliamps)));
    put_u16(request.data + 6, static_cast<uint16_t>(resistanceMohm / 10));
    return request;
}

bool FrameLink::setDriveCurrent(int milliamps, int resistanceMohm, uint8_t& status, int& appliedDuty)
{
    if (milliamps < -CURRENT_SETPOINT_MAX_MA || milliamps > CURRENT_SETPOINT_MAX_MA ||
        resistanceMohm < 0 || resistanceMohm > 655350) {
        return false;
    }
    const CanFrame request = buildCurrentCommand(commandCounter_++, milliamps, resistanceMohm);
    CanFrame reply{};
    if (!exchange(request, reply, MSG_COMMAND_RESPONSE, COMMAND_RESPONSE_LEN, 1, request.data[2])) {
        return false;
    }
    status = reply.data[0];
    appliedDuty = reply.data[2] < 0x80 ? reply.data[2] : reply.data[2] - 0x100;
    return true;
}

bool FrameLink::exchange(const CanFrame& request, CanFrame& reply, uint16_t replyId,
                         uint8_t replyLength, int counterIndex, uint8_t counter,
                         std::chrono::milliseconds timeout)
{
    uint8_t encoded[CAN_DATA_SIZE];
    if (!encodeFrame(&request, encoded) || !serial_.write(encoded, sizeof(encoded))) {
        std::cerr << "Could not send request. Check the serial connection.\n";
        return false;
    }

    using namespace std::chrono_literals;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        uint8_t byte = 0;
        bool received = false;
        if (!serial_.read(byte, received)) {
            std::cerr << "Could not read from the serial port.\n";
            break;
        }
        if (!received) {
            std::this_thread::sleep_for(1ms);
        } else if (decoder_.feed(byte, reply) && reply.id == replyId &&
                   reply.len == replyLength &&
                   (counterIndex < 0 || reply.data[counterIndex] == counter)) {
            return true;
        }
    }
    decoder_ = {};
    std::cerr << "No matching reply from the drive.\n";
    return false;
}
