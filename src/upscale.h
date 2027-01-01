#pragma once
#include "core.h"

// Offline processing only. All application renderers continue to consume
// ordinary files after this job finishes.
typedef enum { WD_SCALE_DOUBLE, WD_SCALE_HD, WD_SCALE_FHD, WD_SCALE_QHD, WD_SCALE_UHD,
               WD_SCALE_COUNT } WdScaleTarget;
typedef enum { WD_DETAIL_SOFT, WD_DETAIL_BALANCED, WD_DETAIL_SHARP, WD_DETAIL_COUNT } WdDetail;
typedef struct WdUpscale WdUpscale;
// data points to the first visible sample. bytes may exclude the padding
// after the final row. U and V can be separate or interleaved in either order.
typedef struct {
    uint8_t *data;
    size_t bytes,row,pixel;
} WdPlane;

bool wd_nv12_planes(WdPlane planes[3],int w,int h,uint8_t *packed,size_t bytes,bool to_packed);

bool wd_scale_dimensions(int w,int h,WdScaleTarget target,int *width,int *height);

// Supply one canvas for a panorama, or one rectangle per mirrored output.
// The mask contains only sizes allowed by the local encoder and file budget.
typedef struct {
    WdScaleTarget target; // WD_SCALE_COUNT if no larger copy is available
    bool original_fits,copy_fits;
} WdScaleChoice;
WdScaleChoice wd_scale_choice(int w,int h,const WdRect *screens,unsigned count,WdFit fit,unsigned mask);

WdUpscale *wd_upscale_new(int w,int h,int width,int height,WdDetail detail);
bool wd_upscale_uses_avx2(const WdUpscale *plan);
void wd_upscale_free(WdUpscale *plan);
bool wd_upscale_nv12(WdUpscale *plan,const uint8_t *y,const uint8_t *uv,size_t stride,
                     uint8_t *packed,size_t capacity);
bool wd_rotate_nv12(const uint8_t *y,const uint8_t *uv,size_t stride,int w,int h,
                    unsigned degrees,uint8_t *packed,size_t capacity);
