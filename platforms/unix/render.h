#pragma once

#include <math.h>
#include <stdint.h>

// FD 3 is a connected, private socket. Controller -> renderer: command,
// level (0..100) and two big-endian bytes of linear gain or opacity.
// The renderer replies only on state changes. No frames use this path.
enum { WD_RENDER_PLAY=1, WD_RENDER_PAUSE, WD_RENDER_GAIN, WD_RENDER_OPACITY };
enum { WD_RENDER_BYTES=4 };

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
