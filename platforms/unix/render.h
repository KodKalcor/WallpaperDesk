#pragma once

#include "playlist.h"
#include <math.h>
#include <stdint.h>

// FD 3 is a connected, private socket. Controller -> renderer: command,
// level (0..100) and two big-endian bytes of linear gain or opacity.
// The renderer replies only on state changes. No frames use this path.
enum { WD_RENDER_PLAY=1, WD_RENDER_PAUSE, WD_RENDER_GAIN, WD_RENDER_OPACITY };
enum { WD_RENDER_BYTES=4, WD_RENDER_SEEK=0x80 };

// The high nibble distinguishes a seek from ordinary control messages.
// The remaining 28 bits hold a whole day's position in milliseconds.
static inline bool wd_pack_seek(unsigned char *bytes,uint64_t position)
{
    if (position>=WD_DAY) return false;
    bytes[0]=(unsigned char)(WD_RENDER_SEEK|(position>>24));
    bytes[1]=(unsigned char)(position>>16);
    bytes[2]=(unsigned char)(position>>8);
    bytes[3]=(unsigned char)position;
    return true;
}

static inline uint64_t wd_unpack_seek(const unsigned char *bytes)
{
    if ((bytes[0]&0xf0)!=WD_RENDER_SEEK) return UINT64_MAX;
    unsigned position=(unsigned)(bytes[0]&15)<<24 | (unsigned)bytes[1]<<16 |
                      (unsigned)bytes[2]<<8 | bytes[3];
    return position<WD_DAY ? position : UINT64_MAX;
}

static inline unsigned wd_pack_weight(unsigned weight)
{
    // Q16 [0,65536] to nearest UNORM16, including both endpoints.
    return weight-(weight>32768u);
}

// mpv cubes its volume setting before scaling samples. Preserve the user's
// original setting at full gain, and interpolate the amplitude in between.
static inline unsigned wd_mpv_level(unsigned level,unsigned gain)
{
    if (!level || !gain) return 0;
    if (gain>=UINT16_MAX) return level*1000;
    return (unsigned)(level*1000.*cbrt(gain/(double)UINT16_MAX)+.5);
}
bool wd_local_channel(int kind);
int wd_render_main(int argc,char **argv);
