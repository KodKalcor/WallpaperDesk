#include "control.h"
#include "events.h"
#include <stdio.h>
#include <stdlib.h>

// Drive the real controller without changing the foreground window, keyboard
// state, user database, desktop configuration or Explorer.
#define CHECK(test) do { if (!(test)) { fprintf(stderr,"control:%d %s (last error %lu)\n", \
    __LINE__,#test,GetLastError()); goto cleanup; } } while (0)
static bool dispatch(WdCommand c,WdStatus *s)
{
    WdStatus state={};
    if (!s) s=&state;
    wd_dispatch(&c,s);
    if (FAILED(s->result)) fprintf(stderr,"operation %u returned %08lx\n",c.op,(DWORD)s->result);
    return SUCCEEDED(s->result);
}

static bool wait_for(int64_t profile,int64_t file,unsigned members)
{
    uint64_t deadline=GetTickCount64()+6500;
    do {
        wd_refresh();
        Slot *s=&app.slots[0];
        if (app.temporary==profile && !app.change && !s->pending && !s->stage.process &&
            s->saved.id==file && (!file || s->player.process) && app.links[0].members==members) return true;
        Sleep(10);
    } while (GetTickCount64()<deadline);
    fprintf(stderr,"profile %lld desired %lld waiting %d error %08lx active file %lld\n",
            app.temporary,app.desired_profile,!!app.change,(DWORD)app.slots[0].error,app.slots[0].saved.id);
    return false;
}

static bool photo(WCHAR *dir,const WCHAR *leaf,COLORREF color)
{
    WdImage pixels={};
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    bool ok=s && p && wd_join(s->path,WD_PATH,dir,leaf) && wd_image_new(&pixels,160,90,color) &&
        wd_image_save(&pixels,s->path)==S_OK && wd_probe_source(app.job,s,p,nullptr)==S_OK &&
        wd_store_add(app.db,s,p,0)==S_OK;
    wd_image_free(&pixels);
    free(s);
    free(p);
    return ok;
}

static int64_t movie(const WCHAR *path)
{
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    bool ok=s && p && GetFullPathNameW(path,WD_PATH,s->path,nullptr) &&
        wd_probe_source(app.job,s,p,nullptr)==S_OK && s->kind==WD_VIDEO &&
        wd_store_add(app.db,s,p,0)==S_OK;
    int64_t id=ok ? s->id : 0;
    free(p);
    free(s);
    return id;
}

static bool volume_during_startup(void)
{
    bool ok=false;
    WdChannel *shared=calloc(1,sizeof(*shared));
    WdChild player={.shared=shared,.control=CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    CHECK(shared && player.control && shared->state==WD_LOADING);
    wd_child_volume(&player,55);
    CHECK(shared->volume==55 && WaitForSingleObject(player.control,0)==WAIT_TIMEOUT);
    wd_child_volume(&player,0);
    CHECK(!shared->volume && WaitForSingleObject(player.control,0)==WAIT_TIMEOUT);
    InterlockedExchange(&shared->state,WD_PREPARED);
    wd_child_volume(&player,40);
    CHECK(shared->volume==40 && WaitForSingleObject(player.control,0)==WAIT_OBJECT_0);
    wd_child_volume(&player,40);
    CHECK(WaitForSingleObject(player.control,0)==WAIT_TIMEOUT);
    wd_child_volume(&player,0);
    CHECK(!shared->volume && WaitForSingleObject(player.control,0)==WAIT_OBJECT_0);
    ok=true;
cleanup:
    if (player.control) CloseHandle(player.control);
    free(shared);
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (!volume_during_startup()) return 1;
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    int result=1;
    WCHAR dir[WD_PATH],temp[WD_PATH],name[120];
    swprintf(name,WD_LEN(name),L"control-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,name));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",L"3"));
    app.headless=true;
    app.topology=1;
    app.count=app.total=wd_outputs(app.displays);
    CHECK(app.count==3);
    for (int i=0;i<3;i++) app.links[i]=(Link){.owner=i,.members=1u<<i};
    app.prefs=wd_defaults();
    app.db=wd_store_open();
    app.job=wd_job();
    app.window=CreateWindowExW(0,L"Static",L"Test",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(app.job && app.db && app.window);
    CHECK(photo(dir,L"Море.png",RGB(0,44,160)) && photo(dir,L"Вечер.png",RGB(50,28,5)));
    CHECK(dispatch((WdCommand){.op=WD_GROUP,.members=7,.layout=WD_SPAN,.asset={.id=2}},nullptr));
    CHECK(wait_for(0,2,7));
    int64_t span=0,base=0;
    CHECK(wd_profile_save(app.db,L"Вечер",app.displays,3,&span)==S_OK);
    CHECK(dispatch((WdCommand){.op=WD_CLEAR,.index=2},nullptr));
    CHECK(dispatch((WdCommand){.op=WD_SET,.asset={.id=1}},nullptr) && wait_for(0,1,1));
    CHECK(wd_profile_save(app.db,L"Обычный",app.displays,3,&base)==S_OK);
    int64_t id=0;
    WdRule rule={.target=L"Example.exe",.reaction=WD_RULE_PAUSE,.enabled=true};
    CHECK(wd_rule_write(app.db,&rule,&id)==S_OK);
    rule.target=L"D:\\Игры\\Example.exe";
    rule.reaction=WD_RULE_MUTE;
    rule.profile=span;
    CHECK(wd_rule_write(app.db,&rule,&id)==S_OK && wd_controls_load()==S_OK);
    wd_rule_select(L"C:\\Programs\\Example.exe",2);
    wd_refresh();
    CHECK(app.reactions[1]==WD_RULE_PAUSE && app.reactions[0]==WD_RULE_DEFAULT && !app.change);
    app.prefs.sound=true;
    app.prefs.speaker=1;
    wd_rule_select(L"d:\\ИГРЫ\\example.exe",2);
    CHECK(wait_for(span,2,7));
    CHECK(!wd_group_volume(7) && app.prefs.volume>0 && app.prefs.sound);
    wd_rule_select(L"D:\\Игры\\Example.exe",1);
    CHECK(wd_group_volume(7)==app.prefs.volume && app.rule_id==id);
    WdStatus status={};
    CHECK(dispatch((WdCommand){.op=WD_STATUS},&status));
    CHECK(status.temporary==span && status.rule_id==id && status.screen[0].rule==WD_RULE_MUTE);
    CHECK(wd_store_assignment(app.db,app.displays[0].key).id==1);
    CHECK(!wd_store_assignment(app.db,app.displays[2].key).id);
    wd_rule_select(nullptr,0);
    CHECK(wait_for(0,1,1) && !app.slots[1].saved.id && !app.slots[2].saved.id);
    // Focus can change again before the staged host finishes decoding.
    wd_rule_select(L"D:\\Игры\\Example.exe",7);
    wd_refresh();
    wd_rule_select(nullptr,0);
    CHECK(wait_for(0,1,1));
    wd_rule_select(L"D:\\Игры\\Example.exe",1);
    CHECK(wait_for(span,2,7));
    CHECK(dispatch((WdCommand){.op=WD_GROUP,.members=3,.layout=WD_DUPLICATE,.asset={.id=1}},&status));
    CHECK(status.deferred && status.temporary==span && status.screen[0].asset.id==2);
    CHECK(dispatch((WdCommand){.op=WD_SET,.index=1,.asset={.id=2,.fit=WD_CONTAIN}},&status));
    CHECK(status.deferred && status.screen[0].layout==WD_SPAN);
    wd_rule_select(nullptr,0);
    CHECK(wait_for(0,2,3) && app.slots[0].saved.fit==WD_CONTAIN && !app.slots[2].saved.id);
    CHECK(dispatch((WdCommand){.op=WD_PROFILE,.asset={.id=base}},nullptr) && wait_for(0,1,1));
    CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE},nullptr));
    wd_rule_select(L"D:\\Игры\\Example.exe",1);
    wd_refresh();
    CHECK(app.manual==WD_PAUSE && app.change && !app.temporary && app.slots[0].saved.id==1);
    wd_rule_select(nullptr,0);
    wd_refresh();
    CHECK(app.manual==WD_PAUSE && !app.change && !app.temporary);
    CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO},nullptr));
    // Do not change the actual Windows theme or log the user out. Drive the
    // policy with explicit event identifiers and exercise the real store.
    WdPlaylist events={.info={.name=L"Утро и вечер",.count=2,.trigger=WD_ON_THEME},
                       .steps={{1,1,0,WD_COVER},{2,1,0,WD_COVER}}};
    CHECK(wd_list_save(app.db,&events)==S_OK);
    app.appearance=WD_LIGHT;
    CHECK(dispatch((WdCommand){.op=WD_PLAY_LIST,.asset={.id=events.info.id}},nullptr));
    CHECK(wait_for(0,1,1));
    CHECK(app.slots[0].active && !app.slots[0].active->timer.running);
    app.appearance=WD_DARK;
    CHECK(wait_for(0,2,1));
    CHECK(wd_list_playing(app.db,app.displays[0].key).marker==WD_DARK);
    CHECK(dispatch((WdCommand){.op=WD_NEXT},nullptr) && wait_for(0,1,1));
    wd_refresh();
    CHECK(!app.slots[0].pending && app.slots[0].saved.id==1);
    app.appearance=WD_LIGHT;
    CHECK(wait_for(0,1,1));
    CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE},nullptr));
    app.appearance=WD_DARK;
    wd_refresh();
    CHECK(!app.slots[0].pending && app.slots[0].saved.id==1);
    CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO},nullptr) && wait_for(0,2,1));
    events.info.trigger=WD_ON_SIGNIN;
    CHECK(wd_list_save(app.db,&events)==S_OK);
    app.signin=1234567;
    CHECK(dispatch((WdCommand){.op=WD_PLAY_LIST,.asset={.id=events.info.id}},nullptr) && wait_for(0,1,1));
    CHECK(app.slots[0].active && !app.slots[0].active->timer.running);
    WdPlayback p=wd_list_playing(app.db,app.displays[0].key);
    CHECK(p.marker==app.signin && p.position==0);
    Show *repeat=nullptr;
    CHECK(wd_show_load(p,1,&repeat)==S_OK && wd_current(&repeat->sequence)==0);
    free(repeat);
    app.signin++;
    CHECK(wd_show_load(p,1,&repeat)==S_OK && wd_current(&repeat->sequence)==1 && repeat->marker==app.signin);
    p.position=1;
    p.marker=repeat->marker;
    free(repeat);
    CHECK(wd_show_load(p,2,&repeat)==S_OK && wd_current(&repeat->sequence)==1);
    free(repeat);
    CHECK(dispatch((WdCommand){.op=WD_PROFILE,.asset={.id=base}},nullptr) && wait_for(0,1,1));
    CHECK(!app.slots[0].active);
    // A final mode edit can commit while the first player is opening. The
    // notification about the change can arrive after the host is ready.
    WdPlaylist changing={.info={.name=L"Быстрый старт",.count=2},
                         .steps={{1,30,0,WD_COVER},{2,30,1,WD_COVER}}};
    CHECK(wd_list_save(app.db,&changing)==S_OK);
    for (int replace=0;replace<2;replace++) {
        CHECK(dispatch((WdCommand){.op=WD_PLAY_LIST,.asset={.id=changing.info.id}},nullptr));
        CHECK(app.slots[0].pending && app.slots[0].queued);
        changing.info.trigger=replace ? WD_TIMED : WD_ON_SIGNIN;
        changing.steps[0].asset=replace ? 2 : 1;
        CHECK(wd_list_save(app.db,&changing)==S_OK);
        CHECK(wait_for(0,changing.steps[0].asset,1));
        Slot *slot=&app.slots[0];
        CHECK(slot->active && slot->error==S_OK);
        CHECK(slot->active->list.info.revision==changing.info.revision);
        CHECK(slot->active->list.info.trigger==changing.info.trigger);
        CHECK(wd_list_playing(app.db,app.displays[0].key).revision==changing.info.revision);
        CHECK(dispatch((WdCommand){.op=WD_LIST_CHANGED},nullptr));
        CHECK(!slot->pending && slot->active);
        CHECK(dispatch((WdCommand){.op=WD_STOP_LIST},nullptr) && !slot->active);
    }
    CHECK(dispatch((WdCommand){.op=WD_PROFILE,.asset={.id=base}},nullptr) && wait_for(0,1,1));
    CHECK(dispatch((WdCommand){.op=WD_PLAY_LIST,.asset={.id=changing.info.id}},nullptr));
    CHECK(app.slots[0].pending && app.slots[0].queued);
    CHECK(wd_list_delete(app.db,changing.info.id,changing.info.revision)==S_OK);
    CHECK(wait_for(0,1,1) && app.slots[0].error==WD_E_STALE && !app.slots[0].active);
    CHECK(!wd_list_playing(app.db,app.displays[0].key).id);
    CHECK(dispatch((WdCommand){.op=WD_CANCEL},nullptr));
    puts("Concurrent playlist mode, first item and deletion checked at first presentation");

    // Check an OS registration conflict on our own message-only window. No
    // input is synthesized. The temporary registration is removed on exit.
    WdShortcut key={.action=WD_KEY_TOGGLE};
    CHECK(wd_key_parse(L"Ctrl+Alt+Shift+F23",&key));
    CHECK(wd_key_write(app.db,&key,&id)==S_OK);
    bool reserved=RegisterHotKey(app.window,32000,key.mods|MOD_NOREPEAT,key.key)!=FALSE;
    app.headless=false;
    CHECK(wd_controls_load()==S_OK && app.key_conflicts==1 && !app.registered);
    if (reserved) {
        CHECK(UnregisterHotKey(app.window,32000));
        CHECK(wd_controls_load()==S_OK && !app.key_conflicts && app.registered==1);
    } else {
        puts("System owns test chord. Verifying command processing without registration.");
        app.registered=1;
    }
    app.headless=true;
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,VK_F22));
    CHECK(app.manual==WD_AUTO);
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,key.key));
    CHECK(app.manual==WD_PAUSE);
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,key.key));
    CHECK(app.manual==WD_AUTO);
    app.bindings.keys[0].action=WD_KEY_QUIETER;
    unsigned volume=app.prefs.volume;
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,key.key));
    CHECK(app.prefs.volume+5==volume);
    app.bindings.keys[0].action=WD_KEY_MUTE;
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,key.key));
    CHECK(!app.prefs.sound);
    app.bindings.keys[0].action=WD_KEY_PROFILE;
    app.bindings.keys[0].profile=span;
    wd_hotkey(WD_HOTKEY_FIRST,MAKELPARAM(key.mods,key.key));
    CHECK(wait_for(0,2,7));
    CHECK(dispatch((WdCommand){.op=WD_PROFILE,.asset={.id=base}},nullptr) && wait_for(0,1,1));
    // The alternate source is gone. Keep the existing desktop, report the
    // failure, and do not retry on unrelated window events.
    CHECK(wd_join(temp,WD_PATH,dir,L"Вечер.png") && DeleteFileW(temp));
    wd_rule_select(L"D:\\Игры\\Example.exe",1);
    wd_refresh();
    CHECK(app.profile_failed && !app.temporary && !app.change && app.slots[0].saved.id==1);
    for (int i=0;i<5;i++) { wd_refresh(); CHECK(!app.change && app.profile_failed); }
    wd_rule_select(nullptr,0);
    CHECK(!app.profile_failed);
    if (argc==2) {
        int64_t video=movie(argv[1]);
        CHECK(video>0);
        WdCommand prefs={.op=WD_PREFS,.prefs=app.prefs};
        prefs.prefs.unload_seconds=1;
        prefs.prefs.sync_hidden=false; // opt out and resume at the exact paused frame
        prefs.prefs.sound=false;
        CHECK(dispatch(prefs,nullptr));
        CHECK(dispatch((WdCommand){.op=WD_GROUP,.members=7,.layout=WD_SPAN,.asset={.id=video}},nullptr));
        CHECK(wait_for(0,video,7));
        Slot *s=&app.slots[0];
        HANDLE process=s->player.process;
        wd_rule_select(L"C:\\Programs\\Example.exe",3);
        wd_refresh();
        CHECK(s->decision.action==WD_RUN && s->decision.deadline);
        Sleep(1050);
        wd_refresh();
        for (int i=0;i<100 && s->player.shared && s->player.shared->attached!=4;i++) Sleep(10);
        CHECK(s->player.process==process && s->player.shared->attached==4 && !s->decision.deadline);
        // The last visible output becomes covered. Timed release is
        // disabled while the reader is still resident, then re-enabled.
        app.covered[2]=true;
        wd_refresh();
        CHECK(s->decision.action==WD_HOLD && s->decision.deadline);
        prefs.prefs.unload_seconds=0;
        CHECK(dispatch(prefs,nullptr) && !s->decision.deadline);
        Sleep(1050);
        wd_refresh();
        CHECK(s->player.process==process && s->player.shared->state==WD_FROZEN);
        prefs.prefs.unload_seconds=1;
        CHECK(dispatch(prefs,nullptr) && s->decision.deadline);
        CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE},nullptr) && !s->decision.deadline);
        Sleep(1050);
        wd_refresh();
        CHECK(s->player.process==process && s->decision.reason==WD_MANUAL);
        CHECK(dispatch((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO},nullptr) && s->decision.deadline);
        int64_t saved=s->player.shared->position;
        CHECK(saved>0);
        Sleep(1050);
        wd_refresh();
        CHECK(!s->player.process && !s->decision.deadline && s->resume_at==saved);
        app.covered[2]=false;
        wd_rule_select(nullptr,0);
        CHECK(wait_for(0,video,7));
        CHECK(llabs(s->player.shared->first_position-saved)<=WD_MS_100NS && !s->resume_at);
        puts("Video delay, manual pause, hidden panel release and group restore OK");
    }
    result=0;
cleanup:
    wd_controls_close();
    if (app.window) DestroyWindow(app.window);
    wd_layout_cancel(S_OK);
    for (int i=0;i<app.count;i++) wd_reset_slot(&app.slots[i]);
    if (app.job) CloseHandle(app.job);
    wd_store_close(app.db);
    if (!result) {
        if (wd_data(temp,L"library.db")) DeleteFileW(temp);
        if (wd_join(temp,WD_PATH,dir,L"Море.png")) DeleteFileW(temp);
        RemoveDirectoryW(dir);
        puts("Foreground rule priority, per-panel mute, temporary layout, base edits, cancellation and shortcuts OK");
    }
    CoUninitialize();
    return result;
}
