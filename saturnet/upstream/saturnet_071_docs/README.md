# SATURNET 0.7.1

Modified by the Aether project, 2026-12-24: wording only

**English:** play Sega Saturn NetLink games online with an ESP32 on controller port 2, no modem and no PC. Work in progress: tested in an emulator, only partly on real hardware. No games here, only patches for your own copy. `saturnet_071/` is the ESP32 firmware (define `PLACA_BLUERETRO` for the store-bought BlueRetro adapter), `parches/` has the game side in C for the SH-2, `emulador/` the test setup. Code and comments are in Spanish. GPL-3.0-only.

Juegos online de Sega Saturn con un ESP32 en el puerto 2 de mandos. En pruebas, sin garantía.

- `saturnet_071/`: firmware del ESP32 (Arduino-ESP32 4.0.0). Para un adaptador BlueRetro de tienda, activar `PLACA_BLUERETRO`.
  Registro por WiFi: `http://saturnet.local/log`.
- `parches/`: código que hace que los juegos usen el puerto 2. Hace falta sh-elf-gcc y tu propia copia del juego.
- `menu_saroo/`, `ss-agent/`, `reconstruir_menu.sh`: menú para el SAROO.
- `emulador/`: pruebas sin consola.

Las rutas de algunos guiones son las del ordenador donde se hicieron: hay que cambiarlas.
Licencia GPL-3.0-only, copyright 2026 shurBAYO. Ver `CREDITOS.md`.
