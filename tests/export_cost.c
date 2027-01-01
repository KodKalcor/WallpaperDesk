// Diagnostic wrapper for tools/measure-upscale.ps1 only.
// Keep the original wdctl reply, then print the cost of the whole job,
// including the short-lived DeskVideo child. No polling of either process.
#include "win.h"
#include <stdio.h>

static bool token(const WCHAR *s)
{
    size_t n=wcslen(s);
    return n && n<=20 && wcsspn(s,L"0123456789abcdefghijklmnopqrstuvwxyz")==n;
}

int wmain(int argc,WCHAR **argv)
{
    WCHAR count[2];
    if (argc!=5 || GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)<=1 ||
        GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",count,WD_LEN(count))!=1 || count[0]!=L'1' ||
        !token(argv[2]) || !token(argv[3]) || !token(argv[4])) return 2;
    const WCHAR *name=wcsrchr(argv[1],L'\\');
    if (!name || _wcsicmp(name+1,L"wdctl.exe")) return 2;
    WCHAR command[128];
    swprintf(command,WD_LEN(command),L"wdctl.exe upscale %ls %ls %ls",argv[2],argv[3],argv[4]);
    HANDLE job=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job) return 3;
    int result=3;
    if (!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) goto done;
    STARTUPINFOW startup={.cb=sizeof(startup),.dwFlags=STARTF_USESTDHANDLES,
        .hStdInput=GetStdHandle(STD_INPUT_HANDLE),.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE),
        .hStdError=GetStdHandle(STD_ERROR_HANDLE)};
    PROCESS_INFORMATION process={};
    LARGE_INTEGER hz,first,last;
    QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&first);
    // Start suspended so that even a short-lived first decoder belongs
    // to the job. A detached console avoids charging conhost to the export.
    result=4;
    if (!CreateProcessW(argv[1],command,nullptr,nullptr,TRUE,DETACHED_PROCESS|CREATE_SUSPENDED,
                        nullptr,nullptr,&startup,&process)) goto done;
    if (!AssignProcessToJobObject(job,process.hProcess) || ResumeThread(process.hThread)==(DWORD)-1) {
        TerminateProcess(process.hProcess,ERROR_CANCELLED);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        result=5;
        goto done;
    }
    CloseHandle(process.hThread);
    DWORD state=WaitForSingleObject(process.hProcess,INFINITE);
    QueryPerformanceCounter(&last);
    DWORD code;
    bool exited=GetExitCodeProcess(process.hProcess,&code);
    CloseHandle(process.hProcess);
    result=6;
    if (state!=WAIT_OBJECT_0 || !exited || code) goto done;
    result=7;
    JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION info={};
    if (!QueryInformationJobObject(job,JobObjectBasicAndIoAccountingInformation,&info,sizeof(info),nullptr) ||
        !QueryInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits),nullptr)) goto done;
    printf("{\"ms\":%.3f,\"user_ms\":%.3f,\"kernel_ms\":%.3f,\"peak_bytes\":%llu,"
           "\"processes\":%lu,\"read_bytes\":%llu,\"write_bytes\":%llu}\n",
           (last.QuadPart-first.QuadPart)*1000.0/hz.QuadPart,info.BasicInfo.TotalUserTime.QuadPart/10000.,
           info.BasicInfo.TotalKernelTime.QuadPart/10000.,(unsigned long long)limits.PeakJobMemoryUsed,
           info.BasicInfo.TotalProcesses,info.IoInfo.ReadTransferCount,info.IoInfo.WriteTransferCount);
    result=0;
done:
    CloseHandle(job);
    return result;
}
