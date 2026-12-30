#pragma once
#ifdef WD_DBUS
#include <dbus/dbus.h>

#define WD_BUS_API(F) F(dbus_bus_get_private) F(dbus_bus_add_match) \
    F(dbus_connection_set_exit_on_disconnect) F(dbus_connection_get_unix_fd) \
    F(dbus_connection_read_write) F(dbus_connection_pop_message) \
    F(dbus_connection_send_with_reply_and_block) F(dbus_connection_close) F(dbus_connection_unref) \
    F(dbus_message_new_method_call) F(dbus_message_append_args) F(dbus_message_unref) \
    F(dbus_message_iter_init) F(dbus_message_iter_get_arg_type) F(dbus_message_iter_get_basic) \
    F(dbus_message_iter_next) F(dbus_message_iter_recurse) F(dbus_message_is_signal) \
    F(dbus_message_has_path) F(dbus_message_has_sender) F(dbus_error_free) F(dbus_error_has_name) \
    F(dbus_bus_request_name) F(dbus_bus_remove_match) F(dbus_connection_send) \
    F(dbus_message_get_sender) F(dbus_message_get_args) F(dbus_message_is_method_call) \
    F(dbus_message_get_type) F(dbus_message_new_method_return) F(dbus_message_new_signal) \
    F(dbus_message_new_error) F(dbus_message_get_no_reply) F(dbus_message_set_no_reply) \
    F(dbus_connection_get_outgoing_size)

#define MEMBER(fn) typeof(&fn) fn;
typedef struct { WD_BUS_API(MEMBER) } WdBusApi;
#undef MEMBER

extern WdBusApi wd_bus;
bool wd_bus_load(void);
#endif
