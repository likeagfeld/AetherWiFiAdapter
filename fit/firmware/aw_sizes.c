/* SPDX-License-Identifier: GPL-3.0-only
 * Compiled alone by the chip's compiler after the build; `nm -S` on the object gives each structure's size
 * there. Not part of any image. */
#include "aw_shell.h"
#include "aw_share.h"
char size_aw_modem_t[sizeof(aw_modem_t)];
char size_aw_frame_t[sizeof(aw_frame_t)];
char size_aw_door_t[sizeof(aw_door_t)];
char size_aw_call_t[sizeof(aw_call_t)];
char size_aw_side_t[sizeof(aw_side_t)];
char size_aw_wire_t[sizeof(aw_wire_t)];
char size_aw_shell_t[sizeof(aw_shell_t)];
char size_aw_share_t[sizeof(aw_share_t)];
#if CONFIG_AW_MODEM_HELPER /* what a made helper takes (aw_help_make's four pieces) and aw_help's own */
#if CONFIG_AW_MM_KEEP && !defined(AEFW_KEEP)
#define AEFW_KEEP 1   /* this file is compiled outside the component: the option as the component's build file gives it */
#endif
#include "aw_help.h"
char size_aw_help_t[sizeof(aw_help_t)];
char size_aefw_port_t[sizeof(aefw_port_t)];
char size_p2_core_t[sizeof(p2_core_t)];
char size_p2_links_t[sizeof(p2_links_t)];
char size_help_card_list[P2_GAMES_MAX * sizeof(p2_game_t)];
char size_help_peer_table[P2_GL_GAMES * sizeof(p2_gl_game_t)];
char size_help_pick_list[P2_PICKS_ROWS * sizeof(p2_pick_t)];
#endif
