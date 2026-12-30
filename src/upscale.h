#pragma once
#include "core.h"

// Offline processing only. All application renderers continue to consume
// ordinary files after this job finishes.
typedef enum { WD_SCALE_DOUBLE, WD_SCALE_HD, WD_SCALE_FHD, WD_SCALE_QHD, WD_SCALE_UHD,
               WD_SCALE_COUNT } WdScaleTarget;
typedef enum { WD_DETAIL_SOFT, WD_DETAIL_BALANCED, WD_DETAIL_SHARP, WD_DETAIL_COUNT } WdDetail;
typedef struct WdUpscale WdUpscale;

bool wd_scale_dimensions(int w,int h,WdScaleTarget target,int *width,int *height);
WdUpscale *wd_upscale_new(int w,int h,int width,int height,WdDetail detail);
void wd_upscale_free(WdUpscale *plan);
bool wd_upscale_nv12(WdUpscale *plan,const uint8_t *y,const uint8_t *uv,size_t stride,
                     uint8_t *packed,size_t capacity);
bool wd_rotate_nv12(const uint8_t *y,const uint8_t *uv,size_t stride,int w,int h,
                    unsigned degrees,uint8_t *packed,size_t capacity);
