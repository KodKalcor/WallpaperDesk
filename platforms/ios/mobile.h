#pragma once
#include "files.h"
#include "stage.h"

// A single window scene owns the editor. Stage has static lifetime, since a
// background image decode can still finish after a scene has disconnected.
enum MobileCommand {
    EXAMPLES,PREVIOUS,PAUSE,NEXT,EXPAND,ADD,OPEN,EXPORT,ORDER,
    UP,DOWN,REPEAT,REMOVE,APPLY,SHARE,VOLUME,NEW_LIST,UNLOAD_AFTER,FADE,SYNC_HIDDEN,
    UPSCALE,SCALE_TARGET,SCALE_DETAIL,SCALE_COMPARE,SCALE_SAMPLE,SCALE_SPLIT,SCALE_ZOOM,
    SCALE_START,SCALE_USE,
    ABOUT,UPDATES,AUTHOR,PUBLISHER,CODE,RELEASES,UPDATE_MODE,UPDATE_GO,UPDATE_LATER,
    UPDATE_YES,UPDATE_NO,COUNT
};
typedef struct {
    Obj scene,window,controller,root,delegate;
    Obj title,preview,status,scroll,list,header,caption,credit,level,hint;
    Obj controls[COUNT],seconds,time,fit,unload,fade,sync;
    Obj version,about,policy,result,scale_hint,proof,proof_title;
    Obj documents,examples,current;
    WdOptions draft;
    unsigned row;
    int information;
    bool active,paused,expanded,picking_plan,connected,busy,typing,scale_open,compare_open,zoom;
} Mobile;

extern Mobile ui;
extern Stage stage;

static inline const char *path_of(Obj text) { return A0(const char *,text,"fileSystemRepresentation"); }
static inline Obj child_path(Obj folder,const char *name)
{
    return A1(Obj,folder,"stringByAppendingPathComponent:",Obj,wd_string(name));
}

void mobile_message(const char *text);
bool mobile_editor_class(Obj owner);
void mobile_editor(void);
void mobile_refresh(unsigned index);
void mobile_size(void);
void mobile_run(bool remember);
void mobile_activity(void);
void mobile_updates_active(void);
void mobile_scale_update(void);
void mobile_scale_layout(void);
void mobile_scale(int action);
bool mobile_scale_stop(bool disconnect);
void mobile_choose(bool plan);
void mobile_share(bool frame);
void mobile_picked(Obj self,Sel selector,Obj picker,Obj urls);
