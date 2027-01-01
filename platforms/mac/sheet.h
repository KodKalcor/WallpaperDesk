#pragma once
#include "export.h"

// The editor owns the serial export job. A negative sample creates the movie.
bool mac_export_start(int item,int target,int detail,int sample);
void mac_export_cancel_preview(void);

extern const char *const mac_sizes[WD_EXPORT_CHOICES];
extern const char *const mac_details[WD_DETAIL_COUNT];
void mac_compare_open(int item,int target,int detail);
void mac_compare_command(long command);
void mac_compare_result(const WdComparison *pair,int width,int height,const char *error);
