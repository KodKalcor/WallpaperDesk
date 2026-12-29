#pragma once
#include "store.h"

HRESULT wd_list_import(WdStore *db,const WCHAR *file,const WCHAR *name,WdPlaylist *list,HANDLE cancel);
HRESULT wd_list_export(WdStore *db,const WCHAR *file,const WdPlaylist *list);
