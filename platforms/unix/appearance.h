#pragma once

// One optional desktop settings subscription per player. Returns a descriptor
// for the existing poll loop, or -1 on desktops without a session bus.
int wd_appearance_open(bool *dark);
bool wd_appearance_read(bool *dark);
void wd_appearance_close(void);
