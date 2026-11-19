#ifndef CAN_FRAME_H
#define CAN_FRAME_H

#include <cstdint>

constexpr uint8_t START_BYTE = 0xAA;
constexpr uint8_t FRAME_TRAILER = 0xFF;
constexpr int DATA_SIZE = 8;
constexpr int CAN_DATA_SIZE = 13;

struct CanFrame {
    uint16_t id;
    uint8_t len;
    uint8_t data[DATA_SIZE];
};

bool decodeFrame(const uint8_t* encoded, CanFrame* frame);
bool encodeFrame(const CanFrame* frame, uint8_t* encoded);

class FrameDecoder {
public:
    bool feed(uint8_t byte, CanFrame& frame);

private:
    uint8_t buffer_[CAN_DATA_SIZE]{};
    int size_ = 0;
};

#endif
