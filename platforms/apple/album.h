#pragma once
#include "options.h"

// An editable list never aliases the playing snapshot. A failed import,
// insertion or edit must leave the existing draft intact.
// Move only the plan and the media types. Preserve all device preferences,
// including changes made while an import was running in the background.
void album_take(WdOptions *to,WdOptions *from);
bool album_open(WdOptions *draft,const char *playlist);
bool album_save(const WdOptions *draft,const char *file);
bool album_copy(WdOptions *out,const WdOptions *draft);
bool album_append(WdOptions *draft,const char *const *files,unsigned count);
bool album_edit(WdOptions *draft,unsigned index,const char *seconds,const char *time,int fit);
bool album_move(WdOptions *draft,unsigned index,int direction);
bool album_repeat(WdOptions *draft,unsigned index);
bool album_remove(WdOptions *draft,unsigned index);
bool album_order(WdOptions *draft,int mode);
