#pragma once
#include <stdint.h>
#include <stddef.h>

// A comparison uses only one visible patch. Its storage is independent of
// the movie length and is never part of a playback session.
enum { WD_PATCH_WIDTH=1152, WD_PATCH_HEIGHT=648, WD_PATCH_AREA=WD_PATCH_WIDTH*WD_PATCH_HEIGHT };
typedef enum { WD_BT601, WD_BT709, WD_BT2020 } WdMatrix;
typedef struct {
    const uint8_t *y,*uv;
    size_t stride;
    int width,height;
} WdPixels;
typedef struct {
    int width,height;
    uint32_t pixels[2][WD_PATCH_AREA]; // Opaque 0xAARRGGBB, top down.
} WdComparison;

// Both views share the same color metadata and destination pixel centers.
// Each caller owns its planes, including all visible rows up to stride.
bool wd_compare_nv12(const WdPixels frames[2],WdMatrix matrix,bool full,WdComparison *result);
