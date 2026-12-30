#pragma once

// A private session connection owns the registration for the whole playlist.
// Its lifetime also covers both surfaces during a step transition.
int wd_shell_open(const char *output);
const char *wd_shell_token(void);
bool wd_shell_confirm(const char *title);
bool wd_shell_opacity(const char *title,unsigned alpha,bool check);
bool wd_shell_paused(bool auto_pause);
bool wd_shell_dispatch(void);
void wd_shell_close(void);
