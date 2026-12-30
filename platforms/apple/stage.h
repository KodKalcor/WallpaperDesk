#pragma once
#include "native.h"
#include "options.h"
#include <dispatch/dispatch.h>

// All state, except for a detached image job, belongs to the main queue.
// The platform owns this record for the lifetime of the application.
typedef struct Stage Stage;
struct Stage {
    WdOptions options;
    Obj root,visible,loading,player,item;
    dispatch_source_t timer;
    void (*report)(Stage *stage,int step);
    double width,height,scale;
    unsigned px,py;
    uint64_t generation,deadline,release_at,seek_until;
    MediaTime resume_time;
    int index;
    bool active,manual,accepted,playing,loading_image,need_image;
    bool visible_movie,waiting,installed;
};

void stage_open(Stage *stage,Obj root,void (*report)(Stage *,int));
void stage_size(Stage *stage,double width,double height,double scale);
bool stage_apply(Stage *stage,WdOptions *source);
void stage_activity(Stage *stage,bool active,bool manual);
void stage_unload_after(Stage *stage,int seconds);
void stage_background(Stage *stage);
void stage_clock(Stage *stage);
void stage_appearance(Stage *stage,bool dark);
void stage_volume(Stage *stage,int volume);
void stage_move(Stage *stage,int direction);
void stage_end(Stage *stage,Obj item,bool failed);
void stage_clear(Stage *stage);
Obj stage_image(const char *file,unsigned size);
