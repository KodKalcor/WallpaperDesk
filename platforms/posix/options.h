#pragma once
#include "plan.h"

typedef enum {
    WD_DESKTOP, WD_X11, WD_WAYLAND, WD_GNOME, WD_KDE, WD_PREVIEW, WD_PLASMA, WD_SHELL, WD_MATE, WD_MAC
} WdBackend;

static inline bool wd_photo_backend(WdBackend b)
{
    return b==WD_GNOME || b==WD_KDE || b==WD_MATE;
}
typedef struct {
    WdPlan plan;
    WdBackend backend;
    enum { WD_PLAYER_AUTO, WD_PLAYER_MPV, WD_PLAYER_GST } player;
    const char *hwdec,*output,*executable;
    int screen,volume,control,unload_seconds,fade_ms;
    bool check,verbose,auto_pause,software,sync_hidden;
    bool video[WD_STEPS];
} WdOptions;

void wd_options_init(WdOptions *options);
int wd_options_parse(WdOptions *options,int argc,char **argv);
int wd_options_resolve(WdOptions *options,const char *playlist);
uint64_t wd_now_ms(void);
unsigned wd_local_ms(void);
uint32_t wd_seed(void);
const char *wd_backend_name(WdBackend backend);
bool wd_read_plan(WdPlan *plan,const char *file);
bool wd_plan_write(const WdPlan *plan,int fd,const char *folder);
