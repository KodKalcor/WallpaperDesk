#include "session.h"
#include <string.h>
#ifdef WD_DBUS
#include "shared.h"

WdBusApi wd_bus;

bool wd_bus_load(void)
{
    static bool loaded;
    if (loaded) return true;
    void *lib=wd_shared("libdbus-1.so.3");
    if (!lib) lib=wd_shared("libdbus-1.so");
    if (!lib) return false;
#define LOAD(fn) do { \
    void *sym=dlsym(lib,#fn); \
    static_assert(sizeof(sym)==sizeof(wd_bus.fn)); \
    if (!sym) return false; \
    memcpy(&wd_bus.fn,&sym,sizeof(sym)); \
} while (0);
    WD_BUS_API(LOAD)
    loaded=true;
    return true;
}
#endif
