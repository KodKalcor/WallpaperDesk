#pragma once
#include "update.h"
#include "local.h"

typedef enum {
    WD_RELEASE_IDLE, WD_RELEASE_CURRENT, WD_RELEASE_OFFER, WD_RELEASE_READY, WD_RELEASE_VERIFIED,
    WD_RELEASE_OFFLINE, WD_RELEASE_UNAVAILABLE, WD_RELEASE_INVALID, WD_RELEASE_STORAGE,
    WD_RELEASE_MISMATCH, WD_RELEASE_CANCELLED
} WdReleaseState;

typedef enum { WD_RELEASE_CHECK, WD_RELEASE_GET, WD_RELEASE_VERIFY } WdReleaseAction;

typedef struct {
    WdPackage package;
    char *path;
    WdReleaseState state;
    atomic_uint received;
    atomic_bool cancel;
} WdRelease;

// The UI owns job between operations. While a worker is running it only
// reads received and sets cancel. Never construct a path from an HTTP name.
const char *wd_release_target(void);
int wd_release_cli(void);
void wd_release_run(WdRelease *job,WdReleaseAction action);
void wd_release_clear(WdRelease *job,bool discard);
const char *wd_release_message(WdReleaseState state);
bool wd_release_due(WdUpdateMode mode,int64_t checked,int64_t now);

// Platform hooks. Fetch returns one response and never follows a redirect by
// itself. A redirect is revalidated by the common client before the next hop.
enum { WD_LOCATION_LIMIT=4096 };
bool wd_release_redirect(const char *url,bool catalog);
bool wd_net_open(void);
int wd_net_fetch(const char *url,char location[WD_LOCATION_LIMIT],unsigned limit,
                 const atomic_bool *cancel,WdBytes receive,void *context);
bool wd_net_signature(const unsigned char *data,size_t size,
                      const unsigned char signature[WD_SIGNATURE_BYTES]);
bool wd_net_digest(int fd,const atomic_bool *cancel,unsigned char result[WD_DIGEST_BYTES]);
