#ifndef FRAME_LINK_H
#define FRAME_LINK_H

#include "serial/frame.h"
#include "serial/serial_port.h"

class FrameLink {
public:
    bool connect(const std::string& port);
    bool disconnect();
    bool ping();
    bool requestCurrent(uint8_t& status, int& milliamps, int& millivolts);
    bool setDrive(uint16_t controlword, int speed, uint8_t& status, int& appliedSpeed);

private:
    bool exchange(const CanFrame& request, CanFrame& reply, uint16_t replyId,
                  uint8_t replyLength, int counterIndex = -1, uint8_t counter = 0);

    SerialPort serial_;
    FrameDecoder decoder_;
    uint8_t pingCounter_ = 0;
    uint8_t commandCounter_ = 0;
};

#endif
