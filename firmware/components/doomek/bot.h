// Shared by runner.c, combat.c and bot.c.
#ifndef BOT_H
#define BOT_H
#include "grid.h"

typedef struct {
    int has_move, has_look;
    float move, look;                      // degrees
    int press, final, retreat;
} intent;
typedef struct { int present, fire; float look, dist; } aim_t;
typedef struct { mobj_t *mo; float x, y, z, vx, vy, dist; int num, can_see; } thing_t;    // can_see: on the screen, within the field of view

#define MAX_THINGS 192
typedef struct {
    int tic;
    float x, y, z, yaw;
    int hp, armour, kills, bullets, shells, shotgun, chaingun, in_hand, ammo_now;
    thing_t monsters[MAX_THINGS], shots[64], barrels[96], things[MAX_THINGS];
    int n_monsters, n_shots, n_barrels, n_things;
} game_state;
extern game_state G;

// runner.c
typedef struct {
    mask keys, met, withdrawn;
    int32_t temp_until[64], open_since[64];
    int plan_n, plan_i, has_plan;
    plan_step plan[48], detour;
    int has_detour, detour_since;
    float detour_limit;
    int cells[3000], count, idx, look_i;      // route
    int in_place, route_since, wiggle, wiggles, still_for, used_at, no_route_at, step_since, replans;
    int has_prev, wait_since;
    float ox, oy;
    int has_stuck_pos;
    pkt stuck_pos;
} runner_t;
extern runner_t E;
void runner_reset(void);
intent runner_step(float x, float y, int tic);
int runner_urgent(int tic);
int runner_start(float x, float y);
void runner_detour(plan_step k, int tic, float dist);
int collector_pick(plan_step *k, int tic, int min_wound, int farthest);
void collector_reset(void);

// combat.c
void combat_reset(void);
void combat_tic(void);                       // refreshes the list of barrels
aim_t combat_stand(void);
aim_t combat_barrel_near_enemy(void);
aim_t combat_who_shot_me(void);
intent combat_retreat(intent n, aim_t aim);
int combat_on_the_run(float way, int has_way, int has_ammo, int urgent, int *has_move, float *move, aim_t *aim);    // 0 = nobody to fight
int combat_keep_distance(int baron, float reach, float way, int has_way, int *has_move, float *move, aim_t *aim);
extern mobj_t *combat_wanted;
extern int combat_seen_at;
int barrel_too_close(float yaw);
int barrel_would_hurt(float yaw, pkt *first_barrel, int *present);
int can_see(float ax, float ay, float bx, float by);
extern pkt barrels_now[96];
extern int n_barrels_now;
extern int32_t given_up_until(const mobj_t *mo);
void logf_(const char *f, ...) __attribute__((format(printf, 1, 2)));
const char *describe(const plan_step *k);
#endif
