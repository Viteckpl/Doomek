# Changes to the engine and the port

Upstream: [arkadijs/esp32-doom](https://github.com/arkadijs/esp32-doom), commit `0754bc7` (28 November 2026). All changes are from December 2026.

## `components/prboom` (the engine)

| File | Change |
|---|---|
| `g_game.c`, `include/g_game.h` | `G_BotTiccmd`: when this hook is set, it fills in the player's command instead of the keyboard |
| `z_zone.c` | The arena reserved for a level is 1 MB instead of 3840 KB. Episode 1 needs at most 542 KB and the bot needs the rest. In the simulator, memory comes from a repeatable allocator |
| `m_misc.c` | On-screen messages are off and the view fills the whole screen, without the status bar |
| `d_main.c` | In the simulator the main loop returns at once, because the simulator drives the tics itself |

Line endings were converted from CRLF to LF.

## `components/prboom-esp32-compat` (the hardware layer)

| File | Change |
|---|---|
| `oled.c`, `include/oled.h` | New. Shrinks the frame, dithers it to 1 bit and drives the SH1106. Also handles the serial commands |
| `buzzer.c` | New. Plays the `DP*` lumps through the LEDC peripheral |
| `i_video.c` | Sends frames to the OLED and turns the palette into brightness values |
| `CMakeLists.txt` | Uses the files above |

Removed: the parallel LCD driver, USB keyboard and mouse, I2S sound and OPL music.

## New components

`components/doomek` is the bot. `main/app_main.c` starts the engine and connects the bot to it.
