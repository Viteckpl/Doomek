// Reads the engine state and turns all decisions into one command per tic.
#include <stdarg.h>
#include <stdio.h>
#include "bot.h"
#include "doomek.h"
#include "bot_mem.h"
#include "d_event.h"
#include "d_main.h"
#include "g_game.h"
#include "p_map.h"
#include "p_maputl.h"
#include "p_tick.h"
#include "r_main.h"

int doomek_log, doomek_secret = 1;
BIG game_state G;

// --- memory ---
#include "esp_heap_caps.h"
#define BIG_ALLOC(n) heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM)
static void *taken[64];
static size_t taken_size[64], mem_total;

void *bot_alloc_forever(size_t n)
{
    void *p = BIG_ALLOC(n);
    if (!p) {                               // the engine caches graphics in free memory: throw them out and try again
        extern void Z_PurgeCache(void);
        Z_PurgeCache();
        p = BIG_ALLOC(n);
    }
    if (!p) {
        printf("DOOMEK: out of memory (%u B)\n", (unsigned)n);
        abort();
    }
    return p;
}

void *bot_alloc(size_t n)
{
    int i = 0;
    while (i < 63 && taken[i]) i++;
    taken_size[i] = n, mem_total += n;
    return taken[i] = bot_alloc_forever(n);
}

void bot_free(void *p)
{
    for (int i = 0; p && i < 64; i++)
        if (taken[i] == p) heap_caps_free(p), taken[i] = NULL, mem_total -= taken_size[i];
}

void bot_free_all(void)
{
    for (int i = 0; i < 64; i++) bot_free(taken[i]);
}

size_t bot_mem_used(void) { return mem_total; }

void logf_(const char *f, ...)
{
    if (!doomek_log) return;
    va_list a;
    va_start(a, f);
    printf("%6.1f s  ", G.tic / 35.0);
    vprintf(f, a);
    printf("\n");
    va_end(a);
}

// --- engine state ---

static int stuck, anchor_since, anchor_kills;
static pkt anchor, last_pos, barrel_shot_pos, barrel_at;
static int has_last, barrel_shot_at, barrel_since, barrel_last;

static void add_thing(thing_t *t, int *n, int max, mobj_t *mo, const mobj_t *me, int look)
{
    if (*n >= max) return;
    thing_t *o = &t[(*n)++];
    *o = (thing_t){.mo = mo, .x = mo->x / 65536.0f, .y = mo->y / 65536.0f, .z = mo->z / 65536.0f, .vx = mo->momx / 65536.0f, .vy = mo->momy / 65536.0f,
                   .num = mobjinfo[mo->type].doomednum};
    o->dist = dist2(o->x, o->y, G.x, G.y);
    if (!look) return;
    float r = fabsf(angle_diff(angle_to(G.x, G.y, o->x, o->y), G.yaw));
    float edge = atan2f(mo->radius / 65536.0f, MAX(1, o->dist)) * 180 / PI_F;
    o->can_see = r < 45 + edge && P_CheckSight((mobj_t *)me, mo);
}

static void read_state(void)
{
    const player_t *p = &players[consoleplayer];
    mobj_t *me = p->mo;
    static const int8_t SLOT[] = {1, 2, 3, 4, 5, 6, 7, 1, 3};
    G.x = me->x / 65536.0f, G.y = me->y / 65536.0f, G.z = me->z / 65536.0f;
    G.yaw = me->angle * (360.0f / 4294967296.0f);
    G.hp = p->health, G.armour = p->armorpoints, G.kills = p->killcount;
    G.bullets = p->ammo[am_clip], G.shells = p->ammo[am_shell], G.shotgun = p->weaponowned[wp_shotgun], G.chaingun = p->weaponowned[wp_chaingun];
    G.in_hand = SLOT[p->readyweapon];
    ammotype_t a = weaponinfo[p->readyweapon].ammo;
    G.ammo_now = a == am_noammo ? 0 : p->ammo[a];
    G.n_monsters = G.n_shots = G.n_barrels = G.n_things = 0;
    for (thinker_t *th = thinkercap.next; th != &thinkercap; th = th->next) {
        if ((void *)th->function != (void *)P_MobjThinker) continue;
        mobj_t *mo = (mobj_t *)th;
        if (mo->type == MT_BARREL) {
            if (mo->health > 0) add_thing(G.barrels, &G.n_barrels, 96, mo, me, 1);
        } else if (mo->flags & MF_COUNTKILL || mo->type == MT_SKULL) {
            if (mo->health > 0) add_thing(G.monsters, &G.n_monsters, MAX_THINGS, mo, me, 1);
        } else if (mo->flags & MF_MISSILE) {
            if (mo->target != me) add_thing(G.shots, &G.n_shots, 64, mo, me, 0);
        } else if (mo->flags & MF_SPECIAL) {
            add_thing(G.things, &G.n_things, MAX_THINGS, mo, me, 0);
        }
    }
}

// --- controls ---

typedef struct { float turn; int ahead, side, press, fire, run_state, weapon; } buttons_t;

static void steer_towards(buttons_t *a, float move)
{
    float w = angle_diff(move, G.yaw) * PI_F / 180, p = cosf(w), b = sinf(w);
    a->ahead = p > 0.38f ? 1 : p < -0.38f ? -1 : 0;
    a->side = b > 0.38f ? -1 : b < -0.38f ? 1 : 0;          // in the engine a positive side move goes right
}

static buttons_t steer(const intent *n, const aim_t *w)
{
    buttons_t a = {0};
    float e = angle_diff(w && w->present ? w->look : n->look, G.yaw);
    int aim = w && w->present;
    a.turn = MAX(-10, MIN(10, e));
    a.press = n->press;
    if (n->final && !aim) {
        a.ahead = fabsf(e) < 10;
        return a;
    }
    if (n->has_move && (aim || fabsf(angle_diff(n->move, G.yaw)) <= 45)) steer_towards(&a, n->move);   // without a target, turn first
    a.fire = aim && w->fire;
    return a;
}

static int choose_weapon(int boss)           // chaingun for the barons (accurate from afar), shotgun for the rest
{
    int cg = G.chaingun && G.bullets > 0, st = G.shotgun && G.shells > 0;
    int nr = boss ? (cg ? 4 : st ? 3 : 0) : (st ? 3 : cg ? 4 : 0);
    if (!nr && G.bullets > 0) nr = 2;        // a rocket at close range kills the shooter (E1M4), so use the pistol then
    return nr == G.in_hand ? 0 : nr;
}

static int weapon_change(int boss) { return G.tic % 35 == 0 || (boss && G.tic % 10 == 0) ? choose_weapon(boss) : 0; }

static int above_nukage(void)                 // close to an edge above nukage: no running here (the bridge on E1M3)
{
    int here = F(grid_sector(G.x, G.y));
    for (int i = 0; i < 16; i++) {
        float c = cosf(PI_F * i / 8), d = sinf(PI_F * i / 8);
        for (int r = 40; r <= 240; r += 40) {
            int q = grid_sector(G.x + c * r, G.y + d * r);
            if (F(q) < here - STEP_HEIGHT && grid_hurts(q)) return 1;
        }
    }
    return 0;
}

static int step_back(float yaw, float *move)   // move away: back or diagonally, but not over a drop
{
    static const int O[5] = {180, 135, 225, 90, 270};
    float here = MAX(G.z, F(grid_sector(G.x, G.y)));
    for (int i = 0; i < 5; i++) {
        float r = (yaw + O[i]) * PI_F / 180, px = G.x + 90 * cosf(r), py = G.y + 90 * sinf(r);
        if (grid_clear(G.x, G.y, px, py, 16) && grid_no_drop(G.x, G.y, px, py, here)) {
            *move = yaw + O[i];
            return 1;
        }
    }
    return 0;
}

static int barrel_in_the_way(int *has_move, float *move, aim_t *aim)  // it blocks the route: shoot it from a safe distance
{
    for (int i = 0; i < G.n_barrels && E.count; i++) {
        const thing_t *o = &G.barrels[i];
        int on_route = 0;
        for (int j = E.idx; j < MIN(E.count, E.idx + 25) && !on_route; j++) {
            pkt q = grid_centre(E.cells[j]);
            on_route = MAX(fabsf(o->x - q.x), fabsf(o->y - q.y)) < 28;
        }
        if (!on_route || !can_see(G.x, G.y, o->x, o->y)) continue;
        float yaw = angle_to(G.x, G.y, o->x, o->y);
        if (G.tic - barrel_last > 70 || barrel_at.x != o->x || barrel_at.y != o->y) barrel_since = G.tic, barrel_at = (pkt){o->x, o->y};
        barrel_last = G.tic;
        if (G.tic - barrel_since > 35 * 6) return 0;       // cannot be done safely: squeeze past
        pkt p;
        int present, dangerous = barrel_would_hurt(yaw, &p, &present);
        barrel_shot_at = G.tic, barrel_shot_pos = (pkt){o->x, o->y};
        *has_move = (o->dist < 180 || dangerous) && step_back(yaw, move);
        float r = angle_diff(yaw, G.yaw) * PI_F / 180;
        *aim = (aim_t){1, o->dist >= 165 && !dangerous && o->can_see && cosf(r) > 0 && fabsf(sinf(r) * o->dist) < 9, yaw, o->dist};
        return 1;
    }
    if (G.tic - barrel_shot_at < 45) {           // neighbouring barrels go off one after another: wait it out
        float dist = dist2(barrel_shot_pos.x, barrel_shot_pos.y, G.x, G.y), yaw = angle_to(G.x, G.y, barrel_shot_pos.x, barrel_shot_pos.y);
        *has_move = dist < 200 && step_back(yaw, move);
        *aim = (aim_t){1, 0, yaw, dist};
        return 1;
    }
    return 0;
}

static buttons_t brake(buttons_t a)         // at speed the player slides for about 10 tics: do not end up in the strong nukage (E1M3)
{
    float px = has_last ? last_pos.x : G.x, py = has_last ? last_pos.y : G.y, vx = G.x - px, vy = G.y - py;
    last_pos = (pkt){G.x, G.y}, has_last = 1;
    int under = grid_sector(G.x, G.y), continues_here = 0;
#define AHEAD(s, w) for (int j_ = E.idx; j_ < MIN(E.count, E.idx + 12); j_++) w |= S.sec[E.cells[j_]] == (s)
    if (S.sec_special[under] == 16 && F(under) < G.z - STEP_HEIGHT) {
        AHEAD(under, continues_here);
        if (!continues_here) {                   // only one side is still on the edge: go back before it slides off
            pkt g = grid_centre(runner_start(G.x, G.y));
            steer_towards(&a, angle_to(G.x, G.y, g.x, g.y)), a.run_state = 1;
            return a;
        }
    }
    float v = hypotf(vx, vy);
    if (!(3 < v && v < 40)) return a;
    float here = MAX(G.z, F(under));
    static const float STOP_FACTORS[4] = {9.5f, 6, 3.5f, 2};
    crossing w[MAX_CROSSINGS];
    for (int i = 0; i < 4; i++) {
        float bx = G.x + STOP_FACTORS[i] * vx, by = G.y + STOP_FACTORS[i] * vy;
        int n = grid_crossings(G.x, G.y, bx, by, w), low = 0, continues = 0;
        if (n < 0) continue;
        for (int j = 0; j <= n; j++) {
            int s = j < n ? w[j].to : grid_sector(bx, by);
            if (S.sec_special[s] != 16 || F(s) >= here - STEP_HEIGHT) continue;
            low = 1;
            AHEAD(s, continues);
        }
        if (low && !continues) steer_towards(&a, angle_to(0, 0, -vx, -vy)), a.run_state = 1;
        return a;
    }
    return a;
}

static int boss_fight;
static float aim_dist;                       // distance of the last target, for the rocket launcher; < 0 = no target

static pkt stand_pos;
static int stand_since, stand_kills, push_until;

static int pinned_in_fight(void)               // too tight to dodge (the airlock on E1M5): after 10 s in one place follow the route for 2 s and ignore enemies
{
    if (dist2(stand_pos.x, stand_pos.y, G.x, G.y) > 40 || G.kills != stand_kills) stand_pos = (pkt){G.x, G.y}, stand_since = G.tic, stand_kills = G.kills;
    else if (G.tic - stand_since > 35 * 10) push_until = G.tic + 35 * 2, stand_since = G.tic;
    return G.tic < push_until;
}

static buttons_t decide(intent n, aim_t aim)
{
    aim_t facing = {0};
    buttons_t a;
    int has_move, urgent = S.running && runner_urgent(G.tic), tic = G.tic;
    float move;
    if (!aim.present) facing = combat_who_shot_me();
    aim_dist = -1;
    // on the way to the secret exit it runs only for a lift that is about to return; the rest at walking pace, the bridge is narrow
    int may_run = S.running && (!S.secret || (urgent && !above_nukage()));
    if (may_run) {
        int bullets = G.bullets + G.shells;
        if (!pinned_in_fight() && combat_on_the_run(n.move * PI_F / 180, n.has_move, bullets > 0, urgent, &has_move, &move, &aim)) {
            aim_t b = combat_barrel_near_enemy();
            if (b.present) aim = b;
            if (aim.present && aim.fire) {
                pkt q;
                int present;
                if (barrel_would_hurt(G.yaw, &q, &present)) aim.fire = 0;
                else if (present) barrel_shot_at = tic, barrel_shot_pos = q;
            }
            aim_dist = aim.present ? aim.dist : -1;
            if (!aim.present) aim = (aim_t){1, 0, n.look, 0};     // only gets out of the way of the shots, still facing along the route
            n.has_move = has_move, n.move = move, n.final = n.press = 0;
            a = steer(&n, &aim);
            a.run_state = 1, a.weapon = weapon_change(1);
            return a;
        }
        aim = (aim_t){0};
        if (bullets > 0 && !urgent && barrel_in_the_way(&has_move, &move, &aim)) {
            n.has_move = has_move, n.move = move, n.final = n.press = 0;
            aim_dist = aim.dist;
            a = steer(&n, &aim);
            a.weapon = weapon_change(1);
            return a;
        }
    }
    if (S.boss) {
        int z = 0;
        boss_fight = 0;
        if (E.has_plan && E.plan[E.plan_i].kind == S_BOSS) {
            z = boss_fight = combat_keep_distance(1, 1e9f, 0, 0, &has_move, &move, &aim);
            if (!z && combat_wanted && !E.has_detour && combat_seen_at > -99 && tic % 35 == 0) {      // it did not come: go and get it
                float bx = combat_wanted->x / 65536.0f, by = combat_wanted->y / 65536.0f;
                runner_detour((plan_step){.kind = S_ITEM, .cond = -1, .cell = grid_nearest(bx, by), .beyond = -1, .line = -1, .aim = {bx, by}}, tic, 500);
            }
        }
        if (z) E.has_detour = 0, E.count = 0;
        else if (S.sec_special[grid_sector(G.x, G.y)] != 11) {
            int unarmed = !G.shotgun && !G.chaingun, near_barrels = 0;
            for (int i = 0; i < n_barrels_now; i++) near_barrels |= dist2(barrels_now[i].x, barrels_now[i].y, G.x, G.y) < 350;
            z = combat_keep_distance(0, near_barrels ? 250 : unarmed ? 500 : 300, n.move * PI_F / 180, unarmed && n.has_move, &has_move, &move, &aim);
        }
        if (z) {
            if (barrel_too_close(G.yaw)) aim.fire = 0;
            n.has_move = has_move, n.move = move, n.final = n.press = 0;
            aim_dist = aim.dist;
            a = steer(&n, &aim);
            a.run_state = 1, a.weapon = weapon_change(boss_fight);
            return a;
        }
    }
    int run_state = 0;
    if (aim.present && aim.fire && barrel_too_close(G.yaw)) aim.fire = 0;
    if (!aim.present && tic % 18 == 0 && !E.has_detour && E.has_plan && !urgent) {
        plan_step reached;
        if (collector_pick(&reached, tic, S.running ? 35 : 50, S.running && !G.chaingun ? 350 : 0)) {
            runner_detour(reached, tic, dist2(reached.aim.x, reached.aim.y, G.x, G.y));
            n = runner_step(G.x, G.y, tic);
            if (!n.has_look) n.look = G.yaw, n.has_look = 1;
        }
    }
    if (aim.present && aim.dist < 900 && G.ammo_now > 0) {      // stand and fight, sidestepping; only where there is floor
        float pages[2] = {tic / 25 % 2 ? 1 : -1, 0}, best[2] = {-1e9f, -1e9f};
        pages[1] = -pages[0];
        int risky = 0;
        for (int q = 0; q < 2; q++) {
            float r = (aim.look + 90 * pages[q]) * PI_F / 180;
            for (int i = 0; i < n_barrels_now; i++) {
                if (dist2(barrels_now[i].x, barrels_now[i].y, G.x, G.y) >= 160) continue;
                risky = 1;
                best[q] = MAX(best[q], (barrels_now[i].x - G.x) * cosf(r) + (barrels_now[i].y - G.y) * sinf(r));
            }
        }
        if (risky && best[1] < best[0]) pages[0] = pages[1], pages[1] = -pages[0];
        int here = grid_sector(G.x, G.y);
        n.has_move = 0, n.final = 0;
        for (int q = 0; q < 2; q++) {
            float r = (aim.look + 90 * pages[q]) * PI_F / 180, bx = G.x + 40 * cosf(r), by = G.y + 40 * sinf(r);
            if (grid_clear(G.x, G.y, bx, by, 12) && grid_no_drop(G.x, G.y, bx, by, F(here))
                && (!grid_hurts(grid_sector(bx, by)) || grid_hurts(here))) {
                n.has_move = 1, n.move = r * 180 / PI_F;
                break;
            }
        }
    }
    n = combat_retreat(n, aim);
    if (n.retreat) {
        if (!aim.present && n.has_move) n.look = n.move;
        facing.present = 0;
    }
    aim_dist = aim.present ? aim.dist : -1;
    a = steer(&n, aim.present ? &aim : &facing);
    if (may_run && !aim.present && !facing.present && !n.final && n.has_move && E.count) {
        pkt q = grid_centre(E.cells[MIN(E.look_i, E.count - 1)]);
        run_state = dist2(q.x, q.y, G.x, G.y) > 80 && fabsf(angle_diff(n.move, G.yaw)) < 20;    // straight ahead: run
    }
    a.run_state = run_state, a.weapon = weapon_change(0);
    return a;
}

void doomek_new_map(void)
{
    grid_build();
    runner_reset(), collector_reset(), combat_reset();
    G.tic = 0, stuck = 0, anchor = (pkt){1e9f, 1e9f}, anchor_since = 0, anchor_kills = 0, has_last = 0;
    barrel_shot_at = barrel_since = barrel_last = -999;
    stand_since = push_until = 0;
}

int doomek_stuck(void) { return stuck; }

void doomek_play(ticcmd_t *cmd)
{
    memset(cmd, 0, sizeof *cmd);
    read_state();
    int tic = G.tic;
    if (dist2(anchor.x, anchor.y, G.x, G.y) > 200 || G.kills > anchor_kills) anchor = (pkt){G.x, G.y}, anchor_since = tic, anchor_kills = G.kills;
    else if (tic - anchor_since > 35 * 40) stuck = 1;
    intent n = runner_step(G.x, G.y, tic);
    if (!n.has_look) n.look = G.yaw + (E.has_plan ? 0 : 90), n.has_look = 1;     // nowhere to go: look around
    combat_tic();
    aim_t aim = combat_stand(), b = {0};
    if (aim.present && G.ammo_now > 0) b = combat_barrel_near_enemy();
    buttons_t a = decide(n, b.present ? b : aim);
    if (G.in_hand == 5 && (G.bullets + G.shells || aim_dist < 250)) a.fire = 0;    // rocket launcher: never up close
    if (S.running) a = brake(a);
    cmd->forwardmove = a.ahead * (a.run_state ? 50 : 25);
    cmd->sidemove = a.side * (a.run_state ? 40 : 24);
    cmd->angleturn = (short)(int)(a.turn * (65536 / 360.0f));
    if (a.fire) cmd->buttons |= BT_ATTACK;
    if (a.press) cmd->buttons |= BT_USE;
    if (a.weapon) cmd->buttons |= BT_CHANGE | (a.weapon - 1) << BT_WEAPONSHIFT;
    if (doomek_log > 1 && G.tic % (doomek_log > 2 ? 3 : 35) == 0)
        logf_("(%.0f, %.0f, %.0f) sector %d, angle %.0f, hp %d, weapon %d, ammo %d+%d, target %d, step %d/%d %s%s, idx %d/%d, forward %d side %d%s%s", G.x, G.y, G.z, grid_sector(G.x, G.y),
             G.yaw, G.hp, G.in_hand, G.bullets, G.shells, aim_dist >= 0, E.plan_i, E.plan_n, E.has_detour ? "detour " : "", E.has_plan ? describe(E.has_detour ? &E.detour : &E.plan[E.plan_i]) : "-", E.idx, E.count, a.ahead, a.side, a.press ? " USE" : "", a.fire ? " FIRE" : "");
    G.tic++;
}

// --- the whole episode: new game, score screens, death, finale, and again ---

doomek_result doomek_stats = {.skill = 3};

#ifdef DOOMEK_PC
static int64_t clock_us(void) { return 0; }
#else
#include "esp_timer.h"
#define clock_us esp_timer_get_time
#endif
int doomek_us_sum, doomek_us_max, doomek_us_count;       // thinking time since the last readout (statistics on the board)

static void play_tic(ticcmd_t *cmd);
void doomek_ticcmd(ticcmd_t *cmd)
{
    int64_t t = clock_us();
    play_tic(cmd);
    int us = clock_us() - t;
    doomek_us_sum += us, doomek_us_count++, doomek_us_max = MAX(doomek_us_max, us);
}

static void play_tic(ticcmd_t *cmd)
{
    static int map_no, last_time, screen_state, since, stucks;
    memset(cmd, 0, sizeof *cmd);
    int state = !usergame || demoplayback ? -1 : gamestate == GS_LEVEL ? players[consoleplayer].playerstate == PST_DEAD ? -2 : GS_LEVEL : gamestate;
    if (state != screen_state) screen_state = state, since = 0;
    since++, doomek_stats.tics++;
    if (state == -1) {                                       // title screen or demo
        if (since == doomek_stats.title_delay + 1) {
            doomek_stats.tics = 0, doomek_stats.deaths = 0, map_no = 0;
            G_DeferedInitNew(doomek_stats.skill - 1, 1, 1);
        }
    } else if (state == GS_LEVEL) {
        if (gamemap != map_no || leveltime < last_time) {
            if (gamemap != map_no) stucks = 0;
            map_no = gamemap;
            int64_t t = clock_us();
            doomek_new_map();
            if (clock_us() != t) printf("DOOMEK grid: %d ms, %u KB\n", (int)((clock_us() - t) / 1000), (unsigned)(bot_mem_used() >> 10));
            printf("DOOMEK %d:%02d E1M%d health %d\n", doomek_stats.tics / 2100, doomek_stats.tics / 35 % 60, map_no, players[consoleplayer].health);
        }
        last_time = leveltime;
        doomek_play(cmd);
        if (doomek_stuck()) {                             // first a new plan; the second time restart the map with a pistol
            printf("DOOMEK %d:%02d stuck on E1M%d (%d, %d)\n", doomek_stats.tics / 2100, doomek_stats.tics / 35 % 60, map_no, (int)G.x, (int)G.y);
            doomek_stats.times_stuck++;
            if (stucks++ % 2 == 0) doomek_new_map();
            else players[consoleplayer].playerstate = PST_REBORN;
        }
    } else if (state == -2) {
        if (since == 1) {
            doomek_stats.deaths++, doomek_stats.deaths_on[map_no]++;
            printf("DOOMEK %d:%02d died on E1M%d (%d, %d)\n", doomek_stats.tics / 2100, doomek_stats.tics / 35 % 60, map_no, (int)G.x, (int)G.y);
        }
        if (since > 70 && since % 10 == 0) cmd->buttons = BT_USE;
    } else if (state == GS_INTERMISSION) {
        if (since > 35 * 4 && since % 35 == 0) cmd->buttons = BT_USE;
    } else if (state == GS_FINALE && since == 1) {
        doomek_stats.episodes++;
        printf("DOOMEK %d:%02d EPISODE FINISHED, deaths: %d\n", doomek_stats.tics / 2100, doomek_stats.tics / 35 % 60, doomek_stats.deaths);
    } else if (state == GS_FINALE && since == 35 * 75) {        // the ending text, then everything again
        doomek_stats.tics = 0, doomek_stats.deaths = 0, map_no = 0;
        G_DeferedInitNew(doomek_stats.skill - 1, 1, 1);
    }
}
