#include "ipc.h"
#include "gpu.h"
#include "child.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

static int usage(int error)
{
    FILE *f=error ? stderr : stdout;
    fputs("WallpaperDesk " WD_VERSION " | Windows\n"
          "  wdctl start | open | safe | status | quit\n"
          "  wdctl add FILE [FILE ...] | list | favorite ID on|off | remove ID\n"
          "  wdctl apply SCREEN ID [cover|contain|stretch|center] [RRGGBB]\n"
          "  wdctl clear SCREEN | cancel SCREEN | next SCREEN\n"
          "  wdctl pause | auto | unload\n"
          "  wdctl gpu [WIDTH HEIGHT] | config gpu display|power|speed\n"
          "  wdctl config fps 15|24|30|60\n"
          "  wdctl config preset balanced|eco|game|custom\n"
          "  wdctl config covered|battery|autostart on|off\n"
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

static const char *policies[]={"display","power","speed"};

static void status(const WdStatus *s)
{
    const char *reasons[]={"running","system","offline","session","unloaded","game",
                           "manual","power","covered","error","starting"};
    const char *modes[]={"auto","pause","unload"};
    const char *presets[]={"balanced","eco","game","custom"};
    printf("{\"version\":\"%s\",\"pid\":%lu,\"mode\":\"%s\",\"safe\":%d,\"locked\":%d,"
           "\"battery\":%d,\"preset\":\"%s\",\"fps\":%d,\"limit\":%d,\"pause_covered\":%d,"
           "\"pause_battery\":%d,\"autostart\":%d,\"gpu\":\"%s\",\"detected\":%d,\"screens\":[",
        WD_VERSION,s->pid,modes[s->manual],s->safe,s->locked,s->battery,
        (unsigned)s->prefs.preset<WD_LEN(presets) ? presets[s->prefs.preset] : "unknown",
        s->prefs.fps,wd_limit(s->prefs),s->prefs.pause_covered,s->prefs.pause_battery,
        s->prefs.autostart,(unsigned)s->prefs.gpu<WD_LEN(policies) ? policies[s->prefs.gpu] : "unknown",s->total);
    for (int i=0;i<s->count;i++) {
        const WdScreen *a=&s->screen[i];
        if (i) putchar(',');
        printf("{\"number\":%d,\"primary\":%d,\"width\":%d,\"height\":%d,\"available\":%d,"
            "\"asset\":%lld,\"pending\":%lld,\"reason\":\"%s\",\"error\":\"0x%08lX\","
            "\"covered\":%d,\"pid\":%lu,\"frames\":%lld,\"requests\":%lld,\"first_us\":%lld,"
            "\"vendor\":%u,\"device\":%u}",
            i+1,a->primary,a->bounds.w,a->bounds.h,a->available,a->asset.id,a->pending,
            reasons[a->reason],(DWORD)a->error,a->covered,a->pid,a->frames,a->requests,a->first_us,a->vendor,a->device);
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
        printf(",\"outputs\":%u,\"nv12\":%d,\"h264_configs\":%u,\"processor\":%d,\"usable\":%d}",
               g->outputs,g->nv12,g->configs,g->processor,g->nv12 && g->configs && g->processor);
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
            printf("{\"id\":%lld,\"duplicate\":%d,\"width\":%d,\"height\":%d}\n",
                   s->id,hr==WD_E_DUPLICATE,s->width,s->height);
        else errors+=error_code(hr);
    }
    CloseHandle(job);
    free(s);
    free(p);
    return errors>0;
}

static int catalog(int argc,WCHAR **args)
{
    WdStore *db=wd_store_open();
    if (!db) return error_code(WD_E_STORE);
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

static int run(int argc,WCHAR **args)
{
    if (argc<2 || !wcscmp(args[1],L"help") || !wcscmp(args[1],L"--help")) return usage(0);
    const WCHAR *op=args[1];
    if (!wcscmp(op,L"gpu")) return adapters(argc,args);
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
        else if (!wcscmp(op,L"quit")) c.op=WD_QUIT;
        else if (!wcscmp(op,L"pause")) { c.op=WD_GLOBAL; c.manual=WD_PAUSE; }
        else if (!wcscmp(op,L"unload")) { c.op=WD_GLOBAL; c.manual=WD_UNLOAD; }
        else if (!wcscmp(op,L"auto")) { c.op=WD_GLOBAL; c.manual=WD_AUTO; }
        else return usage(2);
    } else if (argc==4 && !wcscmp(op,L"config")) {
        HRESULT hr=wd_call((WdCommand){},&s);
        if (FAILED(hr)) return error_code(hr);
        c.op=WD_PREFS;
        c.prefs=s.prefs;
        if (!wcscmp(args[2],L"fps")) {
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
        else if (argc>=4 && argc<=6 && !wcscmp(op,L"apply")) {
            c.op=WD_SET;
            c.asset.id=number(args[3]);
            if (argc>=5) {
                const WCHAR *fits[]={L"cover",L"contain",L"stretch",L"center"};
                int fit=index_of(args[4],fits,WD_LEN(fits));
                if (fit<0) return usage(2);
                c.asset.fit=(WdFit)fit;
            }
            if (argc==6) {
                if (wcslen(args[5])!=6 || wcsspn(args[5],L"0123456789abcdefABCDEF")!=6) return usage(2);
                DWORD color=wcstoul(args[5],nullptr,16);
                c.asset.matte=RGB(color>>16,color>>8,color);
            }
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
