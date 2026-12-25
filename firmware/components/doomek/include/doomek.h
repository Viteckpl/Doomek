// Doomek: a bot that finishes Episode 1. See docs/how-the-bot-works.md.
#ifndef DOOMEK_H
#define DOOMEK_H
#include "d_ticcmd.h"

void doomek_new_map(void);             // new map: build the grid and reset the bot (call after P_SetupLevel)
void doomek_play(ticcmd_t *cmd);    // one tic: what to press
int doomek_stuck(void);           // 40 s in one place
extern int doomek_log;         // 1 = describe what it does on stdout
extern int doomek_secret;            // 1 = on E1M3 take the secret exit (to E1M9)

typedef struct { int skill, title_delay, tics, deaths, episodes, times_stuck, deaths_on[10]; } doomek_result;
extern doomek_result doomek_stats;         // skill 1-5; delay on the title screen in tics
void doomek_ticcmd(ticcmd_t *cmd);          // one tic of the game, also outside a level; call it instead of reading the keyboard
#endif
