#pragma once
#include "album.h"

bool mobile_import(WdOptions *draft,const char *file,const char *documents,const char *examples);
bool mobile_export(const WdOptions *draft,const char *file);
