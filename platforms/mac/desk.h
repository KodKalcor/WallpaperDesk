#pragma once
#include "album.h"
#include "stage.h"

enum MacCommand {
    EDITOR=10, ADD_FILES, EXAMPLE, IMPORT_FILE, EXPORT_FILE, ORDER, VOLUME, APPLY, PREVIEW,
    MOVE_UP, MOVE_DOWN, REPEAT, REMOVE, STOP, PAUSE, NEXT, PREVIOUS, MUTE, QUIT, SYSTEM_PHOTO,
    SAVE_STEP, SELECT_DISPLAY, STOP_ALL, UNLOAD_AFTER, UPSCALE, TIMING,
    COMPARE_SIZE, COMPARE_POINT, COMPARE_DETAIL, COMPARE_ZOOM, COMPARE_MOVE, COMPARE_CREATE, COMPARE_CLOSE,
    ABOUT, UPDATES, CHANGE_MODE, GET_UPDATE, APPROVE_UPDATE, REJECT_UPDATE, SKIP_UPDATE,
    VISIT_AUTHOR, VISIT_PUBLISHER, VISIT_CODE, VISIT_RELEASES, CLOSE_INFO
};

typedef struct {
    Stage stage;
    Obj window;
    unsigned display;
    bool preview,manual,missing;
} MacHost;

typedef struct {
    Obj app,delegate,center,status,status_icon,window;
    Obj table,editor_status,mode,seconds,minute,fit,volume,screens,level,automatic,unload;
    Obj upscale,fade,sync,updates,info_window,proof_window;
    bool syncing,interactive,sleeping,screen_sleep,locked;
    int selected;
    WdOptions draft,launch;
    MacHost hosts[WD_MAX_OUTPUTS+1];
    MacHost *last;
} MacApp;

extern MacApp mac;
Obj mac_window(Box rect,unsigned long style,const char *name);
void mac_error(const char *text);
void mac_info(const char *text);
void mac_show(void);
void mac_displays(void);
void mac_audio(int volume);
void mac_select_screen(int screen);
void mac_command(long command);
void mac_info_command(long command);
void mac_update_activity(void);
void mac_cancel_export(void);
bool mac_editor_class(Obj cls);
bool mac_execute(WdOptions *source,bool preview);
bool mac_system_photo(const char *path,int screen);
Obj mac_screen(int index);
const char *mac_file(Obj url);
