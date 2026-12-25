SATURNET 0.7 for the store-bought BlueRetro Saturn adapter - TEST 1
Copyright (C) 2026 shurBAYO (Los SaturninoS). License: GPL-3.0-only (see the end).
Modified by the Aether project, 2026-12-24: wording only
Untested on real BlueRetro hardware: this is the first try.

Two parts. Steps 1-5 check that the board boots, gets on wifi and that the two
signals coming from the saturn (TH and TR) arrive where we expect. Step 6 is a
game, Dragon's Dream. Only go to step 6 if step 5 went well.

USE IT AT YOUR OWN RISK. This version has only been run in an emulator.

1) BACK UP your original firmware first (adapter out of the saturn):
   esptool --chip esp32 read_flash 0 0x400000 blueretro_backup.bin
   To go back: esptool --chip esp32 write_flash 0 blueretro_backup.bin

2) FLASH:
   esptool --chip esp32 write_flash 0 saturnet_07_blueretro_test1.bin

3) WIFI: open a serial monitor at 115200. Join the wifi network SATURNET
   (password: saturnet) from your phone, open http://192.168.4.1 and pick your
   wifi (2.4 GHz only). The log is in spanish; you want to see WiFi=OK.

4) BEFORE PLUGGING IT INTO THE SATURN:
   - disconnect the wire from the CP2102N TX to the esp32 RX (GPIO3).
     GPIO3 is an output now, two outputs on one line can damage the chip.
   - disconnect any power wire (5V or 3.3V) from the CP2102N. The saturn powers it.
   - leave only GND and the wire from the esp32 TX (GPIO1) to the CP2102N RX.

5) With the saturn OFF, plug the adapter into controller port 2, pad in port 1.
   Turn the saturn on and stay in the system menu for about 30 seconds.
   Look for this part of the log:   cable TH=... TR=...
   We expect both numbers to keep going up. Copy the log and send it over.

If they stay at 0, stop here: the pins are different on your board.

6) DRAGON'S DREAM (only if TH and TR go up)
   It talks to a server, so you can test it alone. You need your own copy.
   This is a patch, there is no game in this package.

   Your track 1 must be this one (GS-7114, the version with english text):
     size 22765008 bytes   md5 46d5f7728c21685b000c6a7e5dd4d8cc
   If yours is different, the patcher refuses and writes nothing.

   a. Patch track 1 with any BPS patcher, or with python:
      python apply_patch.py "track1.bin" dragons_dream_track1.bps "track1_new.bin"
      Result: md5 c65ab47e2e6b4be9edbc1ca3c703d17b
   b. On a COPY of the game folder, put the new file in place of track 1, with
      the same name. The cue and tracks 2 and 3 stay as they are.
   c. Wait for WiFi=OK in the log, then start the game. Pad in port 1.
   d. OPTIONS > Access Point > FENICS-ROAD 2 > first city in the list. B to go back.
   e. GAME START > first time playing: Yes.
      ID: 3 letters and 5 numbers, make one up. Password: make one up too, do not
      use a real one. The server creates the account the first time.
      Typing with the pad: Z opens and closes the keyboard, C types the letter,
      START accepts. To change page go up to the "Page" row, then left/right.
      The numbers are on page 4.
   f. Make your character, Register, Agree, Yes. It should dial by itself.
      In the log: CONNECT, and modem=<good>/<bad> with the bad ones at 0.
      On screen: "Character registered".

   Send the whole log, whether it works or not.

LICENSE
   SATURNET is free software under the GNU GPL version 3 only: use it, change it,
   build it, share it, but share your source too, under the same license. There is
   NO WARRANTY. Full text in the file LICENSE, source code in the folder "source"
   (the define PLACA_BLUERETRO builds this version, arduino-esp32 4.0.0).
   Also inside: QR code generator by Project Nayuki (MIT), menu texts from SAROO
   Link by hudson brendon / 99retro (GPL-3.0-only), Espressif's arduino-esp32
   (LGPL-2.1) and ESP-IDF (Apache-2.0).
   The game is not covered: it belongs to its owners and is not included.

CREDITS
   Hudson Brendon (99retro): SATURNET is built on his SAROO Link: the wifi menu and the esp32 idea.
   eaudunord: NetBand Tunnel, and his matchmaking server, used with his permission.
   Los SaturninoS: my group, saturn translations into spanish, and half of who i am.
   shumania.ddns.net: the Dragon's Dream server.
