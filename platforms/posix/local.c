#include "local.h"
#include "options.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef WD_IOS
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define ENVIRONMENT (*_NSGetEnviron())
#else
extern char **environ;
#define ENVIRONMENT environ
#endif

static int command(pid_t *pid,char *const argv[],const posix_spawn_file_actions_t *io)
{
    int error=posix_spawnp(pid,argv[0],io,nullptr,argv,ENVIRONMENT);
#ifdef __APPLE__
    // Finder launches do not normally include Homebrew in PATH.
    const char *prefix[]={"/opt/homebrew/bin","/usr/local/bin","/opt/local/bin"};
    for (unsigned i=0;error==ENOENT && i<sizeof(prefix)/sizeof(*prefix);i++) {
        char file[128];
        if (snprintf(file,sizeof(file),"%s/%s",prefix[i],argv[0])>=(int)sizeof(file)) break;
        error=posix_spawn(pid,file,io,nullptr,argv,ENVIRONMENT);
    }
#endif
    return error;
}

static int launch(pid_t *pid,char *const args[],int fds[2])
{
    posix_spawn_file_actions_t io;
    int error=posix_spawn_file_actions_init(&io);
    if (error) return error;
    if (!(error=posix_spawn_file_actions_addclose(&io,fds[0])) &&
        !(error=posix_spawn_file_actions_adddup2(&io,fds[1],STDOUT_FILENO)) &&
        !(error=posix_spawn_file_actions_addclose(&io,fds[1])) &&
        !(error=posix_spawn_file_actions_addopen(&io,STDIN_FILENO,"/dev/null",O_RDONLY,0)))
        error=command(pid,args,&io);
    posix_spawn_file_actions_destroy(&io);
    return error;
}

WdToolResult wd_tool(char *const args[],unsigned timeout_ms,const atomic_bool *cancel,
                     WdBytes receive,void *context)
{
    if (cancel && atomic_load(cancel)) return WD_TOOL_CANCELLED;
    int fds[2];
    if (pipe(fds)) return WD_TOOL_FAILED;
    pid_t pid=0;
    int error=EIO;
    for (int i=0;i<2;i++) {
        // Keep our endpoints clear of all three standard streams even if
        // the launcher started with closed descriptors.
        if (fds[i]<=STDERR_FILENO) {
            int copy=fcntl(fds[i],F_DUPFD_CLOEXEC,3);
            if (copy<0) goto finish;
            close(fds[i]);
            fds[i]=copy;
        } else if (fcntl(fds[i],F_SETFD,FD_CLOEXEC)<0) goto finish;
    }
    error=launch(&pid,args,fds);
finish:
    close(fds[1]);
    if (error) {
        close(fds[0]);
        return error==ENOENT ? WD_TOOL_MISSING : WD_TOOL_FAILED;
    }
    WdToolResult result=WD_TOOL_OK;
    uint64_t end=wd_now_ms()+timeout_ms;
    bool eof=false,exited=false;
    int status=0;
    while (!eof || !exited) {
        if (cancel && atomic_load(cancel)) { result=WD_TOOL_CANCELLED; break; }
        uint64_t now=wd_now_ms();
        if (now>=end) { result=WD_TOOL_TIMEOUT; break; }
        if (eof) {
            pid_t done=waitpid(pid,&status,WNOHANG);
            if (done==pid) { exited=true; break; }
            if (done<0 && errno!=EINTR) { exited=true; result=WD_TOOL_FAILED; break; }
        }
        struct pollfd fd={.fd=eof ? -1 : fds[0],.events=POLLIN};
        int wait=eof ? 5 : 100;
        int n=poll(&fd,1,now+wait<end ? wait : (int)(end-now));
        if (n<0 && errno==EINTR) continue;
        if (n<0) { result=WD_TOOL_FAILED; break; }
        if (!n) continue;
        unsigned char bytes[16384];
        ssize_t size=read(fds[0],bytes,sizeof(bytes));
        if (size<0 && errno==EINTR) continue;
        if (!size) { eof=true; continue; }
        if (size<0 || (receive && !receive(context,bytes,(size_t)size))) {
            result=WD_TOOL_FAILED;
            break;
        }
        end=wd_now_ms()+timeout_ms;
    }
    close(fds[0]);
    if (!exited) {
        // Only a process created and not yet reaped by this worker is signalled.
        kill(pid,SIGKILL);
        while (waitpid(pid,&status,0)<0 && errno==EINTR) {}
    }
    if (result==WD_TOOL_OK && (!WIFEXITED(status) || WEXITSTATUS(status))) result=WD_TOOL_FAILED;
    return result;
}

#endif

char *wd_child_path(const char *directory,const char *name)
{
    if (!directory || !name) return nullptr;
    size_t n=strlen(directory)+strlen(name)+2;
    char *result=malloc(n);
    if (result) snprintf(result,n,"%s/%s",directory,name);
    return result;
}

static bool ensure_folder(char *path)
{
    struct stat s;
    if (mkdir(path,0700)==0) return true;
    if (errno==EEXIST) return !stat(path,&s) && S_ISDIR(s.st_mode);
    if (errno!=ENOENT) return false;
    char *sep=strrchr(path,'/');
    if (!sep || sep==path) return false;
    *sep=0;
    bool ok=ensure_folder(path);
    *sep='/';
    return ok && (mkdir(path,0700)==0 || (errno==EEXIST && !stat(path,&s) && S_ISDIR(s.st_mode)));
}

char *wd_folder(const char *part)
{
    const char *home=getenv("HOME");
#ifdef __APPLE__
    char *root=home && *home=='/' ? wd_child_path(home,"Library/Application Support/WallpaperDesk") : nullptr;
#else
    const char *data=getenv("XDG_DATA_HOME");
    char *root=data && *data=='/' ? wd_child_path(data,"WallpaperDesk") :
               home && *home=='/' ? wd_child_path(home,".local/share/WallpaperDesk") : nullptr;
#endif
    char *dir=wd_child_path(root,part);
    free(root);
    struct stat info;
    if (!dir || !ensure_folder(dir) || lstat(dir,&info) || !S_ISDIR(info.st_mode) ||
        info.st_uid!=geteuid() || (info.st_mode&0022)) {
        free(dir);
        return nullptr;
    }
    return dir;
}
