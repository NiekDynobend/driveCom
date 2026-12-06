#ifndef FRAME_LINK_H
#define FRAME_LINK_H

#include "serial/frame.h"
#include "serial/serial_port.h"

#include <chrono>

class FrameLink {
public:
    bool connect(const std::string& port);
    bool disconnect();
    bool ping();
    bool requestCurrent(uint8_t& status, int& milliamps, int& millivolts);
    bool setDrive(uint16_t controlword, int speed, uint8_t& status, int& appliedSpeed);

    // Current control (see protocol.h): the drive holds `milliamps` with its own loop. appliedDuty is
    // the duty cycle in percent that the loop uses. Returns false when no reply came.
    bool setDriveCurrent(int milliamps, int resistanceMohm, uint8_t& status, int& appliedDuty);

    // The frame setDriveCurrent sends. Public for the tests.
    static CanFrame buildCurrentCommand(uint8_t counter, int milliamps, int resistanceMohm);

    // Encoder `index` (0 = motor 1, 1 = motor 2). Returns false when no reply
    // came; status is the drive's answer (ENCODER_STATUS_*). counts is the
    // position since the STM32 started, countsPerSecond the speed.
    bool requestEncoder(uint8_t index, uint8_t& status, int32_t& counts, int& countsPerSecond);

    // Reads the payload of an ENCODER_RESPONSE frame. Returns false when the
    // frame is not one.
    static bool parseEncoderReply(const CanFrame& reply, uint8_t& status, uint8_t& index,
                                  int32_t& counts, int& countsPerSecond);

private:
    bool exchange(const CanFrame& request, CanFrame& reply, uint16_t replyId,
                  uint8_t replyLength, int counterIndex = -1, uint8_t counter = 0,
                  std::chrono::milliseconds timeout = std::chrono::milliseconds(1000));

    SerialPort serial_;
    FrameDecoder decoder_;
    uint8_t pingCounter_ = 0;
    uint8_t commandCounter_ = 0;
};

#endif
