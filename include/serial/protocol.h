#include <stdint.h>

#ifndef PROTOCOL_H
#define PROTOCOL_H



/* ---------- message IDs (lower id = higher priority, like CAN) ---------- */
#define MSG_EMERGENCY   0x080u   /* drive -> PC */
#define MSG_STATUS      0x180u   /* drive -> PC */
#define MSG_COMMAND     0x200u   /* PC -> drive */
#define MSG_COMMAND_RESPONSE 0x201u
#define MSG_CURRENT_REQUEST 0x300u
#define MSG_CURRENT_RESPONSE 0x301u
#define MSG_PING        0x700u   /* PC -> drive */
#define MSG_PONG        0x701u   /* drive -> PC, echoes the ping counter */

/* ---------- PING / PONG, len 1 ----------
   byte 0 : counter (PC increments, drive echoes it back in PONG) */
#define PING_LEN            1

/* ---------- COMMAND (PC -> drive), len 4 ----------
   byte 0-1 : controlword (little endian)
   byte 2   : counter
   byte 3   : signed speed percentage */
#define COMMAND_LEN         4
#define CW_DISABLE          0x0000u   /* 0 = safe */
#define CW_ENABLE           0x0001u

/* Response payload: status, counter echo, signed applied speed. */
#define COMMAND_RESPONSE_LEN 3
#define COMMAND_STATUS_OK 0u
#define COMMAND_STATUS_INVALID 1u
#define COMMAND_STATUS_DRIVER_ERROR 2u

/* Empty request. Response payload: status, signed little-endian mA. */
#define CURRENT_REQUEST_LEN 0
#define CURRENT_RESPONSE_LEN 5
#define CURRENT_STATUS_OK 0u
#define CURRENT_STATUS_SENSOR_ERROR 1u
#define CURRENT_STATUS_INVALID_REQUEST 2u

/* ---------- STATUS (drive -> PC), len 5 ----------
   byte 0-1 : statusword
   byte 2-3 : error_code
   byte 4   : counter_echo (last command counter received) */
#define STATUS_LEN          5
#define SW_DISABLED         0x0000u
#define SW_ENABLED          0x0001u
#define SW_FAULT            0x0008u

/* ---------- helpers: write/read multi-byte values in a fixed byte order ---------- */
static inline void put_u16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint16_t get_u16(const uint8_t* p)   { return (uint16_t)(p[0] | (p[1] << 8)); }

#endif
