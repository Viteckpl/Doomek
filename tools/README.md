# Tools

Two Python scripts that talk to the board over USB. Neither is needed to play: the board runs on its own from any phone charger.

Install what they need with `pip install pyserial numpy`. To find the name of your port, run `python -m serial.tools.list_ports` (`COM5` or similar on Windows, `/dev/ttyACM0` or `/dev/ttyUSB0` on Linux).

## console.py: watch the bot and change settings

```
python tools/console.py PORT              # follow the log until you press Ctrl+C
python tools/console.py PORT d 5          # send one command, listen for 5 seconds
```

The board reports every level it starts, every death and every finished episode. Every five seconds it adds the frame rate, the time the bot needs to think and the free memory.

| Command | What it does |
|---|---|
| `d` | mutes the buzzer, or turns it back on |
| `a`, `b` | switches between Atkinson and Bayer dithering |
| `c` | near-black pixels on or off |
| `z` | prints the current picture as hexadecimal text |

Settings last until the board is restarted. Opening the port does not restart the board, so you can connect in the middle of a game.

## record.py: record a game from the board

This is how the videos of Doomek were made. The board sends every picture and every buzzer note over USB, and the script turns them into a video. What you get is the exact content of the OLED, not a photo of it.

```
python tools/record.py capture PORT raw.txt 1500       # record 25 minutes
python tools/record.py render raw.txt game.mp4         # make the video
python tools/record.py render raw.txt clip.mp4 60 90   # only seconds 60 to 90
```

Rendering also needs [ffmpeg](https://ffmpeg.org).

- The sound is rebuilt from the notes sent to the buzzer. It is not a microphone recording.
- While recording, the port runs at 2 Mbit/s and `console.py` shows gibberish. The script switches it back at the end. If it was interrupted, restart the board.
- A full episode takes about 90 MB of raw data.
