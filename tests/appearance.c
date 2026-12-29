// Run with dbus-run-session. The test service uses its own well-known name,
// independent of the user's desktop settings and of any real portal.
#include "appearance.h"
#include <dbus/dbus.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"portal:%d: %s\n",__LINE__,#condition); return 1; } } while (0)
#define INTERFACE "org.freedesktop.portal.Settings"
#define OBJECT "/org/freedesktop/portal/desktop"
#define SECTION "org.freedesktop.appearance"
#define KEY "color-scheme"

static int monitor(int link)
{
    char byte;
    CHECK(read(link,&byte,1)==1);
    bool dark=false;
    int fd=wd_appearance_open(&dark);
    CHECK(fd>=0 && dark);
    struct pollfd work={fd,POLLIN,0};
    for (int i=0;i<3;i++) {
        CHECK(write(link,"N",1)==1);
        bool desired=i==1;
        for (int round=0;round<8 && dark!=desired;round++) {
            CHECK(poll(&work,1,1000)==1 && (work.revents&POLLIN));
            CHECK(wd_appearance_read(&dark));
        }
        CHECK(dark==desired);
    }
    wd_appearance_close();
    CHECK(write(link,"Q",1)==1);
    return 0;
}

static bool append(DBusMessage *m,dbus_uint32_t scheme,bool legacy)
{
    DBusMessageIter args,first,second;
    dbus_message_iter_init_append(m,&args);
    if (!dbus_message_iter_open_container(&args,DBUS_TYPE_VARIANT,legacy ? "v" : "u",&first)) return false;
    if (legacy && !dbus_message_iter_open_container(&first,DBUS_TYPE_VARIANT,"u",&second)) return false;
    return dbus_message_iter_append_basic(legacy ? &second : &first,DBUS_TYPE_UINT32,&scheme) &&
        (!legacy || dbus_message_iter_close_container(&first,&second)) &&
        dbus_message_iter_close_container(&args,&first);
}

static bool transmit(DBusConnection *bus,DBusMessage *message)
{
    bool sent=dbus_connection_send(bus,message,nullptr);
    dbus_message_unref(message);
    dbus_connection_flush(bus);
    return sent;
}

static int exercise(bool legacy)
{
    int pair[2];
    CHECK(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    pid_t child=fork();
    CHECK(child>=0);
    if (!child) {
        alarm(7);
        close(pair[0]);
        _exit(monitor(pair[1]));
    }
    close(pair[1]);
    DBusConnection *bus=dbus_bus_get_private(DBUS_BUS_SESSION,nullptr);
    CHECK(bus);
    CHECK(dbus_bus_request_name(bus,WD_PORTAL_NAME,DBUS_NAME_FLAG_DO_NOT_QUEUE,nullptr)==DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    CHECK(write(pair[0],"G",1)==1);
    bool retry=false;
    for (;;) {
        DBusMessage *m=dbus_connection_pop_message(bus);
        if (!m) {
            CHECK(dbus_connection_read_write(bus,500));
            continue;
        }
        if (!dbus_message_is_method_call(m,INTERFACE,retry ? "Read" : "ReadOne")) {
            dbus_message_unref(m);
            continue;
        }
        const char *section,*key;
        CHECK(dbus_message_get_args(m,nullptr,DBUS_TYPE_STRING,&section,DBUS_TYPE_STRING,&key,DBUS_TYPE_INVALID));
        CHECK(!strcmp(section,SECTION) && !strcmp(key,KEY));
        if (legacy && !retry) {
            CHECK(transmit(bus,dbus_message_new_error(m,DBUS_ERROR_UNKNOWN_METHOD,"Legacy settings service")));
            dbus_message_unref(m);
            retry=true;
            continue;
        }
        DBusMessage *answer=dbus_message_new_method_return(m);
        dbus_message_unref(m);
        CHECK(answer && append(answer,1,legacy) && transmit(bus,answer));
        break;
    }
    char byte;
    const unsigned schemes[]={2,1,99};
    for (unsigned i=0;i<3;i++) {
        CHECK(read(pair[0],&byte,1)==1 && byte=='N');
        DBusMessage *m=dbus_message_new_signal(OBJECT,INTERFACE,"SettingChanged");
        const char *section=SECTION,*key=KEY;
        CHECK(m && dbus_message_append_args(m,DBUS_TYPE_STRING,&section,DBUS_TYPE_STRING,&key,DBUS_TYPE_INVALID));
        CHECK(append(m,schemes[i],false) && transmit(bus,m));
    }
    CHECK(read(pair[0],&byte,1)==1 && byte=='Q');
    close(pair[0]);
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
    int status;
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    return 0;
}

int main(void)
{
    alarm(16);
    CHECK(!exercise(false));
    CHECK(!exercise(true));
    puts("Settings portal ReadOne, Read, color-scheme and unknown preference OK");
    return 0;
}
