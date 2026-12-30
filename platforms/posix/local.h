#pragma once
#include <stdatomic.h>
#include <stddef.h>

typedef bool (*WdBytes)(void *context,const void *bytes,size_t size);

typedef enum { WD_TOOL_OK, WD_TOOL_MISSING, WD_TOOL_FAILED, WD_TOOL_TIMEOUT, WD_TOOL_CANCELLED } WdToolResult;
#ifndef WD_IOS
// stdout is consumed on the caller's worker. No shell, no user input on stdin.
// The child cannot outlive a cancellation or a failed consumer.
WdToolResult wd_tool(char *const args[],unsigned timeout_ms,const atomic_bool *cancel,
                     WdBytes receive,void *context);
#endif
char *wd_folder(const char *part);
char *wd_child_path(const char *directory,const char *name);
