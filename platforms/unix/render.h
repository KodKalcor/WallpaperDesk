#pragma once

// FD 3 is a connected, private socket. A byte from 1 through 101 carries
// volume + 1. The renderer returns a line only for a change in state:
// R <duration_ms>, P <position_ms> or H <hidden>. No frames use this path.
enum { WD_RENDER_PLAY=102, WD_RENDER_PAUSE=103 };
bool wd_local_channel(int kind);
int wd_render_main(int argc,char **argv);
