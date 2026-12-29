#include "desktop.h"
#include <stdio.h>
int wmain(int argc, WCHAR **argv)
{
    wd_initialize();
    WdOutput outputs[WD_MAX_OUTPUTS]={};
    int n=wd_outputs(outputs);
    if (n<0 || n>WD_MAX_OUTPUTS) return 2;
    bool covered[WD_MAX_OUTPUTS]={},fullscreen=false;
    wd_visibility(outputs,n,covered,&fullscreen);
    for (int i=0;i<n;i++) {
        WdRect r=outputs[i].bounds;
        printf("output %d (%d,%d) %dx%d stable=%d primary=%d covered=%d\n",
               i+1,r.x,r.y,r.w,r.h,outputs[i].key[0]!=0,outputs[i].primary,covered[i]);
    }
    WdDesktop d;
    bool found=wd_desktop(&d,argc==2 && !wcscmp(argv[1],L"--prepare"));
    RECT rect={};
    GetWindowRect(d.owner,&rect);
    printf("fullscreen=%d shell=(%ld,%ld) %ldx%ld exstyle=%08lx layer=%s\n",
           fullscreen,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,
           (DWORD)GetWindowLongPtrW(d.owner,GWL_EXSTYLE),!found ? "missing" : d.raised ? "raised" : "worker");
    return found ? 0 : 1;
}
