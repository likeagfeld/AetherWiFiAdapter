# Install guide

This puts Aether's firmware on a BlueRetro Saturn adapter, once, over USB. Later versions go in over WiFi.

> [!NOTE]
> The firmware package isn't out yet. It comes in early January 2027, on the Releases page. Until then you can read the guide and get the parts.

> [!WARNING]
> BlueRetro is erased. The adapter no longer works with wireless controllers until you write your backup back, and nobody has tried that on a real adapter yet. If you can't live with losing the adapter, don't do this.

## 1. Does your adapter fit?

- A BlueRetro adapter for the Saturn with **one** controller plug ("HW1", the common AliExpress one).
- The metal can on the board says **ESP32-WROOM-32** (32D and 32E are fine). Not S2, S3 or C3.
- 4 MB of memory and chip revision 1 or later. The first script checks both and stops if they're wrong.

<img src="docs/images/board-front.webp" width="360" alt="The adapter's board: the button at the top left, the ESP32-WROOM-32D in the middle, a row of six pads at the top right">

The button is at the top left. The row of six pads is at the top right.

## 2. What you need

- A Windows PC. The scripts are for Windows only.
- A USB-UART (also called a USB-TTL adapter), for example with a CP2102 chip. Its signals must be 3.3 V, not 5 V.
- Four leads: 5V, GND, TX and RX.
- A soldering iron, or a steady way to hold four leads on small pads.
- [Python 3](https://www.python.org/downloads/). Tick **Add python.exe to PATH** when you install it.
- The firmware package from the [Releases page](https://github.com/likeagfeld/AetherWiFiAdapter/releases), unzipped.

## 3. Connect it

The adapter is **not** in the Saturn, and the USB-UART is **not** in the PC yet. Open the adapter's case and connect:

| USB-UART | Adapter |
|---|---|
| 5V | 5 V (the same as pin 1 of its controller plug) |
| GND | GND (the same as pin 9 of its controller plug) |
| TX | the ESP32's RX |
| RX | the ESP32's TX |

The order of the six pads isn't the same on every board, so don't guess. Look for names printed on the board, or find the pads with a multimeter (beep test, nothing powered). With the antenna end of the ESP32-WROOM-32D up, count the pins on its right side from the top: the 1st is GND, the 4th is TX, the 5th is RX.

Never put 5 V on a pin of the ESP32 itself.

## 4. Prepare the PC

Start `0-prepare`. It must end with **READY**. It installs esptool, the chip maker's own tool, from the internet.

## 5. Make a full backup

1. Hold the button on the adapter, plug the USB-UART into the PC, then let the button go.
2. Start `1-backup`. It checks the chip and reads everything, which takes about 7 minutes. It must end with **BACKUP GOOD**. If it says **STOP**, nothing was changed: do what it says.
3. Copy the folder `my-backup` to a second place. It's your only way back.
4. Start `2-check`. It must say **BACKUP GOOD** and **FIRMWARE GOOD**.

## 6. Write the firmware

1. Leave everything plugged in. Start `3-write` and type `YES`.
2. It must end with **WRITTEN AND CHECKED**. If it doesn't, start it again. If the adapter doesn't answer, unplug it and plug it in again with the button held.
3. Unplug the USB-UART, take **all four leads** off the adapter and close it.

> [!CAUTION]
> Never put the adapter into the Saturn with the USB-UART still on it. It can damage both.

## 7. Put it on your WiFi

1. Switch the Saturn off. Plug the adapter into controller port 2 and leave your controller in port 1. Switch the Saturn on.
2. On your phone or PC, join the WiFi network **Aether-Adapter-** followed by four characters. It has no password.
3. Open `http://192.168.4.1` if the page doesn't open by itself.
4. Enter your WiFi name and password (2.4 GHz only), choose a password for the adapter, and click **Save and join**.

   <img src="docs/images/adapter-setup.webp" width="440" alt="The set-up page: WiFi name, WiFi password and a password for the adapter">

5. Go back to your own WiFi and open `http://aether.local`. If that doesn't open, use the address your router gave the adapter.
6. Check **Signal**. **Strong** is best. If it says **Weak**, games get slow: move the Saturn and the router closer together.
7. Enter your **Player name** and click **Save**.

   <img src="docs/images/adapter-status.webp" width="440" alt="The adapter's page: signal and player name">

Close the page before you play. Always switch the Saturn off before you plug the adapter in or out.

Next: [make your online discs](https://aetheronline.duckdns.org/#setup).

## Updates

Open the adapter's page, go to **Firmware update**, pick the new `aether-wifi-adapter-...bin` and click **Install**. Don't use the `first-install` file there. The page is locked while the Saturn is online.

<img src="docs/images/adapter-update.webp" width="440" alt="Firmware update on the adapter's page">

Your browser may ask for a user name and password: any user name, and the adapter's password.

## Lost the WiFi or the password?

With the Saturn on, hold the adapter's button for 5 seconds. It forgets both and opens its own network again.

## Back to BlueRetro

*Not tried on a real adapter yet.*

Connect the USB-UART as in step 3 and plug it in with the button held. Start `back-to-blueretro` and type `YES`. It only writes the backup of this same adapter. Then unplug it and take all four leads off.

## Is the file genuine?

`2-check` compares the files with `SHA256SUMS.txt` for you.
