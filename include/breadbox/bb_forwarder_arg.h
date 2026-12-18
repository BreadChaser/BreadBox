// Wire format shared by the stub, CIA packer and BreadBox launch receiver.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BB_FORWARDER_ARG_SIZE 0x300
#define BB_FORWARDER_SYSTEM_OFFSET 8
#define BB_FORWARDER_SYSTEM_SIZE 16
#define BB_FORWARDER_ID_OFFSET 24
#define BB_FORWARDER_ID_SIZE 32
#define BB_FORWARDER_PATH_OFFSET 56
#define BB_FORWARDER_PATH_SIZE 512

#define BB_FORWARDER_SLOT_MARKER "BBFWtarget-slot"
#define BB_FORWARDER_SLOT_MARKER_SIZE 16
#define BB_FORWARDER_BREADBOX_TITLE UINT64_C(0x000400000B0B0B00)

bool bb_forwarder_arg_valid(const uint8_t *arg, size_t size);
