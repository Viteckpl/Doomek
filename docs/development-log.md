# Development log

Five days, 21 to 25 December 2026.

**21 December.** The idea: Doom on a small OLED, played by a bot. The first bot ran on a PC in [ViZDoom](https://github.com/Farama-Foundation/ViZDoom) and was written in Python. It finished E1M1 the same evening.

**22 December.** The planner for keys, switches and lifts. With monsters switched off, the bot finished 8 of 8 maps. The first neural network for combat was trained on the CPU: 110,000 weights, fed with the 128×64 1-bit image.

**23 December.** The network was given a smaller job, only aiming and shooting, while the rules took care of the route and supplies. In a comparison on the same games, the rules alone finished 21 of 32 and the version with the network 2 of 32. More training did not change the picture.

**24 December.** E1M8 and its two barons. The bot won 7 of 8 games on seeds it had not been tuned on.

**25 December, night.** Fighting on the run instead of stopping to shoot. The Python bot finished whole episodes in one go.

**25 December, day.** The breadboard was wired and tested, and Doom ran on the board. The bot was rewritten in C and tested in the simulator, where the same engine plays an episode in about 3 seconds. The first version finished all nine maps, but games showed problems that a handful of test runs would have missed. The bot went onto the board in the afternoon and finished whole episodes the same day. The one in the video took 22 minutes 43 seconds, without a single death.

## What the simulator found

| Problem | How often | Fix |
|---|---|---|
| A crash when the second map loaded, caused by mixing two memory allocators | always | one allocator |
| At running speed the bot crossed a trigger line next to the spot it was heading for and did not notice | about 1 in 100 episodes | check the path of every tic against all lines that trigger the same thing |
| In the airlock on E1M5 there is no room to dodge, so every direction scored badly and the bot stood still | about 1 in 30 episodes | after 10 seconds in one place, follow the route for 2 seconds |
| The bot needed 5.2 MB on E1M8 and the board has 8 MB in total | always | keep only reachable cells: 2.3 MB |

Numbers are for skill 3.
