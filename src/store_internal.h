#pragma once
#include "store.h"

void wd_store_configure(WdStore *db);
bool wd_store_check(WdStore *db,int version);
bool wd_store_snapshot(WdStore *writer,int version);
