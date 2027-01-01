#include "store_internal.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>

// Keep the original connection open throughout each simulated upgrade. Its
// last committed update lives in the WAL when the other connection takes a copy.
#define CHECK(t) do { if (!(t)) { fprintf(stderr,"snapshot:%d %s\n",__LINE__,#t); return 1; } } while (0)
#define RUN(sql) do { if (sqlite3_exec(db,sql,nullptr,nullptr,nullptr)!=SQLITE_OK) { \
    fprintf(stderr,"snapshot:%d %s: %s\n",__LINE__,sql,sqlite3_errmsg(db)); return 1; } } while (0)

static bool verify(const WCHAR *path,int version,int volume)
{
    if (GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return false;
    sqlite3 *copy=nullptr;
    sqlite3_stmt *q=nullptr;
    bool ok=sqlite3_open16(path,&copy)==SQLITE_OK && wd_store_check(copy,version) &&
            sqlite3_prepare_v2(copy,"SELECT volume FROM settings WHERE id=1",-1,&q,nullptr)==SQLITE_OK &&
            sqlite3_step(q)==SQLITE_ROW && sqlite3_column_int(q,0)==volume;
    sqlite3_finalize(q);
    sqlite3_close(copy);
    return ok;
}

int wmain(void)
{
    wd_initialize();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    static WCHAR dir[WD_PATH],path[WD_PATH],folder[WD_PATH],first[WD_PATH],second[WD_PATH];
    WCHAR leaf[100];
    swprintf(leaf,WD_LEN(leaf),L"Профиль-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,leaf));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    CHECK(wd_data(path,L"library.db") && wd_data(folder,L"backup"));
    CHECK(wd_join(first,WD_PATH,folder,L"library-1.db") && wd_join(second,WD_PATH,folder,L"library-2.db"));
    HRESULT error=S_OK;
    WdStore *db=wd_store_open_result(&error);
    CHECK(db && error==S_OK && wd_store_check(db,10));
    CHECK(GetFileAttributesW(folder)==INVALID_FILE_ATTRIBUTES);
    // Refuse unknown versions, including an unversioned nonempty database.
    RUN("PRAGMA user_version=999");
    CHECK(!wd_store_open_result(&error) && error==WD_E_NEWER_DB && wd_store_check(db,999));
    RUN("PRAGMA user_version=0");
    CHECK(!wd_store_open_result(&error) && error==WD_E_MIGRATION && wd_store_check(db,0));
#define PREVIOUS_CATALOG "DROP TRIGGER forget_render; DROP INDEX catalog_original; ALTER TABLE catalog DROP COLUMN original;"
#define PREVIOUS_SETTINGS PREVIOUS_CATALOG "ALTER TABLE settings DROP COLUMN sync_hidden; " \
                          "ALTER TABLE settings DROP COLUMN fade_ms; ALTER TABLE settings DROP COLUMN update_mode;"
    RUN("PRAGMA wal_autocheckpoint=0;" PREVIOUS_SETTINGS "ALTER TABLE settings DROP COLUMN unload_seconds;"
        "PRAGMA user_version=6; UPDATE settings SET volume=61");
    // A regular file occupies the backup directory. No write can be published.
    HANDLE marker=CreateFileW(folder,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(marker!=INVALID_HANDLE_VALUE && CloseHandle(marker));
    CHECK(!wd_store_open_result(&error) && error==WD_E_BACKUP && wd_store_check(db,6));
    CHECK(DeleteFileW(folder));
    // Reject a database with a dangling assignment before altering its schema.
    RUN("PRAGMA foreign_keys=OFF; INSERT INTO assignment VALUES('missing',9471,0,0)");
    CHECK(!wd_store_open_result(&error) && error==WD_E_BACKUP);
    CHECK(GetFileAttributesW(first)==INVALID_FILE_ATTRIBUTES);
    RUN("DELETE FROM assignment; PRAGMA foreign_keys=ON");
    WdStore *upgraded=wd_store_open_result(&error);
    CHECK(upgraded && error==S_OK && wd_store_check(upgraded,10));
    CHECK(wd_store_prefs(upgraded).sync_hidden);
    CHECK(wd_store_prefs(upgraded).updates==WD_UPDATE_ASK && wd_store_prefs(upgraded).fade_ms==5000);
    CHECK(wd_store_prefs(upgraded).volume==61 && wd_store_prefs(upgraded).unload_seconds==30);
    wd_store_close(upgraded);
    CHECK(verify(first,6,61) && GetFileAttributesW(second)==INVALID_FILE_ATTRIBUTES);
    // An ordinary open neither creates nor rotates a snapshot.
    upgraded=wd_store_open();
    CHECK(upgraded && GetFileAttributesW(second)==INVALID_FILE_ATTRIBUTES);
    wd_store_close(upgraded);
    // Refresh the schema cache on the connection that predates the upgrade
    // before preparing another DDL statement on that connection.
    CHECK(wd_store_check(db,10));
    RUN(PREVIOUS_SETTINGS "PRAGMA user_version=7; UPDATE settings SET volume=62");
    upgraded=wd_store_open();
    CHECK(upgraded && wd_store_check(upgraded,10));
    wd_store_close(upgraded);
    CHECK(verify(first,6,61) && verify(second,7,62));
    // Set a deterministic older timestamp even on coarse filesystems.
    HANDLE h=CreateFileW(first,FILE_WRITE_ATTRIBUTES,0,nullptr,OPEN_EXISTING,0,nullptr);
    FILETIME earlier={.dwHighDateTime=0x01d00000};
    CHECK(h!=INVALID_HANDLE_VALUE && SetFileTime(h,nullptr,nullptr,&earlier) && CloseHandle(h));
    CHECK(wd_store_check(db,10));
    RUN(PREVIOUS_SETTINGS "PRAGMA user_version=7; UPDATE settings SET volume=63");
    upgraded=wd_store_open();
    CHECK(upgraded && wd_store_check(upgraded,10));
    wd_store_close(upgraded);
    CHECK(verify(first,7,63) && verify(second,7,62));
    CHECK(wd_store_check(db,10));
    RUN(PREVIOUS_CATALOG "PRAGMA user_version=9; UPDATE settings SET volume=37, sync_hidden=0");
    upgraded=wd_store_open_result(&error);
    CHECK(upgraded && wd_store_check(upgraded,10) && wd_store_prefs(upgraded).volume==37 &&
          !wd_store_prefs(upgraded).sync_hidden);
    wd_store_close(upgraded);
    CHECK(verify(first,9,37) || verify(second,9,37));
    CHECK(wd_store_check(db,10));
    // Force ALTER TABLE to fail after the copy was written. Roll back changes.
    RUN("PRAGMA user_version=6; UPDATE settings SET volume=64");
    CHECK(!wd_store_open_result(&error) && error==WD_E_MIGRATION && wd_store_check(db,6));
    CHECK(wd_store_prefs(db).volume==64);
    wd_store_close(db);
    CHECK(DeleteFileW(first) && DeleteFileW(second) && RemoveDirectoryW(folder));
    CHECK(DeleteFileW(path) && RemoveDirectoryW(dir));
    CoUninitialize();
    puts("Migration, WAL, rotation, backup refusal, rollback and version protection OK");
    return 0;
}
