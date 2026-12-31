/* SPDX-License-Identifier: GPL-3.0-only
 * What the full firmware may ask the component aedoor. */
#pragma once
/* 1: this program runs from the Door's place for it, beside BlueRetro. 0: the usual two slots, or anything that could not be read. Looked up once */
int aedoor_here(void);
/* Once a second, only where aedoor_here(): is the button down, is the console online? It acts on letting go: 1 = held 5 to 14 s, forget the WiFi now;
 * held 15 s or longer: starts the Door (not while the console is online). Down since the start, or never let go: nothing */
int aedoor_button(int down, int online);
