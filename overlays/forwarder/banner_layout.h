#pragma once

// Shared by the build generator and the fixed-offset overlay painter.
// 509888-byte retail CIAs leave 14400 bytes under BB_FORWARDER_CIA_MAX.
// The literal stream is fixed size, independent of the cover contents.
#define BB_BANNER_VERTICES 0x1cb8
#define BB_BANNER_COMPACT 128
#define BB_BANNER_CGFX_SIZE 0x22000
#define BB_BANNER_SPINE_LEFT 224
#define BB_BANNER_SPINE_WIDTH 32
#define BB_BANNER_SPINE_HEIGHT 128
#define BB_BANNER_TEXTURE 0x2000
#define BB_BANNER_COMMON 0x88
#define BB_BANNER_AUDIO_HEADER 0xc0
#define BB_BANNER_MAX_FRAMES 66150
#define BB_BANNER_AUDIO_SLOT 264832

// System, shelf dimensions in mm, front atlas rectangle, spine tint (RGBA4444).
// The PS1 cover is inset into the jewel case, with space for its dark hinge.
#define BB_BANNER_CASES(X) \
	X(ps1, 142, 125, 10.5, 16, 14, 204, 196, 0x223f) \
	X(gba, 125, 125, 23, 1, 1, 222, 222, 0xcabf) \
	X(gb, 125, 125, 24, 1, 1, 222, 222, 0xdcaf) \
	X(nes, 127, 178, 25, 33, 1, 158, 222, 0x665f) \
	X(snes, 178, 127, 25, 1, 33, 222, 158, 0x656f)
