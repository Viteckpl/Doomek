# Doomek

**Real Doom and the bot that plays it, both on one ESP32-S3.** No buttons, no Wi-Fi, no computer doing the thinking. You plug it into USB, it starts Episode 1 on a 1.3" black-and-white OLED and plays until the credits roll. Then it starts again.

![Doomek: an ESP32-S3 on a breadboard with Doom on a small OLED](media/board.jpg)

![Doom on the OLED, played by the bot](media/doomek.gif)

The picture above comes straight from the board, pixel for pixel. [Watch 55 seconds with sound](media/clip.mp4) or [download the whole episode](https://github.com/viteckpl/doomek/releases/latest/download/full-episode.mp4) (25 minutes, 66 MB). The sound is rebuilt from the notes sent to the buzzer.

- The engine is PrBoom, running the original shareware `doom1.wad` at the full 35 tics per second.
- The bot plans a route through each map (keys, switches, lifts, the secret exit to E1M9), fights, dodges fireballs, collects supplies and kills the two barons at the end.
- It plays under a player's rules: normal walking and running speed, a capped turn rate, no cheats, and after death it restarts the map with a pistol like anyone else.
- Sound comes from a passive buzzer, which plays the PC speaker effects that id Software shipped inside the 1993 WAD.

## Does it finish the game?

| | Skill 3 (Hurt Me Plenty) | Skill 4 (Ultra-Violence) |
|---|---|---|
| Episodes finished, simulator | 144 of 144 | 48 of 48 |
| Episodes without a single death | 100 | 0 |
| Average deaths per episode | 0.3 | 19 |
| Average game time | 23 min | 56 min |

**On the board:** the run in the video took 22 minutes 43 seconds of game time on skill 3, with no deaths. It was recorded on 25 December 2026. [Full log](docs/board-run-2026-12-25.txt).

The simulator is the same engine and the same bot code compiled for a PC (see below). The board uses a different random seed for every game, so no two runs are the same.

## Is it AI?

It is classic game AI: Dijkstra's algorithm on a navigation grid, a planner and hand-written combat rules. There is no neural network on the board.

We did train one, a small network that aimed and fired from the 128×64 image. After several hours of training it was still clearly worse than the rules, so it stayed out.

Two more things worth knowing before you compare it with other projects:

- **The bot reads the game state from the engine, not from the screen.** It knows the map geometry and the exact positions of objects. Enemies have to be in line of sight before it can target them.
- **It knows some map-specific facts in advance.** A short table lists supplies worth picking up on E1M4, E1M5, E1M6 and E1M9. On E1M8 the bot also knows the loop it should run around the barons' podium. Everything else is worked out from the map data at the start of the level.

## Disclaimer: what is new here and what is not

**We were not the first to run Doom and a bot on the same chip.** At least two projects did that earlier in 2026:

- [doomagotchi](https://github.com/m5stack-lab/doomagotchi): Doom and an autoplayer that hunts monsters, both on one ESP32-P4. It does not look for the exit.
- [Edge-AI-Neural-Network-STM32N6](https://github.com/Archit293/Edge-AI-Neural-Network-STM32N6): Doom and a neural network that plays it, both on one STM32N6. Its documentation does not mention finishing a level.

**What we believe is new:** this bot finishes. It plays every level of Episode 1 to the exit, on its own, on the same chip as the game.

That belief rests on a web and GitHub search in December 2026. We read the repositories above but did not run them, and we could barely search Reddit and video sites. If you know of an earlier bot that finishes, please open an issue and we will correct this section.

Other related work:

- [fly-brain-doom](https://github.com/anuragak021/fly-brain-doom): Doom on an ESP32-S3 with a 128×64 OLED, steered by a simulated fly brain on a second chip.
- [Claude plays Doom](https://hackaday.com/2026/08/26/claude-plays-doom/): the game runs on an ESP32-P4, the language model runs elsewhere.
- [AutoDoom](https://github.com/ioan-chera/AutoDoom): a single-player bot for PC by Ioan Chera.

## Build it

You need an ESP32-S3 DevKitC-1 **N16R8**, a 1.3" SH1106 OLED with SPI, a passive buzzer, one resistor and a small breadboard. Nothing has to be soldered.

| Signal | GPIO |
|---|---|
| OLED SCK | 4 |
| OLED SDA (MOSI) | 5 |
| OLED DC | 6 |
| OLED RES | 7 |
| OLED CS | GND |
| OLED VCC | 3V3 |
| Buzzer, through 100 Ω | 2 |

The [build guide](docs/build-guide.md) has the full parts list, a hole-by-hole wiring table, a program that checks your wiring before you plug in the display, and flashing instructions.

## How it works

**Picture.** Doom renders 320×200 in colour. One core shrinks the view, the other turns it into 1-bit pixels with Atkinson dithering and sends it over SPI. The display gets 70-100 frames per second. We also tried Bayer dithering, but on the real OLED it looked like a snowstorm.

**Finding the way.** At the start of a map the bot lays a 16-unit grid over the floor and works out which steps are possible, and under what condition: this door, that key, the lift after that switch. The planner then searches for an order of keys and switches that leads to the exit. This takes 1-3 seconds on most maps and about 7 on E1M8. It is the freeze you see when a map begins.

**Fighting.** Every third tic the bot scores 16 directions to move in. It counts incoming fireballs, distance to enemies, barrels, nukage, walls and the direction of the route. It aims separately from moving, so it can run one way and shoot another.

**Budget.** On average the bot needs about 3 ms of each 28.6 ms tic. Working out a new route takes longer, usually up to 55 ms and 0.4 s in the worst case we logged. The grid takes 0.5-0.9 MB of PSRAM on most maps and 2.3 MB on E1M8.

## The simulator

Testing on the board would take 23 minutes per episode. The simulator builds the same engine and bot for Windows, without graphics or a clock, and plays a whole episode in about 3 seconds. That is how we could look at hundreds of episodes and find mistakes that show up once in fifty games:

- The bot ran so fast that it crossed a trigger line next to the spot it was heading for, did not notice, and kept going back.
- In a small airlock on E1M5 there was no room to dodge, so it stood still and waited for a better moment that never came.
- Games were not repeatable, because new objects sometimes landed at the memory address of old ones and the bot confused the two. A deterministic allocator in the simulator made every run repeatable.

```
pip install ziglang
python simulator/build.py
build\simulator.exe -e -s 3 -r 1 -n 10     # ten whole episodes, skill 3, seeds 1-10
build\simulator.exe -m 5 -d                # one game on E1M5, with the bot's log
```

It looks for `doom1.wad` and `prboom-plus.wad` in the `wad` folder.

## What is where

| Folder | Contents |
|---|---|
| `firmware` | the ESP-IDF project; the bot is in `components/doomek` |
| `simulator` | the same engine and bot for a PC |
| `board-check` | [a hardware test](board-check/README.md) to run before Doom: right board, no shorts, every wire in its place |
| `tools` | [two scripts](tools/README.md): one shows what the bot is doing, the other records games |
| `docs` | [build guide](docs/build-guide.md), [how the bot works](docs/how-the-bot-works.md), [changes to the engine](docs/engine-changes.md), [development log](docs/development-log.md), [log of the recorded run](docs/board-run-2026-12-25.txt) |

## Limits

- Episode 1 only. The bot understands the kinds of doors, lifts and switches used in the shareware maps.
- No music. The buzzer has one voice.
- If the bot gets stuck for 40 seconds, it makes a new plan. If that fails, it restarts the map. This is rare on skill 3 (none in the 144 episodes above) and happens now and then on skill 4.

## Credits and license

Made by Viteckpl and Claude (Anthropic). Viteckpl had the idea, chose and wired the hardware, made the decisions and tested everything on the real board. Claude wrote the bot, the simulator and the changes to the firmware.

Built on [PrBoom](http://prboom.sourceforge.net/) and the ESP32-S3 port by [arkadijs](https://github.com/arkadijs/esp32-doom), which goes back to Espressif's [esp32-doom](https://github.com/espressif/esp32-doom). Our changes to the engine are listed in `docs/engine-changes.md`.

The engine is licensed under GPL-2.0-or-later, and so is our code. Some files from Espressif are under Apache-2.0; every file keeps its own header. Doom is a trademark of id Software. The game data is not included and is not covered by this license.
