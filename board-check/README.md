# board-check

A small program that tests the hardware before Doom goes on it. It answers three questions:

1. **Is it the right ESP32-S3?** It reads the flash size and writes and reads back all of the free PSRAM.
2. **Is anything shorted?** It checks every signal wire against the others, GND and 3V3.
3. **Is every wire in the right hole?** It turns a loose piece of wire into a probe. Touch a hole and the RGB LED on the board shows what is connected there.

It then tests the display and the buzzer. There is no Doom in it and you do not need the WAD files.

Doom itself cannot tell you much about bad wiring: the screen just stays dark. That is why it pays to run this first, with the display still in its box.

## Run it

```
cd board-check
idf.py set-target esp32s3
idf.py -p PORT flash monitor
```

It starts with a report and then waits for the probe. The [build guide](../docs/build-guide.md#check-the-wiring-before-you-connect-the-display) shows the whole procedure step by step.

| Command | What it does |
|---|---|
| `r` | report: chip, flash, PSRAM, shorts |
| `s` | probe (active from the start) |
| `b` | three tones on the buzzer |
| `e` | display test: a frame that touches all four edges, all white, a checkerboard, a picture from Doom |

## The probe

Put a resistor of about 1 kΩ in j14 (GPIO 16) and a loose wire on its other end. Touch the breadboard rows with the wire. The resistor protects the pin if you touch 3V3 or GND.

| LED | Connected to |
|---|---|
| blue | GND |
| red | 3V3 |
| green | SCK, GPIO 4 |
| yellow | SDA, GPIO 5 |
| white | DC, GPIO 6 |
| purple | RES, GPIO 7 |
| cyan | buzzer, GPIO 2 |
| off | nothing |

The same names appear on the serial monitor. Use the probe without the display, because the display connects some of the lines to each other.

## If the result is not what you expected

| What you see | What it means | What to do |
|---|---|---|
| Two rows show each other's colour | the two wires are swapped | Swap them back. If they are hard to reach under the board, you can leave them and swap the two pin numbers at the top of `firmware/components/prboom-esp32-compat/oled.c` instead (`PIN_SCK`, `PIN_SDA`, `PIN_DC`, `PIN_RES`) |
| A row stays dark | the wire is one hole off or not pushed in fully | Touch the neighbouring rows. One of them usually shows the missing colour |
| A row shows a colour it should not | the wire landed in someone else's row | Count the rows again from the numbers printed on the breadboard |
| `WRONG: … is shorted to …` | two wires share a row, or bare ends touch | Look at the rows named in the message. Do not connect the display until this is gone |
| Flash or PSRAM marked `WRONG` | a different ESP32-S3 version | Doomek needs N16R8 (16 MB flash, 8 MB PSRAM) |

Unplug USB before you move any wire.

With the display connected, the report may say that SCK and SDA are shorted to 3V3. These are most likely resistors on the display module. If the picture is fine, ignore it.
