#include "image.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s (win32=%lu)\n",__FILE__,__LINE__,#test,GetLastError()); return 1; } } while (0)
#define OK(call) do { HRESULT hr=(call); if (FAILED(hr)) { fprintf(stderr, "line %d %s: %08lx\n",__LINE__,#call,(DWORD)hr); return 1; } } while (0)
int wmain(void)
{
    wd_initialize();
    OK(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
    WdImage a={}, b={}, c={};
    WdPoster *p=calloc(1,sizeof(*p));
    WdSource *s=calloc(1,sizeof(*s));
    CHECK(s && p && wd_image_new(&a,128,64,RGB(244,63,38)));
    for (int y=0;y<a.h;y++) for (int x=64;x<a.w;x++) a.pixels[a.w*y+x]=0xff153cf8u;
    CHECK(GetFullPathNameW(L"тестовый образец.png",WD_PATH,s->path,nullptr));
    CHECK(GetFileAttributesW(s->path)==INVALID_FILE_ATTRIBUTES);
    OK(wd_image_save(&a,s->path));
    HANDLE file;
    OK(wd_source_file(s,&file));
    CHECK(s->kind==WD_PHOTO && s->stamp.bytes>0);
    OK(wd_image_read(file,s,&b,64,64,WD_CONTAIN,RGB(1,2,3),false));
    WdRect canvas={-64,-96,128,64},left={-64,-96,64,64},right={0,-96,64,64};
    WdImage panel={};
    OK(wd_image_panel(file,s,&panel,canvas,left,WD_COVER,0));
    CHECK(panel.w==64 && panel.h==64);
    for (int i=0;i<64*64;i++) CHECK(panel.pixels[i]==0xfff43f26u);
    wd_image_free(&panel);
    OK(wd_image_panel(file,s,&panel,canvas,right,WD_COVER,0));
    for (int i=0;i<64*64;i++) CHECK(panel.pixels[i]==0xff153cf8u);
    wd_image_free(&panel);
    WdRect wide={-64,-96,512,64};
    OK(wd_image_panel(file,s,&panel,wide,left,WD_CENTER,RGB(3,4,5)));
    for (int i=0;i<64*64;i++) CHECK(panel.pixels[i]==0xff030405u);
    wd_image_free(&panel);
    CloseHandle(file);
    CHECK(s->width==128 && s->height==64);
    CHECK(b.pixels[0]==0xff010203u && b.pixels[64*16]==0xfff43f26u);
    CHECK(b.pixels[64*47+63]==0xff153cf8u && b.pixels[64*48]==0xff010203u);
    OK(wd_poster_write(&a,p));
    OK(wd_poster_read(p->bytes,p->size,&c));
    CHECK(c.w==128 && c.h==64 && GetBValue(c.pixels[0])>230 && GetRValue(c.pixels[127])>230);
    CHECK(!wd_changed(s));
    CHECK(DeleteFileW(s->path) && wd_changed(s));
    printf("WIC roundtrip %u B, monitor count: ",p->size);
    WdOutput displays[WD_MAX_OUTPUTS]={};
    int count=wd_outputs(displays);
    printf("%d (ID length %zu)\n",count,wcslen(displays[0].key));
    wd_image_free(&a);
    wd_image_free(&b);
    wd_image_free(&c);
    free(s);
    free(p);
    CoUninitialize();
    return 0;
}
