/* SPDX-License-Identifier: GPL-3.0-only
 * Where a firmware of ours lies in the flash, told by its project name (saturnet/aether/ae_upd.h says why the name).
 * Only with two slots of ours may the running firmware write "the other slot": beside a single copy that one holds
 * the loader, without which an adapter installed over Bluetooth has no way back. An unknown name writes nothing. */
#ifndef AW_LAYOUT_H
#define AW_LAYOUT_H
#include <string.h>

typedef enum {
    AW_LAY_UNKNOWN = 0,
    AW_LAY_TWO,          /* aether-wifi-adapter: two slots, each update into the other one */
    AW_LAY_ONE,          /* aether-wifi-adapter-one: one copy beside the loader */
    AW_LAY_DOOR          /* aether-wifi-adapter-door: the loader */
} aw_layout_t;

static inline aw_layout_t aw_layout(const char *project)
{
    static const char base[] = "aether-wifi-adapter";

    if (!project || strncmp(project, base, sizeof(base) - 1)) {
        return AW_LAY_UNKNOWN;
    }
    project += sizeof(base) - 1;
    return !*project ? AW_LAY_TWO : !strcmp(project, "-one") ? AW_LAY_ONE : !strcmp(project, "-door") ? AW_LAY_DOOR : AW_LAY_UNKNOWN;
}

#endif
