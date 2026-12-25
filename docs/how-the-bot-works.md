# How the bot works

Every tic (35 times a second) the engine asks for the player's command: how far to walk, how far to turn, which buttons are down. Normally the keyboard fills it in. Here `doomek_ticcmd()` in `bot.c` does.

The code is in `firmware/components/doomek`:

| File | Job |
|---|---|
| `grid.c` | the navigation grid, path search and the planner |
| `runner.c` | walks the plan step by step and picks things up on the way |
| `combat.c` | chooses targets, dodges, keeps away from barrels |
| `bot.c` | reads the engine state, merges the decisions into one command, runs the whole episode |

## The grid

The map is covered with cells of 16 units. A cell counts if the player, who is 32 units wide, can stand in its centre. Only cells connected to the starting point are kept, which cut the memory to a third.

For every pair of neighbouring cells the bot stores which map lines the step crosses. Whether the step is possible then depends only on floor and ceiling heights: at most 24 units up and at least 56 units of headroom.

Heights change during the game, so each sector has a list of heights it can have and the condition for each one. Sector 14 is low at the start and high after switch 762. A condition can be a door, one of three keys, a lift, a switch or a line on the floor. Dijkstra's algorithm runs over this grid with a given set of conditions switched on.

## The planner

1. Look for a route to the exit with every condition allowed.
2. See which conditions that route uses.
3. For each one, find what satisfies it (a key, a switch, a line to cross) and what it takes to get there.
4. Repeat until every step can be reached from the ones before it.

A typical plan, here the bot's own log for E1M5:

```
plan:
   1. supply (288, 352)
   2. supply (368, 352)
   3. cross 561 (open 8)
   4. cross 271 (raise 6)
   5. key (key 1)
   6. supply (-1856, 448)
   7. supply (-912, 1280)
   8. use 189 (open 2)
   9. key (key 0)
   10. use 420 (open 7)
   11. exit (-288, 2496)
```

If something goes wrong on the way (a door closed again, the bot fell off a ledge), the runner finds a new route or asks for a new plan.

Two things are given to the bot instead of being worked out: the table of supplies worth a visit (`SUPPLIES_MAP` in `grid.c`) and the loop around the podium on E1M8 (`dist_to_loop` in `combat.c`). The route on E1M3 goes to the secret exit because `doomek_secret` is on.

## Fighting

On most maps the bot fights while running. Every third tic it scores 16 directions plus standing still. Points go down for:

- shots that would hit it within the next 30 tics,
- enemies that bite, when they are close,
- standing in view of more than one gunman,
- barrels within blast range, nukage and tight corners.

Points go up for moving along the route and for keeping an enemy in sight. How much the route counts depends on the situation: a lot when a door is about to close, little when someone with a gun is in view.

Aim is separate from movement. The bot turns at most 10 degrees per tic and fires when the enemy is in the middle of its view. It prefers targets that are close and hit instantly, and it will not fire if a barrel in the line of fire would hurt it.

The barons on E1M8 get their own rules: stay 380 to 750 units away, circle the podium, use the chaingun.

## The whole episode

`doomek_ticcmd()` also handles everything between the levels: it leaves the title screen, skips the score screens and restarts the level after death. Weapons carry over between maps the way they do for any player. After the ending text it starts a new game.

If the bot does not move 200 units or kill anything for 40 seconds, it counts as stuck. The first time it makes a new plan, the second time it restarts the level.

## What it does not do

It does not look at the screen. Positions, heights and line of sight come from the engine. It cannot see through walls when choosing a target, but it does know where a fireball is heading, and after being hit it turns to the nearest enemy that has a clear line to it.
