#pragma once

#include <stddef.h>
#include <stdint.h>

#define TXT_TYPE_PLAIN          0      // a plain text message
#define TXT_TYPE_CLI_DATA       1      // a CLI command -or- reply
#define TXT_TYPE_SIGNED_PLAIN   2      // plain text, signed by sender
#define TXT_TYPE_CLI_COMMAND    3      // a CLI command (explictly)
// this fork: SIGNED_PLAIN with the text in one byte Cyrillic (helpers/TextPack.h), only to a receiver that
// said it can read it. Far from upstream's numbers (they count up from 0); the field has 6 bits.
#define TXT_TYPE_SIGNED_PACKED  32
// this fork: several room posts in one message (helpers/RoomMulti.h), same rules as PACKED. A node that
// does not know it drops it without an ACK; it is only sent to one that said at login that it reads it.
#define TXT_TYPE_SIGNED_MULTI   33

#define DATA_TYPE_RESERVED      0x0000 // reserved for future use
#define DATA_TYPE_DEV           0xFFFF // developer namespace for experimenting with group/channel datagrams and building apps

class StrHelper {
public:
  static void strncpy(char* dest, const char* src, size_t buf_sz);
  static void strzcpy(char* dest, const char* src, size_t buf_sz);   // pads with trailing nulls
  static const char* ftoa(float f);
  static const char* ftoa3(float f); //Converts float to string with 3 decimal places
  static bool isBlank(const char* str);
  static uint32_t fromHex(const char* src);
};
