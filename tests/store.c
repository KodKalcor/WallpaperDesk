#include "bindings.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
static int check_rules(WdStore *db,int64_t profile)
{
    WdBindings b={};
    CHECK(wd_bindings(db,&b)==S_OK && !b.count && !b.key_count);
    wd_bindings_free(&b);
    int64_t first=0,second=0,exact=0,key=0;
    WdRule rule={.reaction=WD_RULE_PAUSE,.enabled=true};
    const WCHAR *invalid[]={L"",L"example*.exe",L"folder\\test.exe",L"C:process.exe",L"\\test.exe",
        L"C:\\folder\\..\\test.exe",L"test\n.exe",L"https://site",L"C:\\",L"a.exe ",L"file.exe:part"};
    for (unsigned i=0;i<WD_LEN(invalid);i++) {
        rule.target=invalid[i];
        CHECK(wd_rule_write(db,&rule,&first)==E_INVALIDARG);
    }
    rule.target=L"Игра.exe";
    CHECK(wd_rule_write(db,&rule,&first)==S_OK && first>0);
    rule.reaction=WD_RULE_CONTINUE;
    CHECK(wd_rule_write(db,&rule,&second)==S_OK && second>first);
    rule.target=L"C:\\Игры\\Игра.exe";
    rule.reaction=WD_RULE_MUTE;
    rule.profile=profile;
    CHECK(wd_rule_write(db,&rule,&exact)==S_OK && exact>second);
    CHECK(wd_profile_delete(db,profile)==WD_E_ACTIVE);
    CHECK(wd_bindings(db,&b)==S_OK && b.count==3);
    CHECK(!wd_rule_match(&b,nullptr) && !wd_rule_match(&b,L"D:\\Переигра.exe"));
    const WdRule *match=wd_rule_match(&b,L"d:\\ИГРА.EXE");
    CHECK(match && match->id==first);
    match=wd_rule_match(&b,L"c:\\игры\\игра.EXE");
    CHECK(match && match->id==exact && match->profile==profile);
    wd_bindings_free(&b);
    CHECK(wd_rule_move(db,first,-1)==WD_E_REJECT && wd_rule_move(db,second,-1)==S_OK);
    rule.id=exact;
    rule.enabled=false;
    CHECK(wd_rule_write(db,&rule,&exact)==S_OK);
    CHECK(wd_bindings(db,&b)==S_OK && b.count==3 && b.rules[0].id==second);
    match=wd_rule_match(&b,L"C:\\Игры\\Игра.exe");
    CHECK(match && match->id==second);
    wd_bindings_free(&b);
    CHECK(wd_binding_remove(db,exact,false)==S_OK && wd_binding_remove(db,exact,false)==WD_E_STALE);
    CHECK(wd_binding_remove(db,second,false)==S_OK && wd_binding_remove(db,first,false)==S_OK);

    WdShortcut hot={.action=WD_KEY_PROFILE,.profile=profile};
    const WCHAR *bad[]={L"",L"A",L"Shift+A",L"Ctrl+F12",L"Alt+F4",L"Win+R",L"Ctrl++X",
        L"Ctrl+Alt+",L"Ctrl+Ctrl+X",L"Ctrl+F25",L"Ctrl+F0",L"Ctrl+F01",L"Ctrl+AB"};
    for (unsigned i=0;i<WD_LEN(bad);i++) CHECK(!wd_key_parse(bad[i],&hot));
    CHECK(wd_key_parse(L"sHiFt+ctrl+Alt+f23",&hot));
    WCHAR label[50];
    CHECK(wd_key_format(&hot,label,WD_LEN(label)) && !wcscmp(label,L"Ctrl+Alt+Shift+F23"));
    CHECK(wd_key_write(db,&hot,&key)==S_OK && key>0);
    CHECK(wd_key_write(db,&hot,&key)==WD_E_DUPLICATE && wd_profile_delete(db,profile)==WD_E_ACTIVE);
    hot.id=key;
    hot.profile=0;
    hot.action=WD_KEY_NEXT;
    hot.screen=7;
    CHECK(wd_key_parse(L"Alt+ctrl+n",&hot) && wd_key_write(db,&hot,&key)==S_OK);
    CHECK(wd_bindings(db,&b)==S_OK && b.count==0 && b.key_count==1 && b.keys[0].id==key &&
          b.keys[0].screen==7 && b.keys[0].key=='N' && b.keys[0].mods==(MOD_ALT|MOD_CONTROL));
    wd_bindings_free(&b);
    CHECK(wd_binding_remove(db,key,true)==S_OK && wd_binding_remove(db,key,true)==WD_E_STALE);
    return 0;
}

int wmain(void)
{
    wd_initialize();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    WCHAR dir[WD_PATH],path[WD_PATH];
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr));
    WCHAR name[64];
    swprintf(name,WD_LEN(name),L"db-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(wd_join(dir,WD_PATH,dir,name) && CreateDirectoryW(dir,nullptr));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    WdStore *db=wd_store_open(),*other=wd_store_open();
    CHECK(db && other);
    WdImage pixels={},thumb={};
    WdSource *s=calloc(1,sizeof(*s)),*r=calloc(1,sizeof(*r));
    WdPoster *p=calloc(1,sizeof(*p));
    CHECK(s && p && r && wd_image_new(&pixels,160,90,RGB(227,19,182)));
    CHECK(SUCCEEDED(wd_poster_write(&pixels,p)));
    CHECK(wd_join(s->path,WD_PATH,dir,L"весна 🏔.png"));
    CHECK(SUCCEEDED(wd_image_save(&pixels,s->path)));
    HANDLE file;
    CHECK(wd_source_file(s,&file)==S_OK);
    CloseHandle(file);
    s->width=160;
    s->height=90;
    CHECK(wd_store_add(db,s,p,0)==S_OK && s->id==1);
    CHECK(wd_store_add(other,s,p,0)==WD_E_DUPLICATE && s->id==1);
    CHECK(wd_store_get(other,s->id,r)==S_OK && !wcscmp(r->path,s->path) && !wd_changed(r));
    CHECK(wd_store_poster(db,s->id,&thumb)==S_OK && thumb.w==160 && thumb.h==90);
    CHECK(wd_store_favorite(db,1,true)==S_OK);
    CHECK(wd_store_next(other,1,true)==1);
    CHECK(wd_store_assign(other,L"display-A",(WdAssignment){1,WD_CONTAIN,0x765432})==S_OK);
    CHECK(wd_store_delete(db,1)==WD_E_ACTIVE);
    CHECK(wd_store_assignment(db,L"DISPLAY-a").id==1 && wd_store_assignment(db,L"b").id==0);
    WdSettings options=wd_defaults();
    CHECK(wd_store_prefs(db).gpu==WD_GPU_DISPLAY);
    options.gpu=WD_GPU_SPEED;
    options.sound=true;
    options.volume=73;
    options.speaker=2;
    options.fps=24;
    CHECK(wd_store_settings(db,options)==S_OK);
    options.volume=101;
    CHECK(FAILED(wd_store_settings(other,options)));
    options.volume=0;
    options.gpu=(WdGpuMode)3;
    CHECK(FAILED(wd_store_settings(other,options)));
    options.gpu=WD_GPU_POWER;
    options.fps=11;
    CHECK(FAILED(wd_store_settings(other,options)));
    wd_store_close(other);
    wd_store_close(db);
    db=wd_store_open();
    CHECK(db && wd_store_prefs(db).fps==24 && wd_store_prefs(db).gpu==WD_GPU_SPEED);
    CHECK(wd_store_prefs(db).volume==73 && wd_store_prefs(db).sound && wd_store_prefs(db).speaker==2);
    CHECK(wd_store_assignment(db,L"display-a").matte==0x765432);
    WdCatalog list;
    CHECK(wd_store_catalog(db,&list)==S_OK && list.count==1 && list.items[0].favorite);
    CHECK(!wcscmp(s->path,list.items[0].path));
    wd_catalog_free(&list);
    CHECK(wd_store_assign(db,L"display-A",(WdAssignment){})==S_OK);
    WdPlaylist playlist={.info={.name=L"Весна 🌲",.mode=WD_SHUFFLE,.count=2},
                         .steps={{1,2,60,WD_CONTAIN},{1,45,300,WD_COVER}}};
    CHECK(wd_list_save(db,&playlist)==S_OK && playlist.info.id>0 && playlist.info.revision==1);
    WdLists lists={};
    CHECK(wd_lists(db,&lists)==S_OK && lists.count==1 && lists.items[0].count==2);
    CHECK(!wcscmp(lists.items[0].name,playlist.info.name));
    wd_lists_free(&lists);
    WdPlaylist copy={};
    CHECK(wd_list_load(db,playlist.info.id,&copy)==S_OK && copy.steps[1].seconds==45);
    CHECK(wd_store_delete(db,1)==WD_E_ACTIVE);
    copy.steps[0].asset=9999;
    CHECK(wd_list_save(db,&copy)==WD_E_LIST);
    CHECK(wd_list_load(db,playlist.info.id,&copy)==S_OK && copy.steps[0].asset==1);
    CHECK(wd_list_save(db,&playlist)==S_OK && playlist.info.revision==2);
    CHECK(wd_list_save(db,&copy)==WD_E_STALE && wd_list_delete(db,copy.info.id,1)==WD_E_STALE);
    WdPlayback active={playlist.info.id,2,0,UINT32_MAX,1234567};
    WdOutput outputs[3]={{.key=L"Left"},{.key=L"Right"},{.key=L"Above"}};
    int64_t group=wd_group_id(),profile=0;
    WdBinding pair={.asset={1,WD_CONTAIN,0x3271},.playing=active,.mode=WD_SPAN,.group=group};
    WdBinding rows[3]={pair,pair,{}},loaded[3]={};
    unsigned mask=0;
    CHECK(wd_layout_write(db,outputs,3,rows,7)==S_OK);
    CHECK(wd_layout_read(db,outputs,3,0,loaded,&mask)==S_OK && mask==3);
    CHECK(loaded[1].playing.seed==UINT32_MAX && loaded[0].group==group && loaded[1].mode==WD_SPAN);
    CHECK(wd_profile_save(db,L"Работа",outputs,3,&profile)==S_OK && profile>0);
    int64_t duplicate=0;
    CHECK(wd_profile_save(db,L"РАБОТА",outputs,3,&duplicate)==WD_E_DUPLICATE);
    CHECK(wd_profile_save(db,L" ",outputs,3,&duplicate)==E_INVALIDARG);
    WdProfiles all={};
    CHECK(wd_profiles(db,&all)==S_OK && all.count==1 && all.items[0].screens==3);
    CHECK(all.items[0].id==profile && !wcscmp(all.items[0].name,L"Работа"));
    wd_profiles_free(&all);
    rows[0]=(WdBinding){};
    rows[1].playing.revision=1;
    CHECK(wd_layout_write(db,outputs,3,rows,3)==WD_E_STALE);
    CHECK(wd_store_assignment(db,L"Left").id==1 && wd_list_playing(db,L"left").seed==UINT32_MAX);
    rows[1]=(WdBinding){};
    CHECK(wd_layout_write(db,outputs,3,rows,7)==S_OK);
    CHECK(wd_list_delete(db,playlist.info.id,2)==WD_E_ACTIVE);
    CHECK(wd_layout_read(db,outputs,3,0,loaded,&mask)==S_OK && !mask);
    WdOutput moved[3]={{.key=L"above"},{.key=L"unknown"},{.key=L"LEFT"}};
    CHECK(wd_layout_read(db,moved,3,profile,loaded,&mask)==S_OK && mask==5);
    CHECK(!loaded[0].asset.id && loaded[2].asset.matte==0x3271 && loaded[2].group==group && loaded[2].playing.marker==1234567);
    CHECK(wd_layout_read(db,moved+1,1,profile,loaded,&mask)==WD_E_DISPLAY && mask==0);
    CHECK(check_rules(db,profile)==0);
    CHECK(wd_profile_delete(db,profile)==S_OK && wd_profile_delete(db,profile)==WD_E_STALE);
    CHECK(wd_list_play(db,L"screen",(WdAssignment){1,WD_CONTAIN,0},active)==S_OK);
    CHECK(wd_list_playing(db,L"SCREEN").seed==UINT32_MAX);
    active.position=1;
    CHECK(wd_list_play(db,L"screen",(WdAssignment){1,WD_CONTAIN,1},active)==WD_E_STALE);
    CHECK(wd_list_playing(db,L"screen").position==0 && wd_store_assignment(db,L"screen").matte==0);
    CHECK(wd_list_delete(db,playlist.info.id,2)==WD_E_ACTIVE);
    playlist.info.count=0;
    CHECK(wd_list_save(db,&playlist)==WD_E_ACTIVE);
    CHECK(wd_store_assign(db,L"screen",(WdAssignment){1,WD_COVER,5})==S_OK);
    CHECK(!wd_list_playing(db,L"screen").id);
    CHECK(wd_list_delete(db,playlist.info.id,2)==S_OK);
    CHECK(wd_store_assign(db,L"screen",(WdAssignment){})==S_OK);
    CHECK(wd_store_delete(db,1)==S_OK && !wd_changed(s));
    wd_store_close(db);
    CHECK(DeleteFileW(s->path));
    CHECK(wd_data(path,L"library.db") && DeleteFileW(path));
    CHECK(RemoveDirectoryW(dir));
    wd_image_free(&pixels);
    wd_image_free(&thumb);
    free(s);
    free(r);
    free(p);
    CoUninitialize();
    puts("catalog OK");
    return 0;
}
