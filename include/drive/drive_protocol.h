#ifndef DRIVE_PROTOCOL_H
#define DRIVE_PROTOCOL_H

#include "serial/protocol.h"

enum message_id
{
    STATUS_ID = MSG_STATUS,
    COMMAND_ID = MSG_COMMAND
};

enum control_word
{
    ENABLE = CW_ENABLE,
    DISABLE = CW_DISABLE
};

enum status_word
{
    STATE = SW_DISABLED
};

#endif
