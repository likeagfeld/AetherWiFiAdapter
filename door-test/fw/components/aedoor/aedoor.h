/* SPDX-License-Identifier: GPL-3.0-only
 * What the full firmware may ask the component aedoor. */
#pragma once
/* 1: this program runs from the Door's place for it, beside BlueRetro. 0: the usual two slots, or anything that could not be read. Looked up once */
int aedoor_here(void);
/* Once a second, only where aedoor_here(): is the button down, is the console online? It acts on letting go: 1 = held 5 to 14 s, forget the WiFi now;
 * held 15 s or longer: starts the Door (not while the console is online). Down since the start, or never let go: nothing */
int aedoor_button(int down, int online);
/* The Saturn's own way back to the original BlueRetro (AT%B). Only for commands from the controller port: never for anything that came over the network.
 * 1. aedoor_back_check() returns at once; a task of its own reads the whole original and checks its SHA-256. 0: begun, or already done
 * 2. aedoor_back_state() says how far that is. Any task, never waits
 * 3. aedoor_back() writes, only after AEDOOR_BACK_READY and never while the Saturn is online. 0: say OK and restart at once, BlueRetro starts. Else say
 *    ERROR: this firmware stays. It waits for flash writes: from a task that may do that, not from the port's core */
enum { AEDOOR_BACK_NONE, AEDOOR_BACK_CHECKING, AEDOOR_BACK_READY, AEDOOR_BACK_BAD };
int aedoor_back_check(void);
int aedoor_back_state(void);
int aedoor_back(void);
