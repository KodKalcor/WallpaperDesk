#pragma once
#include "native.h"
#include "options.h"
#include <dispatch/dispatch.h>

// The main queue owns both layers. Their addresses are stable while the
// front and back pointers swap. Detached jobs carry a generation number.
typedef struct Stage Stage;
typedef struct {
    Obj surface,layer,player,item;
    uint64_t generation,deadline,seek_until;
    MediaTime resume;
    unsigned px,py;
    int index;
    bool movie,ready,playing,loading_image,corrected;
} StageLayer;

struct Stage {
    WdOptions options;
    Obj root;
    StageLayer slots[2],*front,*back;
    WdTransition transition;
    WdResume recovery;
    uint64_t media[WD_STEPS];
    uint64_t generation,release_at;
    dispatch_source_t timer;
    void (*report)(Stage *stage,int step);
    double width,height,scale;
    unsigned weight,metadata;
    bool active,manual,accepted,rebuilding,probing,pinned;
};

void stage_open(Stage *stage,Obj root,void (*report)(Stage *,int));
void stage_size(Stage *stage,double width,double height,double scale);
bool stage_apply(Stage *stage,WdOptions *source);
void stage_activity(Stage *stage,bool active,bool manual);
void stage_unload_after(Stage *stage,int seconds);
void stage_timing(Stage *stage,int fade_ms,bool sync_hidden);
void stage_background(Stage *stage);
void stage_clock(Stage *stage);
void stage_appearance(Stage *stage,bool dark);
void stage_volume(Stage *stage,int volume);
void stage_move(Stage *stage,int direction);
void stage_end(Stage *stage,Obj item,bool failed);
void stage_clear(Stage *stage);
Obj stage_image(const char *file,unsigned size);
