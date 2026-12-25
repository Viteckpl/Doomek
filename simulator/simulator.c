// Simulator: the same engine as on the board, without a picture, as fast as it can go.
// simulator [-m map] [-s skill 1-5] [-r first seed] [-n games] [-t limit in s] [-e whole episodes] [-d | -dd | -ddd log]
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "doomdef.h"
#include "doomstat.h"
#include "d_main.h"
#include "g_game.h"
#include "i_system.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_random.h"
#include "p_checksum.h"
#include "z_zone.h"
#include "d_net.h"
#include "doomek.h"
#include "bot.h"
#include "bot_mem.h"

extern const char *doomek_wads[2];
extern int doomek_clock;

static void tic(ticcmd_t *cmd)
{
    netcmds[consoleplayer][gametic % BACKUPTICS] = *cmd;
    netcmds[consoleplayer][gametic % BACKUPTICS].consistancy = 0;
    G_Ticker();
    gametic++;
    maketic = gametic;
    doomek_clock++;
}

int main(int argc, char **argv)
{
    int map_no = 1, skill = 3, seed = 1, count = 1, limit = 480, log_level = 0, whole_episode = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-m")) map_no = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-s")) skill = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-r")) seed = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-n")) count = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t")) limit = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-dd")) log_level = 2;        // with the position every second
        else if (!strcmp(argv[i], "-ddd")) log_level = 3;       // every 3 tics
        else if (!strcmp(argv[i], "-d")) log_level = 1;         // log the last game of the series (object addresses, and so the game itself, depend on the earlier ones)
        else if (!strcmp(argv[i], "-e")) whole_episode = 1;           // whole episodes, as on the board
        else if (!strcmp(argv[i], "-j")) doomek_secret = 0;     // E1M3 through the normal exit
    }
    static const char *a[] = {"doom", "-nosound", "-nodraw"};
    myargc = 3;
    myargv = a;
    Z_Init();
    I_PreInitGraphics();
    D_DoomMain();
    if (whole_episode) {
        doomek_stats.skill = skill;
        for (int g = seed; g < seed + count; g++) {
            ticcmd_t c;
            G_ReloadDefaults();
            rngseed = g, usergame = 0, gamestate = GS_DEMOSCREEN, doomek_log = g == seed + count - 1 ? log_level : 0;
            int before = doomek_stats.episodes, t = 0;
            printf("EPISODE seed %d\n", g);
            while (doomek_stats.episodes == before && t++ < 35 * 60 * 120) doomek_ticcmd(&c), tic(&c);
            fflush(stdout);
        }
        printf("TOTAL episodes %d/%d, stuck %d times, deaths per map:", doomek_stats.episodes, count, doomek_stats.times_stuck);
        for (int i = 1; i < 10; i++) printf(" %d", doomek_stats.deaths_on[i]);
        printf("\n");
        return 0;
    }
    int wins = 0;
    printf("compatibility level %d\n", compatibility_level);
    clock_t start = clock();
    for (int g = seed; g < seed + count; g++) {
        G_ReloadDefaults();                 // as for a new game on the board
        rngseed = g, gametic = basetic = 0;
        G_InitNew(skill - 1, 1, map_no);
        doomek_log = g == seed + count - 1 ? log_level : 0;
        doomek_new_map();
        if (g == seed) printf("bot memory on E1M%d: %d KB, grid %d x %d\n", map_no, (int)(bot_mem_used() / 1024), S.width_, S.height_);
        if (g == seed) {
            int n = 0;
            for (int k = 0; k < S.n; k++) n++;
            extern int grid_heap_peak;
            printf("  heap peak %d; %d of %d cells, %d crossings, %d sectors, extra cost %d\n", grid_heap_peak, n, S.width_ * S.height_, S.pool_n, numsectors, S.extra_cost != NULL);
        }
        int t = 0;
        ticcmd_t c;
        while (t < limit * 35 && gamestate == GS_LEVEL && players[0].playerstate != PST_DEAD && !doomek_stuck()) {
            doomek_play(&c);
            tic(&c);
            t++;
        }
        const char *w = gamestate != GS_LEVEL ? "OK" : players[0].playerstate == PST_DEAD ? "died" : doomek_stuck() ? "stuck" : "time";
        if (gamestate != GS_LEVEL) wins++;
        printf("E1M%d s%d seed %3d: %-7s %6.1f s  hp %3d  kills %2d/%d  (%d, %d)%s\n", map_no, skill, g, w, t / 35.0, players[0].health,
               players[0].killcount, totalkills, (int)G.x, (int)G.y, gamestate != GS_LEVEL && wminfo.next == 8 ? "  secret exit" : "");
        fflush(stdout);
    }
    extern int doomek_level_peak;
    printf("peak level memory: %d KB\n", doomek_level_peak / 1024);
    printf("TOTAL E1M%d s%d: %d/%d, %.1f s\n", map_no, skill, wins, count, (double)(clock() - start) / CLOCKS_PER_SEC);
    return 0;
}
