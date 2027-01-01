#include "ipc.h"
#include "bindings.h"
#include "gpu.h"
#include "child.h"
#include "transfer.h"
#include "scale_job.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

static int usage(int error)
{
    FILE *f=error ? stderr : stdout;
    fputs("WallpaperDesk " WD_VERSION " | Windows " WD_ARCH "\n"
          "  wdctl start | open | safe | status | quit\n"
          "  wdctl add FILE [FILE ...] | list | favorite ID on|off | remove ID\n"
          "  wdctl upscale ID 2x|720|1080|1440|2160 [soft|balanced|sharp [OUTPUT.mp4]]\n"
          "  wdctl apply SCREEN ID [cover|contain|stretch|center] [RRGGBB]\n"
          "  wdctl clear SCREEN | cancel SCREEN | next SCREEN | previous SCREEN\n"
          "  wdctl group single|duplicate|span 1,2|all [ID [FIT [RRGGBB]] | playlist ID]\n"
          "  wdctl profile list | save NAME | apply ID | delete ID\n"
          "  wdctl rule list | delete ID | enable ID | disable ID | up ID | down ID\n"
          "  wdctl rule add|edit [ID] EXE default|continue|pause|unload|mute [PROFILE]\n"
          "  wdctl key list | delete ID\n"
          "  wdctl key add|edit [ID] CHORD toggle|pause|auto|unload|open|status|mute|quieter|louder\n"
          "  wdctl key add|edit [ID] CHORD next|previous [SCREEN] | profile ID\n"
          "  wdctl playlist list | create NAME [loop|shuffle|once|daily|signin|theme] | show ID\n"
          "  wdctl playlist import NAME FILE.wdlist | export ID FILE.wdlist\n"
          "  wdctl playlist rename ID NAME | mode ID MODE | delete ID\n"
          "  wdctl playlist add ID ASSET [SECONDS [FIT [HH:MM]]]\n"
          "  wdctl playlist edit ID POSITION SECONDS [FIT [HH:MM]]\n"
          "  wdctl playlist move ID FROM TO | remove ID POSITION\n"
          "  wdctl playlist restore ID POSITION\n"
          "  wdctl playlist play SCREEN ID | stop SCREEN\n"
          "  wdctl pause | auto | unload\n"
          "  wdctl gpu [WIDTH HEIGHT] | config gpu display|power|speed\n"
          "  wdctl config fps 15|24|30|60\n"
          "  wdctl config preset balanced|eco|game|custom\n"
          "  wdctl config covered|battery|autostart|sound on|off\n"
          "  wdctl config unload_after 1..3600|never\n"
          "  wdctl config fade_ms 0..10000 | config updates ask|auto|manual\n"
          "  wdctl config sync_hidden on|off\n"
          "  wdctl check-updates\n"
          "  wdctl config volume 0..100 | config speaker SCREEN | mute on|off\n"
          "Screen numbers begin at 1. Add and list also work while the app is closed.\n",f);
    return error;
}

static int error_code(HRESULT code)
{
    if (SUCCEEDED(code)) return 0;
    fprintf(stderr,"{\"error\":\"0x%08lX\"}\n",(DWORD)code);
    return 1;
}

static void string(const WCHAR *text)
{
    putchar('"');
    for (const WCHAR *p=text;*p;p++) {
        if (*p>=32 && *p<=126 && *p!=L'"' && *p!=L'\\') putchar(*p);
        else printf("\\u%04x",(unsigned)*p);
    }
    putchar('"');
}

static const WCHAR *reactions[]={L"default",L"continue",L"pause",L"unload",L"mute"};
static const char *policies[]={"display","power","speed"};

static void status(const WdStatus *s)
{
    const char *reasons[]={"running","system","offline","session","unloaded","game",
                           "manual","power","covered","error","starting","application"};
    const char *codecs[]={"","h264","hevc","vp9","av1"};
    static_assert(WD_LEN(codecs)==WD_CODEC_COUNT);
    const char *layouts[]={"single","duplicate","span"};
    const char *audio[]={"off","opening","playing","no_track","error"};
    const char *modes[]={"auto","pause","unload"};
    const char *updates[]={"ask","auto","manual"};
    const char *upgrade[]={"idle","checking","current","available","downloading","ready",
        "installing","network","untrusted","storage","not_available","failed","done"};
    static_assert(WD_LEN(upgrade)==WD_UP_COUNT);
    const char *presets[]={"balanced","eco","game","custom"};
    printf("{\"version\":\"%s\",\"pid\":%lu,\"mode\":\"%s\",\"safe\":%d,\"locked\":%d,"
           "\"battery\":%d,\"preset\":\"%s\",\"fps\":%d,\"limit\":%d,\"pause_covered\":%d,"
           "\"pause_battery\":%d,\"unload_seconds\":%u,\"autostart\":%d,\"gpu\":\"%s\",\"detected\":%d,"
           "\"fade_ms\":%u,\"updates\":\"%s\",\"sync_hidden\":%d,"
           "\"update_state\":\"%s\",\"update_version\":\"%s\",\"update_bytes\":%u,"
           "\"sound\":%d,\"volume\":%u,\"speaker\":%u,\"switching\":%u,\"temporary_profile\":%lld,"
           "\"rule_id\":%lld,\"key_conflicts\":%u,\"deferred\":%d,\"screens\":[",
        WD_VERSION,s->pid,modes[s->manual],s->safe,s->locked,s->battery,
        (unsigned)s->prefs.preset<WD_LEN(presets) ? presets[s->prefs.preset] : "unknown",
        s->prefs.fps,wd_limit(s->prefs),s->prefs.pause_covered,s->prefs.pause_battery,s->prefs.unload_seconds,
        s->prefs.autostart,(unsigned)s->prefs.gpu<WD_LEN(policies) ? policies[s->prefs.gpu] : "unknown",s->total,
        s->prefs.fade_ms,updates[s->prefs.updates],s->prefs.sync_hidden,
        upgrade[s->update.state],s->update.version,s->update.size,
        s->prefs.sound,s->prefs.volume,s->prefs.speaker+1,s->switching,s->temporary,
        s->rule_id,s->key_conflicts,s->deferred);
    for (int i=0;i<s->count;i++) {
        const WdScreen *a=&s->screen[i];
        if (i) putchar(',');
        printf("{\"number\":%d,\"primary\":%d,\"width\":%d,\"height\":%d,\"available\":%d,"
            "\"asset\":%lld,\"pending\":%lld,\"reason\":\"%s\",\"error\":\"0x%08lX\","
            "\"covered\":%d,\"pid\":%lu,\"frames\":%lld,\"requests\":%lld,\"first_us\":%lld,"
            "\"media_ms\":%llu,\"start_ms\":%llu,"
            "\"vendor\":%u,\"device\":%u,\"codec\":\"%s\",\"playlist\":%lld,\"queued_list\":%lld,"
            "\"position\":%u,\"steps\":%u,\"remaining_ms\":%llu,\"ended\":%d,"
            "\"audio\":\"%s\",\"audio_frames\":%llu,\"audio_error\":\"0x%08lX\","
            "\"incoming\":%lld,\"incoming_pid\":%lu,\"overlap_ms\":%u,\"opacity\":%u,"
            "\"gain\":%u,\"incoming_gain\":%u,\"incoming_frames\":%llu,\"incoming_audio\":%llu,"
            "\"incoming_ms\":%llu,\"incoming_prepare_ms\":%llu,"
            "\"x\":%d,\"y\":%d,\"layout\":\"%s\",\"members\":%u,\"rule\":",
            i+1,a->primary,a->bounds.w,a->bounds.h,a->available,a->asset.id,a->pending,
            reasons[a->reason],(DWORD)a->error,a->covered,a->pid,a->frames,a->requests,a->first_us,
            (unsigned long long)a->media_ms,(unsigned long long)a->start_ms,a->vendor,a->device,
            codecs[a->codec],a->playlist,a->queued_list,a->position,a->steps,a->remaining,a->ended,
            (unsigned)a->sound<WD_LEN(audio) ? audio[a->sound] : "error",
            (unsigned long long)a->audio_frames,(DWORD)a->sound_error,
            a->incoming,a->incoming_pid,a->overlap_ms,a->opacity,a->gain,a->incoming_gain,
            (unsigned long long)a->incoming_frames,(unsigned long long)a->incoming_audio,
            (unsigned long long)a->incoming_ms,(unsigned long long)a->incoming_prepare_ms,
            a->bounds.x,a->bounds.y,layouts[a->layout],a->members);
        string(reactions[a->rule]);
        putchar('}');
    }
    puts("]}");
}

static int index_of(const WCHAR *text,const WCHAR *const *items,int count)
{
    for (int i=0;i<count;i++) if (!_wcsicmp(text,items[i])) return i;
    return -1;
}

static bool parse_bool(const WCHAR *text,bool *value)
{
    *value=!_wcsicmp(text,L"on");
    return *value || !_wcsicmp(text,L"off");
}

static int64_t number(const WCHAR *text)
{
    WCHAR *end;
    errno=0;
    int64_t n=wcstoll(text,&end,10);
    return !errno && !*end && n>0 ? n : -1;
}

static int adapters(int argc,WCHAR **args)
{
    if (argc!=2 && argc!=4) return usage(2);
    int64_t w=argc==2 ? 1920 : number(args[2]),h=argc==2 ? 1080 : number(args[3]);
    if (w<2 || h<2 || (w|h)&1 || w>4096 || h>4096 || w*h>4096*2160) return usage(2);
    WdGpuInfo info[32];
    int count=wd_gpu_inspect(info,WD_LEN(info),(UINT)w,(UINT)h);
    printf("{\"width\":%lld,\"height\":%lld,\"adapters\":[",w,h);
    for (int i=0;i<count;i++) {
        const WdGpuInfo *g=&info[i];
        if (i) putchar(',');
        printf("{\"vendor\":%u,\"device\":%u,\"name\":",g->vendor,g->device);
        string(g->name);
        printf(",\"outputs\":%u,\"nv12\":%d,\"h264_configs\":%u,\"hevc_configs\":%u,"
               "\"vp9_configs\":%u,\"av1_configs\":%u,\"processor\":%d,\"usable\":%d}",
               g->outputs,g->nv12[WD_H264],g->configs[WD_H264],g->configs[WD_HEVC],
               g->configs[WD_VP9],g->configs[WD_AV1],g->processor,g->processor && g->configs[WD_H264]);
    }
    puts("]}");
    return 0;
}

static int add(WdStore *db,int argc,WCHAR **argv)
{
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    HANDLE job=wd_job();
    int errors=0;
    if (!job || !s || !p) return error_code(E_OUTOFMEMORY);
    for (int i=2;i<argc;i++) {
        *s=(WdSource){};
        DWORD n=GetFullPathNameW(argv[i],WD_PATH,s->path,nullptr);
        HRESULT hr=n && n<WD_PATH ? wd_probe_source(job,s,p,nullptr) : WD_E_MOVED;
        if (SUCCEEDED(hr)) hr=wd_store_add(db,s,p,0);
        if (SUCCEEDED(hr) || hr==WD_E_DUPLICATE)
            printf("{\"id\":%lld,\"duplicate\":%d,\"width\":%d,\"height\":%d,"
                   "\"fps1000\":%d,\"duration_ms\":%lld}\n",
                   s->id,hr==WD_E_DUPLICATE,s->width,s->height,s->fps1000,s->duration/WD_MS_100NS);
        else errors+=error_code(hr);
    }
    CloseHandle(job);
    free(s);
    free(p);
    return errors>0;
}

static int catalog(int argc,WCHAR **args)
{
    HRESULT database;
    WdStore *db=wd_store_open_result(&database);
    if (!db) return error_code(database);
    int rc=0;
    if (argc==2 && !wcscmp(args[1],L"list")) {
        WdCatalog list={};
        HRESULT hr=wd_store_catalog(db,&list);
        if (FAILED(hr)) rc=error_code(hr);
        else {
            putchar('[');
            for (int i=0;i<list.count;i++) {
                WdItem *v=&list.items[i];
                if (i) putchar(',');
                printf("{\"id\":%lld,\"kind\":\"%s\",\"favorite\":%d,\"name\":",
                       v->id,v->kind==WD_VIDEO ? "video" : "photo",v->favorite);
                string(wd_basename(v->path));
                if (v->original>0) printf(",\"original\":%lld",v->original);
                putchar('}');
            }
            puts("]");
        }
        wd_catalog_free(&list);
    } else if (argc>=3 && !wcscmp(args[1],L"add")) rc=add(db,argc,args);
    else if (argc==3 && !wcscmp(args[1],L"remove") && number(args[2])>0)
        rc=error_code(wd_store_delete(db,number(args[2])));
    else if (argc==4 && !wcscmp(args[1],L"favorite") && number(args[2])>0) {
        bool enabled;
        if (!parse_bool(args[3],&enabled)) rc=usage(2);
        else rc=error_code(wd_store_favorite(db,number(args[2]),enabled));
    } else rc=usage(2);
    wd_store_close(db);
    if (!rc && wcscmp(args[1],L"list")) wd_call((WdCommand){.op=WD_REFRESH},nullptr);
    return rc;
}

static const WCHAR *orders[]={L"loop",L"shuffle",L"once",L"daily",L"signin",L"theme"};

static bool set_order(WdListInfo *info,const WCHAR *text)
{
    int m=index_of(text,orders,WD_LEN(orders));
    if (m<0) return false;
    info->mode=m<WD_ORDER_COUNT ? (WdOrder)m : WD_LOOP;
    info->trigger=m<WD_ORDER_COUNT ? WD_TIMED : (WdTrigger)(m-WD_ORDER_COUNT+1);
    return true;
}
static const WCHAR *fits[]={L"cover",L"contain",L"stretch",L"center"};

static void print_info(const WdListInfo *info)
{
    printf("\"id\":%lld,\"name\":",info->id);
    string(info->name);
    printf(",\"revision\":%lld,\"mode\":",info->revision);
    string(orders[info->trigger ? WD_ORDER_COUNT+info->trigger-1 : info->mode]);
    printf(",\"count\":%u",info->count);
}

static bool minute_of(const WCHAR *text,unsigned *minute)
{
    if (wcslen(text)!=5 || text[2]!=L':' || wcsspn(text,L"0123456789")!=2 ||
        wcsspn(text+3,L"0123456789")!=2) return false;
    unsigned h=wcstoul(text,nullptr,10),m=wcstoul(text+3,nullptr,10);
    if (h>23 || m>59) return false;
    *minute=h*60+m;
    return true;
}

static int playlist(WdStore *db,int argc,WCHAR **args)
{
    const WCHAR *op=args[2];
    WdPlaylist list={};
    WdListInfo *info=&list.info;
    if (argc==3 && !wcscmp(op,L"list")) {
        WdLists all={};
        HRESULT hr=wd_lists(db,&all);
        if (FAILED(hr)) return error_code(hr);
        putchar('[');
        for (unsigned i=0;i<all.count;i++) {
            if (i) putchar(',');
            putchar('{'); print_info(&all.items[i]); putchar('}');
        }
        puts("]");
        wd_lists_free(&all);
        return 0;
    }
    if (argc<4) return usage(2);
    if (argc==5 && !wcscmp(op,L"import")) {
        HRESULT hr=wd_list_import(db,args[4],args[3],&list,nullptr);
        if (FAILED(hr)) return error_code(hr);
        putchar('{'); print_info(info); puts("}");
        wd_call((WdCommand){.op=WD_REFRESH},nullptr);
        return 0;
    }
    bool create=!wcscmp(op,L"create");
    if (create) {
        if (argc>5 || !wd_copy(info->name,WD_SET_NAME,args[3])) return usage(2);
        if (argc==5) {
            if (!set_order(info,args[4])) return usage(2);
        }
    } else {
        int64_t id=number(args[3]);
        if (id<=0) return usage(2);
        HRESULT hr=wd_list_load(db,id,&list);
        if (FAILED(hr)) return error_code(hr);
        if (argc==5 && !wcscmp(op,L"export"))
            return error_code(wd_list_export(db,args[4],&list));
        if (argc==4 && !wcscmp(op,L"show")) {
            putchar('{'); print_info(info); printf(",\"steps\":[");
            for (unsigned i=0;i<info->count;i++) {
                WdStep *v=&list.steps[i];
                if (i) putchar(',');
                printf("{\"position\":%u,\"asset\":%lld,\"seconds\":%u,\"at\":\"%02u:%02u\",\"fit\":",
                       i+1,v->asset,v->seconds,v->minute/60,v->minute%60);
                string(fits[v->fit]);
                putchar('}');
            }
            puts("]}");
            return 0;
        }
        if (argc==4 && !wcscmp(op,L"delete")) {
            hr=wd_list_delete(db,id,info->revision);
            if (SUCCEEDED(hr)) wd_call((WdCommand){.op=WD_REFRESH},nullptr);
            return error_code(hr);
        }
        if (argc<5) return usage(2);
        int64_t n=number(args[4]);
        if (!wcscmp(op,L"restore") && argc==5 && n>0 && n<=info->count) {
            int64_t original=0;
            hr=wd_store_original(db,list.steps[n-1].asset,&original);
            if (SUCCEEDED(hr)) hr=wd_list_restore(db,&list,(unsigned)n-1,original);
            if (FAILED(hr)) return error_code(hr);
            info->revision++;
            putchar('{'); print_info(info); printf(",\"asset\":%lld}\n",original);
            wd_call((WdCommand){.op=WD_REFRESH},nullptr);
            return 0;
        }
        if (!wcscmp(op,L"rename") && argc==5) {
            if (!wd_copy(info->name,WD_SET_NAME,args[4])) return usage(2);
        } else if (!wcscmp(op,L"mode") && argc==5) {
            if (!set_order(info,args[4])) return usage(2);
        } else if ((!wcscmp(op,L"add") || !wcscmp(op,L"edit")) && argc<=8 && n>0) {
            WdStep *v;
            if (!wcscmp(op,L"add")) {
                if (info->count>=WD_STEPS) return error_code(WD_E_LIST);
                v=&list.steps[info->count];
                v->asset=n;
                v->minute=(info->count*60)%1440;
                info->count++;
            } else {
                if (n>info->count || argc<6) return usage(2);
                v=&list.steps[n-1];
            }
            if (argc>=6) {
                int64_t seconds=!wcscmp(args[5],L"0") ? 0 : number(args[5]);
                if (seconds<0 || seconds>86400) return usage(2);
                v->seconds=(unsigned)seconds;
            }
            if (argc>=7) {
                int fit=index_of(args[6],fits,WD_FIT_COUNT);
                if (fit<0) return usage(2);
                v->fit=(WdFit)fit;
            }
            if (argc==8 && !minute_of(args[7],&v->minute)) return usage(2);
        } else if (!wcscmp(op,L"remove") && argc==5 && n>0 && n<=info->count) {
            memmove(&list.steps[n-1],&list.steps[n],(info->count-n)*sizeof(WdStep));
            info->count--;
        } else if (!wcscmp(op,L"move") && argc==6 && n>0 && n<=info->count) {
            int64_t dest=number(args[5]);
            if (dest<=0 || dest>info->count) return usage(2);
            WdStep v=list.steps[n-1];
            if (dest>n) memmove(&list.steps[n-1],&list.steps[n],(dest-n)*sizeof(v));
            if (dest<n) memmove(&list.steps[dest],&list.steps[dest-1],(n-dest)*sizeof(v));
            list.steps[dest-1]=v;
        } else return usage(2);
    }
    HRESULT hr=wd_list_save(db,&list);
    if (FAILED(hr)) return error_code(hr);
    putchar('{'); print_info(info); puts("}");
    wd_call((WdCommand){.op=WD_REFRESH},nullptr);
    return 0;
}

static int playlist_command(int argc,WCHAR **args)
{
    if (argc<3) return usage(2);
    bool play=!wcscmp(args[2],L"play");
    if (play || !wcscmp(args[2],L"stop")) {
        if (argc!=(play ? 5 : 4)) return usage(2);
        int64_t screen=number(args[3]),id=play ? number(args[4]) : 0;
        if (screen<1 || screen>WD_MAX_OUTPUTS || id<0) return usage(2);
        WdStatus response;
        WdCommand c={.op=play ? WD_PLAY_LIST : WD_STOP_LIST,.index=(int)screen-1,.asset={.id=id}};
        HRESULT hr=wd_call(c,&response);
        if (FAILED(hr)) return error_code(hr);
        status(&response);
        return 0;
    }
    HRESULT database;
    WdStore *db=wd_store_open_result(&database);
    if (!db) return error_code(database);
    int rc=playlist(db,argc,args);
    wd_store_close(db);
    return rc;
}

static bool parse_assignment(int count,WCHAR **args,WdAssignment *asset)
{
    if (count<1 || count>3 || (asset->id=number(args[0]))<=0) return false;
    if (count>=2) {
        int f=index_of(args[1],fits,WD_LEN(fits));
        if (f<0) return false;
        asset->fit=(WdFit)f;
    }
    if (count==3) {
        if (wcslen(args[2])!=6 || wcsspn(args[2],L"0123456789abcdefABCDEF")!=6) return false;
        DWORD color=wcstoul(args[2],nullptr,16);
        asset->matte=RGB(color>>16,color>>8,color);
    }
    return true;
}

static int group_command(int argc,WCHAR **args)
{
    const WCHAR *modes[]={L"single",L"duplicate",L"span"};
    if (argc<4) return usage(2);
    int layout=index_of(args[2],modes,WD_LEN(modes));
    if (layout<0) return usage(2);
    WdCommand c={.op=WD_GROUP,.layout=(WdLayout)layout};
    bool all=!wcscmp(args[3],L"all");
    if (!all) {
        const WCHAR *p=args[3];
        while (*p) {
            if (*p<L'1' || *p>L'0'+WD_MAX_OUTPUTS) return usage(2);
            int i=*p++-L'1';
            if (!c.members) c.index=i;
            if (c.members&(1u<<i)) return usage(2);
            c.members|=1u<<i;
            if (*p && (*p++!=L',' || !*p)) return usage(2);
        }
        if (!c.members) return usage(2);
    }
    if (argc==6 && !wcscmp(args[4],L"playlist")) {
        c.list=true;
        if ((c.asset.id=number(args[5]))<=0) return usage(2);
    } else if (argc>4 && !parse_assignment(argc-4,args+4,&c.asset)) return usage(2);
    WdStatus s;
    HRESULT hr=wd_call((WdCommand){},&s);
    if (FAILED(hr)) return error_code(hr);
    if (all) c.members=(1u<<s.count)-1;
    c.topology=s.topology;
    if (!wd_command_valid(&c)) return usage(2);
    hr=wd_call(c,&s);
    if (FAILED(hr)) return error_code(hr);
    status(&s);
    return 0;
}

static int profile_command(int argc,WCHAR **args)
{
    if (argc<3 || argc>4) return usage(2);
    bool save=!wcscmp(args[2],L"save"),list=!wcscmp(args[2],L"list");
    bool apply=!wcscmp(args[2],L"apply"),remove=!wcscmp(args[2],L"delete");
    if (!(save || list || apply || remove) || argc!=(list ? 3 : 4)) return usage(2);
    int64_t id=0;
    if ((remove || apply) && (id=number(args[3]))<=0) return usage(2);
    WdStatus s;
    if (apply) {
        HRESULT hr=wd_call((WdCommand){.op=WD_PROFILE,.asset={.id=id}},&s);
        if (FAILED(hr)) return error_code(hr);
        status(&s);
        return 0;
    }
    HRESULT database;
    WdStore *db=wd_store_open_result(&database);
    if (!db) return error_code(database);
    HRESULT hr=S_OK;
    if (save) {
        if (SUCCEEDED(wd_call((WdCommand){},&s))) {
            if (s.switching || s.temporary) hr=WD_E_BUSY;
            for (int i=0;i<s.count;i++) if (s.screen[i].pending) hr=WD_E_BUSY;
        }
        WdOutput outputs[WD_MAX_OUTPUTS]={};
        int count=wd_outputs(outputs);
        if (SUCCEEDED(hr)) hr=wd_profile_save(db,args[3],outputs,count>WD_MAX_OUTPUTS ? WD_MAX_OUTPUTS : count,&id);
        if (SUCCEEDED(hr)) printf("{\"id\":%lld}\n",id);
    } else if (remove) {
        hr=wd_profile_delete(db,id);
        if (SUCCEEDED(hr)) puts("{\"ok\":true}");
    } else {
        WdProfiles all={};
        hr=wd_profiles(db,&all);
        if (SUCCEEDED(hr)) {
            putchar('[');
            for (unsigned i=0;i<all.count;i++) {
                WdProfile *p=&all.items[i];
                printf("%s{\"id\":%lld,\"name\":",i ? "," : "",p->id);
                string(p->name);
                printf(",\"screens\":%u}",p->screens);
            }
            puts("]");
        }
        wd_profiles_free(&all);
    }
    wd_store_close(db);
    return error_code(hr);
}

static int binding_command(int argc,WCHAR **args,bool keys)
{
    if (argc<3) return usage(2);
    const WCHAR *commands[]={L"list",L"add",L"edit",L"delete",L"enable",L"disable",L"up",L"down"};
    const WCHAR *actions[]={L"toggle",L"pause",L"auto",L"unload",L"next",L"previous",L"mute",
                            L"quieter",L"louder",L"profile",L"open",L"status"};
    int op=index_of(args[2],commands,WD_LEN(commands));
    if (op<0 || (keys && op>3)) return usage(2);
    bool write=op==1 || op==2;
    int pos=op==1 ? 3 : 4;
    if (write ? argc<pos+2 || argc>pos+3 : argc!=(op ? 4 : 3)) return usage(2);
    int64_t id=op>1 ? number(args[3]) : 0;
    if (id<0) return usage(2);
    WdRule rule={.id=id,.enabled=true};
    WdShortcut key={.id=id};
    if (write) {
        int64_t n=argc==pos+3 ? number(args[pos+2]) : 0;
        if (n<0) return usage(2);
        if (keys) {
            key.action=(WdKeyAction)index_of(args[pos+1],actions,WD_LEN(actions));
            if (key.action==WD_KEY_PROFILE) key.profile=n;
            else if (key.action==WD_KEY_NEXT || key.action==WD_KEY_PREVIOUS) {
                if (n>WD_MAX_OUTPUTS) return usage(2);
                key.screen=n ? (unsigned)n-1 : 0;
            } else if (n) return usage(2);
            if (!wd_key_parse(args[pos],&key)) return usage(2);
        } else {
            rule.target=args[pos];
            rule.reaction=(WdReaction)index_of(args[pos+1],reactions,WD_RULE_COUNT);
            if ((unsigned)rule.reaction>=WD_RULE_COUNT) return usage(2);
            rule.profile=n;
        }
    }
    HRESULT database;
    WdStore *db=wd_store_open_result(&database);
    if (!db) return error_code(database);
    WdBindings b={};
    WdStatus state={};
    HRESULT hr=wd_bindings(db,&b);
    if (FAILED(hr)) { wd_store_close(db); return error_code(hr); }
    const WdRule *old=nullptr;
    for (unsigned i=0;i<b.count;i++) if (b.rules[i].id==id) old=&b.rules[i];
    if (!op) {
        bool online=SUCCEEDED(wd_call((WdCommand){},&state));
        putchar('[');
        for (unsigned i=0;i<(keys ? b.key_count : b.count);i++) {
            if (i) putchar(',');
            if (keys) {
                const WdShortcut *k=&b.keys[i];
                WCHAR text[48]={};
                wd_key_format(k,text,WD_LEN(text));
                printf("{\"id\":%lld,\"keys\":",k->id);
                string(text);
                printf(",\"action\":");
                string(actions[k->action]);
                printf(",\"screen\":%u,\"profile\":%lld,\"conflict\":%s}",k->screen+1,k->profile,
                       !online ? "null" : state.key_conflicts&(1u<<i) ? "true" : "false");
            } else {
                const WdRule *r=&b.rules[i];
                printf("{\"id\":%lld,\"target\":",r->id);
                string(r->target);
                printf(",\"action\":");
                string(reactions[r->reaction]);
                printf(",\"profile\":%lld,\"enabled\":%s,\"active\":%s}",r->profile,
                       r->enabled ? "true" : "false",state.rule_id==r->id ? "true" : "false");
            }
        }
        puts("]");
    } else if (write) {
        if (!keys && old) rule.enabled=old->enabled;
        hr=keys ? wd_key_write(db,&key,&id) : wd_rule_write(db,&rule,&id);
    } else if (op==3) hr=wd_binding_remove(db,id,keys);
    else if (!old) hr=WD_E_STALE;
    else if (op==4 || op==5) {
        rule=*old;
        rule.enabled=op==4;
        hr=wd_rule_write(db,&rule,&id);
    } else hr=wd_rule_move(db,id,op==6 ? -1 : 1);
    wd_bindings_free(&b);
    wd_store_close(db);
    if (op && SUCCEEDED(hr)) {
        HRESULT refreshed=wd_call((WdCommand){.op=WD_BINDINGS},&state);
        printf("{\"id\":%lld,\"reloaded\":%s,\"key_conflicts\":%u}\n",id,
               SUCCEEDED(refreshed) ? "true" : "false",state.key_conflicts);
    }
    return error_code(hr);
}

// Console cancellation can run on a different thread at process shutdown.
// The storage remains valid for the entire lifetime of this command.
static WdScaleWork encoding;

static BOOL WINAPI cancel_scale(DWORD event)
{
    if (event!=CTRL_C_EVENT && event!=CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&encoding.cancel,1);
    return TRUE;
}

static int upscale(int argc,WCHAR **args)
{
    if (argc<4 || argc>6) return usage(2);
    const WCHAR *targets[]={L"2x",L"720",L"1080",L"1440",L"2160"};
    const WCHAR *profiles[]={L"soft",L"balanced",L"sharp"};
    int scale=index_of(args[3],targets,WD_LEN(targets));
    int profile=argc>=5 ? index_of(args[4],profiles,WD_LEN(profiles)) : WD_DETAIL_BALANCED;
    if (scale<0 || profile<0 || number(args[2])<=0) return usage(2);
    HRESULT hr;
    WdStore *db=wd_store_open_result(&hr);
    if (!db) return error_code(hr);
    WdScaleWork *job=&encoding;
    job->target=(WdScaleTarget)scale;
    job->detail=(WdDetail)profile;
    job->source=number(args[2]);
    if (argc==6 && (!*args[5] || !wd_copy(job->destination,WD_PATH,args[5]))) hr=E_INVALIDARG;
    else {
        SetConsoleCtrlHandler(cancel_scale,TRUE);
        hr=wd_scale_run(job,db);
        SetConsoleCtrlHandler(cancel_scale,FALSE);
    }
    if (SUCCEEDED(hr)) {
        printf("{\"id\":%lld,\"source\":%lld,\"width\":%d,\"height\":%d,\"frames\":%ld,"
               "\"cached\":%d,\"path\":",job->output,job->source,job->width,job->height,job->frames,job->cached);
        string(job->destination);
        puts("}");
        wd_call((WdCommand){.op=WD_REFRESH},nullptr);
    }
    wd_store_close(db);
    return error_code(hr);
}

static int run(int argc,WCHAR **args)
{
    if (argc<2 || !wcscmp(args[1],L"help") || !wcscmp(args[1],L"--help")) return usage(0);
    const WCHAR *op=args[1];
    if (!wcscmp(op,L"gpu")) return adapters(argc,args);
    if (!wcscmp(op,L"upscale")) return upscale(argc,args);
    if (!wcscmp(op,L"rule")) return binding_command(argc,args,false);
    if (!wcscmp(op,L"key")) return binding_command(argc,args,true);
    if (!wcscmp(op,L"group")) return group_command(argc,args);
    if (!wcscmp(op,L"profile")) return profile_command(argc,args);
    if (!wcscmp(op,L"playlist")) return playlist_command(argc,args);
    if (argc==2 && !wcscmp(op,L"--remove-startup"))
        return wd_autostart_enabled() && !wd_autostart(false);
    if (!wcscmp(op,L"add") || !wcscmp(op,L"list") || !wcscmp(op,L"remove") || !wcscmp(op,L"favorite"))
        return catalog(argc,args);
    WdStatus s;
    WdCommand c={};
    if (argc==2 && (!wcscmp(op,L"start") || !wcscmp(op,L"open") || !wcscmp(op,L"safe"))) {
        HANDLE process;
        const WCHAR *flag=!wcscmp(op,L"start") ? L"--tray" : !wcscmp(op,L"safe") ? L"--safe" : L"";
        if (!wd_spawn(L"WallpaperDesk.exe",flag,nullptr,nullptr,0,&process)) return error_code(WD_E_CRASH);
        CloseHandle(process);
        for (int i=0;i<80;i++) {
            if (SUCCEEDED(wd_call(c,&s))) { status(&s); return 0; }
            Sleep(25);
        }
        return error_code(WD_E_TIMEOUT);
    }
    if (argc==2) {
        if (!wcscmp(op,L"status")) c.op=WD_STATUS;
        else if (!wcscmp(op,L"check-updates")) c.op=WD_CHECK_UPDATES;
        else if (!wcscmp(op,L"quit")) c.op=WD_QUIT;
        else if (!wcscmp(op,L"pause")) { c.op=WD_GLOBAL; c.manual=WD_PAUSE; }
        else if (!wcscmp(op,L"unload")) { c.op=WD_GLOBAL; c.manual=WD_UNLOAD; }
        else if (!wcscmp(op,L"auto")) { c.op=WD_GLOBAL; c.manual=WD_AUTO; }
        else return usage(2);
    } else if (argc==3 && !wcscmp(op,L"mute")) {
        bool mute;
        if (!parse_bool(args[2],&mute)) return usage(2);
        HRESULT hr=wd_call((WdCommand){},&s);
        if (FAILED(hr)) return error_code(hr);
        c.op=WD_PREFS;
        c.prefs=s.prefs;
        c.prefs.sound=!mute;
    } else if (argc==4 && !wcscmp(op,L"config")) {
        HRESULT hr=wd_call((WdCommand){},&s);
        if (FAILED(hr)) return error_code(hr);
        c.op=WD_PREFS;
        c.prefs=s.prefs;
        if (!wcscmp(args[2],L"volume")) {
            int64_t n=!wcscmp(args[3],L"0") ? 0 : number(args[3]);
            if (n<0 || n>100) return usage(2);
            c.prefs.volume=(unsigned)n;
        } else if (!wcscmp(args[2],L"speaker")) {
            int64_t n=number(args[3]);
            if (n<1 || n>s.count) return usage(2);
            c.prefs.speaker=(unsigned)n-1;
        } else if (!wcscmp(args[2],L"unload_after")) {
            int64_t n=!wcscmp(args[3],L"never") ? 0 : number(args[3]);
            if (n<0 || n>WD_UNLOAD_MAX) return usage(2);
            c.prefs.unload_seconds=(unsigned)n;
        } else if (!wcscmp(args[2],L"fade_ms")) {
            int64_t n=!wcscmp(args[3],L"0") ? 0 : number(args[3]);
            if (n<0 || n>WD_FADE_MAX) return usage(2);
            c.prefs.fade_ms=(unsigned)n;
        } else if (!wcscmp(args[2],L"updates")) {
            const WCHAR *modes[]={L"ask",L"auto",L"manual"};
            int mode=index_of(args[3],modes,WD_LEN(modes));
            if (mode<0) return usage(2);
            c.prefs.updates=(WdUpdateMode)mode;
        } else if (!wcscmp(args[2],L"fps")) {
            int64_t n=number(args[3]);
            if (n>60 || !wd_fps_valid((int)n)) return usage(2);
            c.prefs.fps=(int)n;
        } else if (!wcscmp(args[2],L"gpu")) {
            const WCHAR *names[]={L"display",L"power",L"speed"};
            int policy=index_of(args[3],names,WD_LEN(names));
            if (policy<0) return usage(2);
            c.prefs.gpu=(WdGpuMode)policy;
        } else if (!wcscmp(args[2],L"preset")) {
            const WCHAR *presets[]={L"balanced",L"eco",L"game",L"custom"};
            int p=index_of(args[3],presets,WD_LEN(presets));
            if (p<0) return usage(2);
            c.prefs.preset=(WdPreset)p;
        } else {
            bool value;
            if (!parse_bool(args[3],&value)) return usage(2);
            if (!wcscmp(args[2],L"covered")) c.prefs.pause_covered=value;
            else if (!wcscmp(args[2],L"sync_hidden")) c.prefs.sync_hidden=value;
            else if (!wcscmp(args[2],L"sound")) c.prefs.sound=value;
            else if (!wcscmp(args[2],L"battery")) c.prefs.pause_battery=value;
            else if (!wcscmp(args[2],L"autostart")) c.prefs.autostart=value;
            else return usage(2);
        }
    } else {
        int64_t screen=number(args[2]);
        if (screen<1 || screen>WD_MAX_OUTPUTS) return usage(2);
        c.index=(int)screen-1;
        if (argc==3 && !wcscmp(op,L"clear")) c.op=WD_CLEAR;
        else if (argc==3 && !wcscmp(op,L"cancel")) c.op=WD_CANCEL;
        else if (argc==3 && !wcscmp(op,L"next")) c.op=WD_NEXT;
        else if (argc==3 && !wcscmp(op,L"previous")) c.op=WD_PREVIOUS;
        else if (argc>=4 && argc<=6 && !wcscmp(op,L"apply")) {
            c.op=WD_SET;
            if (!parse_assignment(argc-3,args+3,&c.asset)) return usage(2);
        } else return usage(2);
    }
    if (!wd_command_valid(&c)) return usage(2);
    HRESULT hr=wd_call(c,&s);
    if (FAILED(hr)) return error_code(hr);
    status(&s);
    return 0;
}

int wmain(int argc,WCHAR **args)
{
    wd_initialize();
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    int rc=run(argc,args);
    if (SUCCEEDED(hr)) CoUninitialize();
    return rc;
}
