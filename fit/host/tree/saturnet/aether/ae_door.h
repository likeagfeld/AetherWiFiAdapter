/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the two lines exchanged with the helper's WiFi door before the console's bytes
 * (docs/HELPER-SIDE.md section 3, wire version 1). Plain C, tested on the PC. */
#ifndef AE_DOOR_H
#define AE_DOOR_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* "AWA 1 <firmware> <id> [<token>]\n". firmware and id must be non-empty words without blanks (blanks and
 * control characters in firmware become '_'); token may be NULL or empty. Returns the length, -1 if it cannot be built. */
int ae_door_hello(char *out, size_t cap, const char *firmware, const char *id, const char *token);

enum { AE_DOOR_OK = 0, AE_DOOR_NO = 1, AE_DOOR_BAD = 2 };
/* line: the door's answer without its line end. OK: "AWH 1 <helper version> OK". NO: "AWH 1 <version> NO <reason>"
 * (reason copied, e.g. "token"). BAD: anything else, another wire version included. version/reason may be NULL. */
int ae_door_answer(const char *line, char *version, size_t vcap, char *reason, size_t rcap);

/* "host" or "host:port" from the adapter's settings; port_default when none is given. 0 = ok. */
int ae_door_address(const char *setting, const char *port_setting, char *host, size_t hcap, unsigned *port, unsigned port_default);

#ifdef __cplusplus
}
#endif
#endif
