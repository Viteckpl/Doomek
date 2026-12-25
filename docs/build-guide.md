# Build guide

No soldering, if your boards come with pins attached. The wiring takes about an hour if you check it along the way.

![The finished board](../media/board.jpg)

## Parts

| Part | What to look for |
|---|---|
| ESP32-S3 DevKitC-1 **N16R8** | 16 MB flash and 8 MB PSRAM. Versions with less memory will not work |
| OLED 1.3", 128×64, SPI, 7 pins | SH1106 controller. The pins on ours are labelled GND, VCC, SCK, SDA, RES, DC, CS. Other modules use a different order, so follow the labels and not the position |
| Passive buzzer | "Passive" matters: an active one has its own tone and only beeps |
| Resistor 100 Ω | for the buzzer |
| Resistor, about 1 kΩ | only for the wiring check |
| Breadboard, 400 points | 30 rows |
| Solid jumper wires | flat, cut to length. Six of them go under the ESP32 board |
| USB-C cable | one that carries data |

## Where things sit

The ESP32-S3 board is almost as wide as the breadboard. Plug it into columns **a** and **i**, rows 1 to 22, with the USB sockets at row 1. That leaves column **j** free on one side.

The display goes into rows 24 to 30 on the f-j side, with its GND pin in row 30. The buzzer sits next to it on the a-e side.

There is little room around the ESP32 board, so most wires run **under** it. The holes beneath the board are still connected to its pins. Use flat insulated jumpers and put them in before the board.

## Wiring

With USB unplugged:

| From | ESP32 pin | To | Route |
|---|---|---|---|
| e22 | GND | row 30, display GND | under the board |
| h19 | GPIO 4 | row 28, display SCK | under the board |
| g18 | GPIO 5 | row 27, display SDA | under the board |
| f17 | GPIO 6 | row 25, display DC | under the board |
| j22 | 3V3 | row 29, display VCC | beside the board |
| j16 | GPIO 7 | row 26, display RES | beside the board |
| row 24, display CS | | row 30, display GND | beside the display |
| b22 | GND | b27 | under the board |
| e18 | GPIO 2 | e24 | under the board |
| a24 | | a30 | the 100 Ω resistor |
| d27 and d30 | | | the buzzer, either way round |

Display rows in this table assume the pin order GND, VCC, SCK, SDA, RES, DC, CS starting at row 30. With another order, connect by label.

CS is tied to ground because the display is the only device on the bus.

If you use other pins, stay away from GPIO 35-37 (PSRAM), 19 and 20 (USB), and 0, 3, 45 and 46 (they affect how the chip starts). The pin numbers are at the top of `oled.c` and `buzzer.c` in `firmware/components/prboom-esp32-compat`.

## Check the wiring before you connect the display

`board-check` is a small program without Doom. It tests the memory, looks for shorts and turns a piece of wire into a probe that tells you what it is touching. Install [ESP-IDF 6.1](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/) first, then:

```
cd board-check
idf.py set-target esp32s3
idf.py -p PORT flash monitor
```

Use the USB socket marked UART or COM, if yours are marked.

1. **Leave the display out, and the 3V3 wire too.** The report should show 16 MB of flash, 8 MB of PSRAM, no memory errors and no shorts.
2. **Make the probe.** Put the 1 kΩ resistor in j14 (GPIO 16) and a loose wire on its other end, in a free row.
3. **Touch the display rows one by one.** The RGB LED on the board and the serial monitor name each connection:

   | Colour | Connection |
   |---|---|
   | blue | GND |
   | red | 3V3 |
   | green | SCK |
   | yellow | SDA |
   | purple | RES |
   | white | DC |
   | cyan | buzzer |

   A dark LED means nothing is connected there.
4. **Unplug USB, add the 3V3 wire, plug it in again.** The probe should now show red in the VCC row and nowhere else.
5. **Unplug USB, remove the probe, insert the display.** Send `e`. You should see a frame that touches all four edges, then a white screen, a checkerboard and a picture from Doom.
6. **Send `b`** for three tones from the buzzer.

With the display in place the report may claim that SCK and SDA are shorted to 3V3. Those are most likely resistors on the display module. If the picture is fine, ignore it.

## Flash Doom

You need two WAD files. They are not in this repository.

- `doom1.wad`, shareware version 1.9, MD5 `f0cefca49926d00903cf57551d901abe`. Debian packages it as [doom-wad-shareware](https://packages.debian.org/doom-wad-shareware).
- `prboom-plus.wad`, from Debian's [prboom-plus](https://packages.debian.org/prboom-plus) package, version 2.6um. The engine needs its graphics.

Create a folder called `wad` next to `firmware`, put both files there and run:

```
cd firmware
idf.py set-target esp32s3
idf.py -p PORT flash
cd ..
esptool --chip esp32s3 -p PORT -b 921600 write-flash 0x100000 wad/doom1.wad 0xF80000 wad/prboom-plus.wad
```

The WAD files only have to be written once. After the reset you will see the Doom title screen for a few seconds and then the bot starts E1M1.

`tools/console.py` shows what the bot is doing and takes commands. Send `d` when the buzzer gets on your nerves.

## If something is wrong

| What you see | What to check |
|---|---|
| Dark screen, but the serial log shows levels | RES and DC swapped, or no 3V3 at the display |
| Picture shifted sideways by two columns, noise at the edge | The display has an SSD1306 controller. Set `COLUMN0` to 0 in `oled.c` |
| The board restarts over and over | Wrong ESP32-S3 version (no 8 MB of PSRAM), or the WAD files are missing |
| The buzzer only clicks or has one tone | It is an active buzzer |
| Picture freezes at the start of a level | Normal: 1-3 seconds, about 7 on E1M8. The bot is working out its route |
