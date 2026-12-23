/* Included before all else by coopdx's Lua's files (src/pc/lua/smlua*.c, n64/Makefile): their functions that the game
 * calls are named so here, as the game's own by those names (n64/src/lua_calls.c) call them only when there's Lua. And
 * what Lua calls of the game's that's otherwise for it here. */
#pragma once
#include "n64gen/lua_event_names.h"
/* (GCC merges the strings of a file that has a function with this, whatever its options say: n64/Makefile's for these) */
#include "macros.h"
#undef OPTIMIZE_O3
#define OPTIMIZE_O3
#define smlua_init n64smlua_init
#define smlua_shutdown n64smlua_shutdown
#define smlua_call_action_hook n64smlua_call_action_hook
#define smlua_call_behavior_hook n64smlua_call_behavior_hook
#define smlua_call_hook n64smlua_call_hook
#define smlua_cobject_invalidate n64smlua_cobject_invalidate
#define smlua_free n64smlua_free
#define smlua_get_action_interaction_type n64smlua_get_action_interaction_type
#define smlua_get_any_integer_mod_variable n64smlua_get_any_integer_mod_variable
#define smlua_get_behavior_command n64smlua_get_behavior_command
#define smlua_get_behavior_name_from_id n64smlua_get_behavior_name_from_id
#define smlua_get_function_mod_variable n64smlua_get_function_mod_variable
#define smlua_get_integer_mod_variable n64smlua_get_integer_mod_variable
#define smlua_get_original_behavior_from_id n64smlua_get_original_behavior_from_id
#define smlua_get_vec3f_for_play_sound n64smlua_get_vec3f_for_play_sound
#define smlua_logline n64smlua_logline
#define smlua_mod_error n64smlua_mod_error
#define smlua_mod_warning n64smlua_mod_warning
#define smlua_override_behavior n64smlua_override_behavior
#define smlua_pcall n64smlua_pcall
#define smlua_push_object n64smlua_push_object
#define network_send_lua_sync_table_request n64network_send_lua_sync_table_request
#define network_send_lua_sync_table_fields n64network_send_lua_sync_table_fields
#define network_lua_sync_table_behind n64network_lua_sync_table_behind
#define network_send_lua_sync_table_again n64network_send_lua_sync_table_again
#define network_receive_lua_sync_table_request n64network_receive_lua_sync_table_request
#define network_receive_lua_sync_table n64network_receive_lua_sync_table
#define network_receive_lua_custom n64network_receive_lua_custom
#define network_receive_lua_custom_bytestring n64network_receive_lua_custom_bytestring
#define save_file_set_flags n64_lua_save_file_set_flags
