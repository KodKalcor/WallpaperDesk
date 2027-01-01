#pragma once
#include "core.h"

// These C ABI types are for the 64-bit Apple platforms. Every call describes
// the complete method signature, including scalar and structure arguments.
typedef void *Obj;
typedef void *Sel;
typedef void (*Method)(void);
typedef struct { double x,y; } Point;
typedef struct { double w,h; } Extent;
typedef struct { Point origin; Extent size; } Box;
typedef struct { double a,b,c,d,tx,ty; } WdTransform;
static_assert(sizeof(WdTransform)==48);
typedef struct { int64_t value; int32_t scale; uint32_t flags; int64_t epoch; } MediaTime;
typedef struct { MediaTime start,duration; } WdTimeRange;
static_assert(sizeof(WdTimeRange)==48);
static_assert(sizeof(Obj)==8 && sizeof(Box)==32 && sizeof(MediaTime)==24);

typedef struct {
    Method send;
#if defined(__x86_64__)
    Method stret;
#endif
    Obj (*class_named)(const char *);
    Sel (*selector)(const char *);
    Obj (*allocate_class)(Obj,const char *,size_t);
    bool (*add_method)(Obj,Sel,Method,const char *);
    Obj (*protocol)(const char *);
    bool (*adopt)(Obj,Obj);
    void (*register_class)(Obj);
    int32_t (*level)(int32_t);
    Obj (*home)(void);
    Obj (*image_source)(Obj,Obj);
    Obj (*thumbnail)(Obj,size_t,Obj);
    size_t (*image_width)(Obj);
    size_t (*image_height)(Obj);
    void (*release_cf)(Obj);
    Obj thumbnail_size,transform,always,cache,resize;
} Apple;
extern Apple oc;

bool wd_apple_init(void);
Obj wd_constant(const char *name);
Obj wd_make_class(const char *base,const char *name);
bool wd_method(Obj cls,const char *name,Method imp,const char *encoding);
bool wd_adopt(Obj cls,const char *protocol);
Box wd_box(Obj obj,const char *selector);
WdTransform wd_transform_of(Obj obj,const char *selector);
MediaTime wd_time_of(Obj obj,const char *selector);
MediaTime wd_duration(Obj item);
Obj wd_string(const char *text);
Obj wd_file_url(const char *path);
Obj wd_media_asset(const char *path);
Obj wd_keep(Obj obj);
void wd_drop(Obj obj);
void wd_watch(Obj center,Obj observer,const char *event,const char *method,Obj object);

#define CLS(name) oc.class_named(name)
#define SEL(name) oc.selector(name)
#define A0(T,obj,s) ((T (*)(Obj,Sel))oc.send)((obj),SEL(s))
#define A1(T,obj,s,a,x) ((T (*)(Obj,Sel,a))oc.send)((obj),SEL(s),(x))
#define A2(T,obj,s,a,x,b,y) ((T (*)(Obj,Sel,a,b))oc.send)((obj),SEL(s),(x),(y))
#define A3(T,obj,s,a,x,b,y,c,z) ((T (*)(Obj,Sel,a,b,c))oc.send)((obj),SEL(s),(x),(y),(z))
#define A4(T,obj,s,a,x,b,y,c,z,d,q) ((T (*)(Obj,Sel,a,b,c,d))oc.send)((obj),SEL(s),(x),(y),(z),(q))
#define GET(obj,s) A0(Obj,obj,s)
#define PUT(obj,s,x) A1(void,obj,s,Obj,x)
#define FLAG(obj,s,x) A1(void,obj,s,bool,x)
#define ACTION(obj,s) A0(void,obj,s)
#define WATCH(obj,s,method) wd_method((obj),(s),(Method)(method),"v@:@")
#define NEW(name) GET(CLS(name),"new")

static inline Box box(double x,double y,double w,double h)
{
    return (Box){{x,y},{w,h}};
}
