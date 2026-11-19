#include "serial/frame.h"
#include "serial/protocol.h"

#include <algorithm>

bool encodeFrame(const CanFrame* frame, uint8_t* encoded)
{
    if (!frame || !encoded || frame->len > DATA_SIZE) {
        return false;
    }
    encoded[0] = START_BYTE;
    put_u16(encoded + 1, frame->id);
    encoded[3] = frame->len;
    std::copy_n(frame->data, frame->len, encoded + 4);
    std::fill(encoded + 4 + frame->len, encoded + CAN_DATA_SIZE - 1, 0);
    encoded[CAN_DATA_SIZE - 1] = FRAME_TRAILER;
    return true;
}

bool decodeFrame(const uint8_t* encoded, CanFrame* frame)
{
    if (!encoded || !frame || encoded[0] != START_BYTE ||
        encoded[3] > DATA_SIZE || encoded[CAN_DATA_SIZE - 1] != FRAME_TRAILER) {
        return false;
    }
    frame->id = get_u16(encoded + 1);
    frame->len = encoded[3];
    std::copy_n(encoded + 4, DATA_SIZE, frame->data);
    return true;
}

bool FrameDecoder::feed(uint8_t byte, CanFrame& frame)
{
    if ((size_ == 3 && byte > DATA_SIZE) ||
        (size_ == CAN_DATA_SIZE - 1 && byte != FRAME_TRAILER)) {
        size_ = 0;
    }
    if (size_ == 0 && byte != START_BYTE) {
        return false;
    }
    buffer_[size_++] = byte;
    if (size_ < CAN_DATA_SIZE) {
        return false;
    }
    size_ = 0;
    return decodeFrame(buffer_, &frame);
}
