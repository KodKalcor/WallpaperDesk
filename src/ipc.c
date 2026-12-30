#include "ipc.h"
#include <stdlib.h>
#include <sddl.h>
#include <aclapi.h>

enum { VERSION=0x5744010e, HEADER=23, FIELDS=44, LABEL_WORDS=32,
       ROW=FIELDS+LABEL_WORDS, REPLY=HEADER+ROW*WD_MAX_OUTPUTS, TIMEOUT=2000 };
typedef uint64_t Word;
typedef enum { CONNECT, READ_REQUEST, WRITE_REPLY, ACK, RESET } Phase;
struct WdServer {
    WdHandler handler;
    HANDLE pipe;
    OVERLAPPED io;
    Phase phase;
    uint64_t timeout;
    DWORD size;
    bool complete;
    Word buffer[REPLY];
};

bool wd_command_valid(const WdCommand *c)
{
    if ((unsigned)c->op>WD_LATER_UPDATE || c->index<0 || c->index>=WD_MAX_OUTPUTS ||
        (unsigned)c->manual>WD_UNLOAD || (unsigned)c->asset.fit>=WD_FIT_COUNT ||
        c->asset.matte>0xffffff || (unsigned)c->prefs.preset>WD_CUSTOM ||
        (unsigned)c->prefs.gpu>WD_GPU_SPEED || c->prefs.volume>100 || c->prefs.speaker>=WD_MAX_OUTPUTS ||
        c->prefs.unload_seconds>WD_UNLOAD_MAX || c->prefs.fade_ms>WD_FADE_MAX ||
        (unsigned)c->prefs.updates>=WD_UPDATE_COUNT) return false;
    if ((c->op==WD_SET || c->op==WD_PLAY_LIST || c->op==WD_PROFILE) && c->asset.id<=0) return false;
    if (c->op==WD_GROUP) {
        if ((unsigned)c->layout>WD_SPAN || !c->members || c->members>=(1u<<WD_MAX_OUTPUTS) ||
            !(c->members&(1u<<c->index)) || c->asset.id<0 || (c->list && !c->asset.id) ||
            (c->layout!=WD_SINGLE && !(c->members&(c->members-1)))) return false;
    } else if (c->layout || c->members || c->list) return false;
    if (c->op==WD_PREFS && !wd_fps_valid(c->prefs.fps)) return false;
    return true;
}

static Word options(WdSettings s)
{
    return (unsigned)s.preset | ((Word)(unsigned)s.fps<<8) | ((Word)s.pause_covered<<16) |
        ((Word)s.pause_battery<<17) | ((Word)s.autostart<<18) | ((Word)s.gpu<<19) | ((Word)s.sound<<21) |
        ((Word)s.volume<<22) | ((Word)s.speaker<<29) | ((Word)s.unload_seconds<<32) |
        ((Word)s.fade_ms<<44) | ((Word)s.updates<<58) | ((Word)s.sync_hidden<<60);
}
static WdSettings settings(Word value)
{
    return (WdSettings){(WdPreset)(value&255),(int)((value>>8)&255),
        (value&0x10000)!=0,(value&0x20000)!=0,(value&0x40000)!=0,(WdGpuMode)((value>>19)&3),
        (value&0x200000)!=0,(unsigned)((value>>22)&127),(unsigned)((value>>29)&7),
        (unsigned)((value>>32)&4095),(unsigned)((value>>44)&16383),(WdUpdateMode)((value>>58)&3),
        ((value>>60)&1)!=0};
}

static bool decode(const Word *w,WdCommand *c)
{
    if (w[0]!=VERSION || w[1]>WD_LATER_UPDATE || w[2]>=WD_MAX_OUTPUTS || w[3]>UINT_MAX ||
        w[4]>INT64_MAX || w[5]>=WD_FIT_COUNT || w[6]>0xffffff || w[8]>WD_UNLOAD)
        return false;
    if (w[9]>WD_SPAN || w[10]>=(1u<<WD_MAX_OUTPUTS) || w[11]>1 || w[7]>>61) return false;
    for (int i=12;i<HEADER;i++) if (w[i]) return false;
    *c=(WdCommand){.op=(WdOperation)w[1],.index=(int)w[2],.topology=(unsigned)w[3],
        .asset={(int64_t)w[4],(WdFit)w[5],(COLORREF)w[6]},.prefs=settings(w[7]),.manual=(WdManual)w[8],
        .layout=(WdLayout)w[9],.members=(unsigned)w[10],.list=w[11]!=0};
    return wd_command_valid(c);
}

static void encode(Word *w,const WdStatus *s)
{
    memset(w,0,REPLY*sizeof(Word));
    w[0]=VERSION;
    w[1]=(DWORD)s->result;
    w[2]=s->manual;
    w[3]=options(s->prefs);
    w[4]=s->pid;
    w[5]=s->topology;
    w[6]=s->count;
    w[7]=s->total;
    w[8]=s->safe;
    w[9]=s->battery;
    w[10]=s->locked;
    w[11]=s->switching;
    w[12]=s->temporary;
    w[13]=s->rule_id;
    w[14]=s->key_conflicts;
    w[15]=s->deferred;
    w[16]=s->update.state;
    w[17]=s->update.portable;
    w[18]=s->update.size;
    w[19]=s->update.checked;
    static_assert(sizeof(s->update.version)==3*sizeof(Word));
    memcpy(w+20,s->update.version,sizeof(s->update.version));
    for (int i=0;i<s->count && i<WD_MAX_OUTPUTS;i++) {
        const WdScreen *a=&s->screen[i];
        Word *row=w+HEADER+i*ROW;
        row[0]=(DWORD)a->bounds.x;
        row[1]=(DWORD)a->bounds.y;
        row[2]=a->bounds.w;
        row[3]=a->bounds.h;
        row[4]=(Word)a->asset.id;
        row[5]=a->asset.fit;
        row[6]=a->asset.matte;
        row[7]=(Word)a->pending;
        row[8]=a->reason;
        row[9]=(DWORD)a->error;
        row[10]=a->pid;
        row[11]=a->frames;
        row[12]=a->requests;
        row[13]=a->first_us;
        row[14]=a->covered;
        row[15]=a->primary;
        row[16]=a->available;
        row[17]=a->vendor;
        row[18]=a->device;
        row[19]=a->playlist;
        row[20]=a->queued_list;
        row[21]=a->position;
        row[22]=a->steps;
        row[23]=a->remaining;
        row[24]=a->ended;
        row[25]=a->sound;
        row[26]=(DWORD)a->sound_error;
        row[27]=a->audio_frames;
        row[28]=a->layout;
        row[29]=a->members;
        row[30]=a->rule;
        row[31]=a->codec;
        row[32]=a->media_ms;
        row[33]=a->start_ms;
        row[34]=a->incoming;
        row[35]=a->incoming_pid;
        row[36]=a->overlap_ms;
        row[37]=a->opacity;
        row[38]=a->gain;
        row[39]=a->incoming_gain;
        row[40]=a->incoming_frames;
        row[41]=a->incoming_audio;
        row[42]=a->incoming_ms;
        row[43]=a->incoming_prepare_ms;
        static_assert(sizeof(a->label)==LABEL_WORDS*sizeof(Word));
        memcpy(row+FIELDS,a->label,sizeof(a->label));
    }
}

static HRESULT unpack(const Word *w,WdStatus *s)
{
    if (w[0]!=VERSION || w[6]>WD_MAX_OUTPUTS || w[2]>WD_UNLOAD || w[7]>INT_MAX ||
        !wd_command_valid(&(WdCommand){.prefs=settings(w[3])}) ||
        w[12]>INT64_MAX || w[13]>INT64_MAX || w[14]>UINT_MAX || w[15]>1 ||
        w[16]>=WD_UP_COUNT || w[17]>1 || w[18]>WD_PACKAGE_MAX)
        return WD_E_OFFLINE;
    if (!s) return (HRESULT)w[1];
    *s=(WdStatus){.result=(HRESULT)w[1],.manual=(WdManual)w[2],.prefs=settings(w[3]),
        .pid=(DWORD)w[4],.topology=(unsigned)w[5],.count=(int)w[6],.total=(int)w[7],
        .safe=w[8]!=0,.battery=w[9]!=0,.locked=w[10]!=0,.switching=(unsigned)w[11],.temporary=w[12],
        .rule_id=w[13],.key_conflicts=(unsigned)w[14],.deferred=w[15]!=0};
    s->update=(WdUpgradeView){.state=(WdUpgradeState)w[16],.portable=w[17]!=0,.size=(unsigned)w[18],
                             .checked=w[19]};
    memcpy(s->update.version,w+20,sizeof(s->update.version));
    s->update.version[WD_VERSION_TEXT-1]=0;
    for (int i=0;i<s->count;i++) {
        WdScreen *a=&s->screen[i];
        const Word *r=w+HEADER+i*ROW;
        if (r[2]>INT_MAX || r[3]>INT_MAX || r[5]>=WD_FIT_COUNT || r[8]>WD_APPLICATION ||
            r[28]>WD_SPAN || r[29]>=(1u<<WD_MAX_OUTPUTS) || r[30]>=WD_RULE_COUNT || r[31]>=WD_CODEC_COUNT ||
            r[34]>INT64_MAX || r[35]>UINT_MAX || r[36]>WD_FADE_MAX || r[37]>255 ||
            r[38]>WD_UNITY || r[39]>WD_UNITY)
            return WD_E_REJECT;
        *a=(WdScreen){.bounds={(int)r[0],(int)r[1],(int)r[2],(int)r[3]},
            .asset={(int64_t)r[4],(WdFit)r[5],(COLORREF)r[6]},.pending=(int64_t)r[7],
            .reason=(WdReason)r[8],.error=(HRESULT)r[9],.pid=(DWORD)r[10],.frames=r[11],
            .requests=r[12],.first_us=r[13],.covered=r[14]!=0,.primary=r[15]!=0,.available=r[16]!=0,
            .vendor=(unsigned)r[17],.device=(unsigned)r[18],.playlist=r[19],.queued_list=r[20],
            .position=(unsigned)r[21],.steps=(unsigned)r[22],.remaining=r[23],.ended=r[24]!=0,
            .sound=(WdSound)r[25],.sound_error=(HRESULT)r[26],.audio_frames=r[27],
            .layout=(WdLayout)r[28],.members=(unsigned)r[29],.rule=(WdReaction)r[30],.codec=(WdCodec)r[31],
            .media_ms=r[32],.start_ms=r[33],.incoming=r[34],.incoming_pid=(DWORD)r[35],
            .overlap_ms=(unsigned)r[36],.opacity=(unsigned)r[37],.gain=(unsigned)r[38],
            .incoming_gain=(unsigned)r[39],.incoming_frames=r[40],.incoming_audio=r[41],.incoming_ms=r[42],
            .incoming_prepare_ms=r[43]};
        memcpy(a->label,r+FIELDS,sizeof(a->label));
        a->label[WD_LEN(a->label)-1]=0;
    }
    return s->result;
}

static bool pipe_name(WCHAR *name)
{
    return wd_instance(name,180,L"\\\\.\\pipe\\",L"commands");
}

static HANDLE local_pipe(void)
{
    WCHAR name[180];
    HANDLE token;
    if (!pipe_name(name) || !OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))
        return INVALID_HANDLE_VALUE;
    DWORD bytes=0;
    GetTokenInformation(token,TokenLogonSid,nullptr,0,&bytes);
    TOKEN_GROUPS *logon=malloc(bytes);
    HANDLE pipe=INVALID_HANDLE_VALUE;
    PACL acl=nullptr;
    SECURITY_DESCRIPTOR desc;
    if (logon && GetTokenInformation(token,TokenLogonSid,logon,bytes,&bytes) && logon->GroupCount==1) {
        EXPLICIT_ACCESSW access={.grfAccessPermissions=GENERIC_READ|GENERIC_WRITE,.grfAccessMode=SET_ACCESS};
        BuildTrusteeWithSidW(&access.Trustee,logon->Groups[0].Sid);
        if (SetEntriesInAclW(1,&access,nullptr,&acl)==ERROR_SUCCESS &&
            InitializeSecurityDescriptor(&desc,SECURITY_DESCRIPTOR_REVISION) &&
            SetSecurityDescriptorDacl(&desc,TRUE,acl,FALSE)) {
            SECURITY_ATTRIBUTES sa={sizeof(sa),&desc,FALSE};
            pipe=CreateNamedPipeW(name,PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_REJECT_REMOTE_CLIENTS|PIPE_WAIT,1,
                REPLY*sizeof(Word),HEADER*sizeof(Word),TIMEOUT,&sa);
        }
    }
    if (acl) LocalFree(acl);
    free(logon);
    CloseHandle(token);
    return pipe;
}

static bool transfer(HANDLE pipe,HANDLE event,void *data,DWORD size,bool write)
{
    OVERLAPPED io={.hEvent=event};
    ResetEvent(event);
    DWORD actual=0;
    BOOL ok=write ? WriteFile(pipe,data,size,&actual,&io) : ReadFile(pipe,data,size,&actual,&io);
    if (!ok && GetLastError()==ERROR_IO_PENDING) {
        if (WaitForSingleObject(event,TIMEOUT)!=WAIT_OBJECT_0) {
            CancelIoEx(pipe,&io);
            GetOverlappedResult(pipe,&io,&actual,TRUE);
            return false;
        }
        ok=GetOverlappedResult(pipe,&io,&actual,FALSE);
    }
    return ok && actual==size;
}

HRESULT wd_call(WdCommand c,WdStatus *reply)
{
    if (!wd_command_valid(&c)) return E_INVALIDARG;
    WCHAR name[180];
    if (!pipe_name(name)) return WD_E_OFFLINE;
    DWORD mode=PIPE_READMODE_MESSAGE;
    HANDLE pipe;
    uint64_t deadline=GetTickCount64()+TIMEOUT;
    for (;;) {
        pipe=CreateFileW(name,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                         FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if (pipe!=INVALID_HANDLE_VALUE) break;
        if (GetLastError()!=ERROR_PIPE_BUSY || GetTickCount64()>=deadline || !WaitNamedPipeW(name,TIMEOUT))
            return WD_E_OFFLINE;
    }
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Word request[HEADER]={VERSION,c.op,c.index,c.topology,c.asset.id,c.asset.fit,c.asset.matte,
                          options(c.prefs),c.manual,c.layout,c.members,c.list};
    Word response[REPLY];
    HRESULT hr=WD_E_TIMEOUT;
    if (event && SetNamedPipeHandleState(pipe,&mode,nullptr,nullptr) &&
        transfer(pipe,event,request,sizeof(request),true) &&
        transfer(pipe,event,response,sizeof(response),false)) hr=unpack(response,reply);
    if (event) CloseHandle(event);
    CloseHandle(pipe);
    return hr;
}

static void issue(WdServer *s,Phase phase)
{
    HANDLE event=s->io.hEvent;
    ResetEvent(event);
    s->io=(OVERLAPPED){.hEvent=event};
    s->phase=phase;
    s->size=0;
    s->complete=false;
    BOOL ok=FALSE;
    if (phase==CONNECT) {
        s->timeout=0;
        DisconnectNamedPipe(s->pipe);
        ok=ConnectNamedPipe(s->pipe,&s->io);
        if (!ok && GetLastError()==ERROR_PIPE_CONNECTED) ok=TRUE;
    } else {
        s->timeout=GetTickCount64()+TIMEOUT;
        if (phase==WRITE_REPLY) ok=WriteFile(s->pipe,s->buffer,sizeof(s->buffer),&s->size,&s->io);
        else ok=ReadFile(s->pipe,s->buffer,phase==ACK ? 1u : HEADER*sizeof(Word),&s->size,&s->io);
    }
    if (!ok && GetLastError()==ERROR_IO_PENDING) return;
    if (!ok) s->phase=RESET;
    s->complete=true;
    SetEvent(event);
}

WdServer *wd_server_open(WdHandler handler)
{
    WdServer *s=calloc(1,sizeof(*s));
    if (!s) return nullptr;
    s->handler=handler;
    s->pipe=local_pipe();
    s->io.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (s->pipe==INVALID_HANDLE_VALUE || !s->io.hEvent) {
        if (s->pipe!=INVALID_HANDLE_VALUE) CloseHandle(s->pipe);
        if (s->io.hEvent) CloseHandle(s->io.hEvent);
        free(s);
        return nullptr;
    }
    issue(s,CONNECT);
    return s;
}

HANDLE wd_server_event(WdServer *s) { return s->io.hEvent; }
uint64_t wd_server_timeout(WdServer *s) { return s->timeout; }

static void cancel(WdServer *s)
{
    if (!s->complete) {
        CancelIoEx(s->pipe,&s->io);
        GetOverlappedResult(s->pipe,&s->io,&s->size,TRUE);
    }
}

void wd_server_pump(WdServer *s)
{
    if (!s->complete && !GetOverlappedResult(s->pipe,&s->io,&s->size,FALSE)) {
        if (GetLastError()==ERROR_IO_INCOMPLETE) {
            if (!s->timeout || GetTickCount64()<s->timeout) return;
            cancel(s);
        }
        s->phase=RESET;
    }
    switch (s->phase) {
    case CONNECT: issue(s,READ_REQUEST); break;
    case READ_REQUEST: {
        WdCommand command;
        WdStatus status={.result=E_INVALIDARG};
        if (s->size==HEADER*sizeof(Word) && decode(s->buffer,&command))
            s->handler(&command,&status);
        encode(s->buffer,&status);
        issue(s,WRITE_REPLY);
        break;
    }
    // A client closes its end once the reply has been consumed.
    case WRITE_REPLY: issue(s,ACK); break;
    default: issue(s,CONNECT); break;
    }
}

void wd_server_close(WdServer *s)
{
    if (!s) return;
    cancel(s);
    DisconnectNamedPipe(s->pipe);
    CloseHandle(s->pipe);
    CloseHandle(s->io.hEvent);
    free(s);
}
