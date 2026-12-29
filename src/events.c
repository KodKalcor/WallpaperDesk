#include "events.h"
#include <wtsapi32.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.ui.viewmanagement.h>

// Ask the OS only when an event-driven list is in use. These calls are not
// made from the video loop. No per-frame polling or persistent WinRT object.
int64_t wd_signin_time(void)
{
    WTSINFOW *info=nullptr;
    DWORD size=0;
    int64_t stamp=0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfo,
            (LPWSTR *)&info,&size)) {
        if (info && size>=sizeof(*info) && info->LogonTime.QuadPart>0) stamp=info->LogonTime.QuadPart;
        WTSFreeMemory(info);
    }
    return stamp;
}

int wd_system_theme(void)
{
    static const WCHAR class_name[]=L"Windows.UI.ViewManagement.UISettings";
    static const GUID settings_id={0x03021be4,0x5254,0x4781,{0x81,0x94,0x51,0x68,0xf7,0xd0,0x6d,0x7b}};
    HRESULT initialized=RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(initialized) && initialized!=RPC_E_CHANGED_MODE) return 0;
    int result=0;
    HSTRING name=nullptr;
    IInspectable *object=nullptr;
    __x_ABI_CWindows_CUI_CViewManagement_CIUISettings3 *settings=nullptr;
    __x_ABI_CWindows_CUI_CColor color={};
    if (SUCCEEDED(WindowsCreateString(class_name,WD_LEN(class_name)-1,&name)) &&
        SUCCEEDED(RoActivateInstance(name,&object)) &&
        SUCCEEDED(IInspectable_QueryInterface(object,&settings_id,(void **)&settings)) &&
        SUCCEEDED(settings->lpVtbl->GetColorValue(settings,UIColorType_Foreground,&color))) {
        // High foreground luminance indicates a dark background.
        result=2*color.R+5*color.G+color.B>1024 ? WD_DARK : WD_LIGHT;
    }
    if (settings) settings->lpVtbl->Release(settings);
    if (object) IInspectable_Release(object);
    if (name) WindowsDeleteString(name);
    if (SUCCEEDED(initialized)) RoUninitialize();
    return result;
}
