// Fighting and dodging.
#include "bot.h"

static const float RUN = 13;               // units per tic, strafing at a run
static struct { const mobj_t *mo; int32_t until; } given_up[64];
static int given_up_i;
static const mobj_t *target_mo, *run_target;
static int target_since;
pkt barrels_now[96];
int n_barrels_now;
static BIG struct { const mobj_t *mo; float x, y; int tic; } barrels_seen[96];
static int n_barrels_seen;

static int hitscan(const thing_t *o) { return o->mo->type == MT_POSSESSED || o->mo->type == MT_SHOTGUY || o->mo->type == MT_CHAINGUY; }
static int bites(const thing_t *o) { return o->mo->type == MT_SERGEANT || o->mo->type == MT_SHADOWS; }

int32_t given_up_until(const mobj_t *mo)
{
    for (int i = 0; i < 64; i++)
        if (given_up[i].mo == mo) return given_up[i].until;
    return -1;
}

static int in_sights(const thing_t *o)   // the centre of the screen is on the monster
{
    float r = angle_diff(angle_to(G.x, G.y, o->x, o->y), G.yaw) * (PI_F / 180), tz = cosf(r) * o->dist;
    return o->can_see && tz > 1 && fabsf(sinf(r) * o->dist) < (o->mo->radius >> 16) - tz / 160;
}

static aim_t aim_at(const thing_t *o) { return (aim_t){1, in_sights(o), angle_to(G.x, G.y, o->x, o->y), o->dist}; }

// --- line of sight based on the engine's current heights ---

int can_see(float ax, float ay, float bx, float by)
{
    crossing w[MAX_CROSSINGS];
    int n = grid_crossings(ax, ay, bx, by, w);
    if (n < 0) return 0;
    for (int i = 0; i < n; i++) {
        int s = w[i].from, t = w[i].to;
        if (MIN(C(s), C(t)) <= MAX(F(s), F(t))) return 0;
    }
    return 1;
}

static int can_see_eye(float ax, float ay, float bx, float by, float bz, float az)   // like P_CheckSight, but from any place
{
    crossing w[MAX_CROSSINGS];
    int n = grid_crossings(ax, ay, bx, by, w);
    if (n < 0) return 0;
    float eye = az + 42, low = bz - eye, high = bz + 56 - eye;
    for (int i = 0; i < n; i++) {
        int s = w[i].from, d = w[i].to;
        float f = MAX(F(s), F(d)), c = MIN(C(s), C(d)), t = w[i].t;
        if (c <= f) return 0;
        if (t > 0) {
            low = MAX(low, (f - eye) / t), high = MIN(high, (c - eye) / t);
            if (high <= low) return 0;
        }
    }
    return 1;
}

// --- barrels ---

static void barrels_refresh(void)            // a barrel that was hit leaves the list at once but explodes about 15 tics later
{
    for (int i = 0; i < G.n_barrels; i++) {
        int j = 0;
        while (j < n_barrels_seen && barrels_seen[j].mo != G.barrels[i].mo) j++;
        if (j == n_barrels_seen) {
            if (n_barrels_seen == 96) continue;
            n_barrels_seen++;
        }
        barrels_seen[j].mo = G.barrels[i].mo, barrels_seen[j].x = G.barrels[i].x, barrels_seen[j].y = G.barrels[i].y, barrels_seen[j].tic = G.tic;
    }
    n_barrels_now = 0;
    for (int j = 0; j < n_barrels_seen; j++)
        if (G.tic - barrels_seen[j].tic < 25) barrels_now[n_barrels_now++] = (pkt){barrels_seen[j].x, barrels_seen[j].y};
}

static int near_barrel(float x, float y, float r)
{
    for (int i = 0; i < n_barrels_now; i++)
        if (dist2(barrels_now[i].x, barrels_now[i].y, x, y) < r) return 1;
    return 0;
}

int barrel_too_close(float yaw)                // a barrel in the line of fire is close enough to hurt the shooter
{
    float c = cosf(yaw * PI_F / 180), z = sinf(yaw * PI_F / 180);
    for (int i = 0; i < n_barrels_now; i++) {
        float dx = barrels_now[i].x - G.x, dy = barrels_now[i].y - G.y, along = dx * c + dy * z;
        if (0 < along && along < 150 && fabsf(dy * c - dx * z) < 24) return 1;
    }
    return 0;
}

int barrel_would_hurt(float yaw, pkt *first_barrel, int *present)   // could a shot set off a barrel (directly or through its neighbours) that would hurt us
{
    float c = cosf(yaw * PI_F / 180), z = sinf(yaw * PI_F / 180), best = 1e9f;
    int group[96], n = 0;
    uint8_t in_group[96] = {0};
    for (int i = 0; i < n_barrels_now; i++) {
        float dx = barrels_now[i].x - G.x, dy = barrels_now[i].y - G.y, along = dx * c + dy * z, o = hypotf(dx, dy);
        if (!(0 < along && along < 800 && fabsf(dy * c - dx * z) < 26 + 0.05f * o)) continue;
        group[n++] = i, in_group[i] = 1;
        if (o < best) best = o, *first_barrel = barrels_now[i];
    }
    *present = n > 0;
    for (int q = 0; q < n; q++) {
        pkt a = barrels_now[group[q]];
        if (dist2(a.x, a.y, G.x, G.y) < 165) return 1;
        for (int i = 0; i < n_barrels_now; i++)
            if (!in_group[i] && dist2(a.x, a.y, barrels_now[i].x, barrels_now[i].y) < 140) group[n++] = i, in_group[i] = 1;
    }
    return 0;
}

// --- plain combat: choosing a visible monster ---

static int is_candidate(const thing_t *o) { return o->can_see && o->dist < 2240 && given_up_until(o->mo) <= G.tic; }

aim_t combat_stand(void)
{
    const thing_t *best = NULL;
    float best_r = 1e9f;
    for (int i = 0; i < G.n_monsters; i++) {
        const thing_t *o = &G.monsters[i];
        if (!is_candidate(o)) continue;
        if (o->mo == target_mo) { best = o; break; }        // stick to the current target
        float r = fabsf(angle_diff(angle_to(G.x, G.y, o->x, o->y), G.yaw));
        if (r < best_r) best_r = r, best = o;
    }
    if (!best) {
        target_mo = NULL;
        return (aim_t){0};
    }
    if (best->mo != target_mo) target_mo = best->mo, target_since = G.tic;
    else if (G.tic - target_since > 105 && best->dist >= 500) { // nothing after 3 s: leave it alone for 5 s
        given_up[given_up_i].mo = target_mo, given_up[given_up_i].until = G.tic + 175, given_up_i = (given_up_i + 1) % 64;
        target_mo = NULL;
        return (aim_t){0};
    }
    aim_t c = aim_at(best);
    c.fire &= G.ammo_now > 0;
    return c;
}

aim_t combat_barrel_near_enemy(void)          // a barrel next to an enemy and far from us
{
    int best = 0;
    aim_t c = {0};
    for (int i = 0; i < G.n_barrels; i++) {
        const thing_t *b = &G.barrels[i];
        if (!b->can_see || b->dist <= 190 || b->dist >= 900) continue;
        int how_many = 0;
        for (int j = 0; j < G.n_monsters; j++)
            how_many += is_candidate(&G.monsters[j]) && dist2(b->x, b->y, G.monsters[j].x, G.monsters[j].y) < 100;
        if (how_many > best) best = how_many, c = aim_at(b);
    }
    return c;
}

// --- hit, but nobody in sight ---

static int hp_attack, hp_retreat;            // previous health: kept separately for turning to the shooter and for the retreat
static const mobj_t *attacker;
static int attacker_until;

aim_t combat_who_shot_me(void)
{
    if (G.hp < hp_attack - 1 && !grid_hurts(grid_sector(G.x, G.y))) {
        const thing_t *best = NULL;
        for (int i = 0; i < G.n_monsters; i++) {
            const thing_t *o = &G.monsters[i];
            if (o->dist < 1000 && (!best || o->dist < best->dist) && can_see(G.x, G.y, o->x, o->y)) best = o;
        }
        if (best) attacker = best->mo, attacker_until = G.tic + 25;
    }
    if (G.tic < attacker_until)
        for (int i = 0; i < G.n_monsters; i++)
            if (G.monsters[i].mo == attacker) return (aim_t){1, 0, angle_to(G.x, G.y, G.monsters[i].x, G.monsters[i].y), 1e9f};
    return (aim_t){0};
}

// --- retreat behind a corner, the same way the bot came ---

static pkt trail[41], way_back[42];
static int n_trail, n_back, way_back_i, has_cover, wait_until, retreat_from;
static pkt cover;
static float steer_towards;

intent combat_retreat(intent n, aim_t aim)
{
    if (!n_trail || dist2(trail[n_trail - 1].x, trail[n_trail - 1].y, G.x, G.y) > 24) {
        if (n_trail == 41) memmove(trail, trail + 1, 40 * sizeof(pkt)), n_trail--;
        trail[n_trail++] = (pkt){G.x, G.y};
    }
    hp_attack = hp_retreat = G.hp;
    int how_many = 0;
    for (int i = 0; i < G.n_monsters; i++) how_many += is_candidate(&G.monsters[i]);
    if (!has_cover && G.tic > retreat_from && aim.present && (how_many >= 3 || (G.hp < 40 && how_many))) {
        int i = n_trail - 2;
        for (; i >= 0; i--) {
            pkt p = trail[i];
            if (near_barrel(p.x, p.y, 150)) continue;
            int watchers = 0;
            for (int j = 0; j < G.n_monsters && !watchers; j++)
                watchers = is_candidate(&G.monsters[j]) && can_see(p.x, p.y, G.monsters[j].x, G.monsters[j].y);
            if (watchers) continue;
            cover = p, has_cover = 1, n_back = way_back_i = 0;
            for (int j = n_trail - 1; j >= i; j--) way_back[n_back++] = trail[j];
            wait_until = G.tic + 35 * 8;
            break;
        }
        if (i < 0) retreat_from = G.tic + 35;
    }
    if (!has_cover) return n;
    if (aim.present) steer_towards = aim.look;
    if (G.tic > wait_until) {
        has_cover = 0, retreat_from = G.tic + 35 * 5;
        return n;
    }
    while (way_back_i < n_back - 1 && (dist2(way_back[way_back_i].x, way_back[way_back_i].y, G.x, G.y) < 20
                                          || grid_clear(G.x, G.y, way_back[way_back_i + 1].x, way_back[way_back_i + 1].y, 12))) way_back_i++;
    int present = dist2(cover.x, cover.y, G.x, G.y) < 20;
    if (present && !aim.present) wait_until = MIN(wait_until, G.tic + 35 * 3);
    return (intent){.has_move = !present, .move = angle_to(G.x, G.y, way_back[way_back_i].x, way_back[way_back_i].y), .has_look = 1, .look = steer_towards, .retreat = 1};
}

// --- fighting on the move: every 3 tics it scores 16 directions ---

typedef struct { int has_move, has_bad, since, bad_until, n; float move, bad_dir; struct { int tic; float x, y; } trail[10]; } run_state;
static run_state RUN_MAIN, RUN_BARON, RUN_DEMON;
static int demon_seen_at;
mobj_t *combat_wanted;
int combat_seen_at;

static void run_check_stuck(run_state *b)          // running but not moving: rule this direction out for half a second
{
    int j = 0;
    for (int i = 0; i < b->n; i++)
        if (G.tic - b->trail[i].tic <= 8) b->trail[j++] = b->trail[i];
    b->n = j;
    b->trail[b->n].tic = G.tic, b->trail[b->n].x = G.x, b->trail[b->n++].y = G.y;
    if (b->has_move && G.tic - b->trail[0].tic == 8 && dist2(b->trail[0].x, b->trail[0].y, G.x, G.y) < 20)
        b->has_bad = 1, b->bad_dir = b->move, b->bad_until = G.tic + 18, b->n = 0;
    else if (G.tic > b->bad_until) b->has_bad = 0;
}

typedef struct { float x, y, vx, vy; } shot_t;
static float dist_to_loop(float x, float y)    // E1M8: the loop around the podium; in the arms of the star the barons corner the player
{
    static const pkt P[6] = {{90, 2700}, {110, 3000}, {416, 3150}, {730, 3000}, {750, 2700}, {416, 2550}};
    float best = 1e9f;
    for (int i = 0; i < 6; i++) {
        pkt a = P[i], b = P[(i + 1) % 6];
        float dx = b.x - a.x, dy = b.y - a.y, t = ((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy);
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        best = MIN(best, dist2(x, y, a.x + t * dx, a.y + t * dy));
    }
    return best;
}

int combat_keep_distance(int baron, float reach, float way, int has_way, int *has_move, float *move, aim_t *aim)
{
    run_state *b = baron ? &RUN_BARON : &RUN_DEMON;
    float too_close = baron ? 380 : 200, too_far = baron ? 750 : 600;
    const thing_t *alive[MAX_THINGS], *best = NULL, *best_v = NULL;
    int n = 0, n_visible = 0;
    for (int i = 0; i < G.n_monsters; i++) {
        const thing_t *o = &G.monsters[i];
        if (baron ? o->mo->type != MT_BRUISER : !bites(o) || o->dist >= reach) continue;
        alive[n++] = o;
        if (!best || o->dist < best->dist) best = o;
        if (!can_see(G.x, G.y, o->x, o->y)) continue;
        n_visible++;
        if (!best_v || o->dist < best_v->dist) best_v = o;
    }

    int *seen_at = baron ? &combat_seen_at : &demon_seen_at;
    if (n_visible) *seen_at = G.tic;
    else if (!n || G.tic - *seen_at > (baron ? 70 : 10)) {
        b->has_move = 0;
        if (baron) combat_wanted = best ? best->mo : NULL;
        return 0;
    }
    run_check_stuck(b);
    if (G.tic - b->since >= 3) {
        b->since = G.tic;
        float best_o = -1e8f, best_r = 0, here = F(grid_sector(G.x, G.y));
        int present = 0;
        for (int i = 0; i < 16; i++) {
            float r = PI_F * i / 8, c = cosf(r), d = sinf(r), w = 0, dl = 130, px, py;
            for (;;) {
                px = G.x + dl * c, py = G.y + dl * d;
                if (grid_clear(G.x, G.y, px, py, 12) && grid_no_drop(G.x, G.y, px, py, MIN(here, 0))) break;
                if (dl < 100) { dl = 0; break; }
                dl = 60, w = -60;
            }
            if (!dl) continue;
            for (int j = 0; j < G.n_shots; j++) {
                const thing_t *k = &G.shots[j];
                if (k->mo->type != MT_BRUISERSHOT || (!k->vx && !k->vy)) continue;
                for (int t = 1; t < 26; t += 2) {
                    float s = MIN(t * RUN, dl), o = MAX(fabsf(G.x + c * s - k->x - k->vx * t), fabsf(G.y + d * s - k->y - k->vy * t));
                    if (o >= 44) continue;
                    w -= 200 + 3 * (44 - o) + 200.0f / t;
                    break;
                }
            }
            float dist = 1e9f;
            int visible = 0;
            for (int j = 0; j < n; j++) {
                dist = MIN(dist, dist2(px, py, alive[j]->x, alive[j]->y));
                visible = visible || can_see(px, py, alive[j]->x, alive[j]->y);
            }
            w -= MAX(0, too_close - dist) * 0.6f + MAX(0, 200 - dist) * 2 + MAX(0, dist - too_far) * 0.2f;
            w += 10 * MIN(8, grid_room(px, py));
            if (near_barrel(px, py, 200)) w -= 300;
            if (baron) w -= 0.6f * MAX(0, dist_to_loop(px, py) - 100);
            if (has_way) w += 80 * cosf(r - way);
            if (visible) w += 60;
            if (b->has_move) w += 25 * cosf(r - b->move);
            if (b->has_bad && cosf(r - b->bad_dir) > 0.8f) w -= 200;
            if (w > best_o) best_o = w, best_r = r, present = 1;
        }
        b->has_move = present, b->move = best_r;
    }
    const thing_t *o = best_v ? best_v : best;
    *aim = aim_at(o), *has_move = b->has_move, *move = b->move * 180 / PI_F;
    return 1;
}

int combat_on_the_run(float way, int has_way, int has_ammo, int urgent, int *has_move, float *move, aim_t *aim)
{
    run_state *b = &RUN_MAIN;
    static BIG const thing_t *visible[MAX_THINGS];
    static BIG pkt behind_bars[MAX_THINGS];
    static shot_t shots[64];
    int n = 0, nk = 0, nz = 0, gunner_present = 0;
    crossing w_[MAX_CROSSINGS];
    for (int i = 0; i < G.n_monsters; i++) {
        const thing_t *o = &G.monsters[i];
        if (o->dist >= 1200) continue;
        if (can_see_eye(G.x, G.y, o->x, o->y, o->z, G.z) || (o->can_see && grid_crossings(G.x, G.y, o->x, o->y, w_) >= 0))
            visible[n++] = o, gunner_present |= hitscan(o);
        else if (o->can_see && o->dist < 400) behind_bars[nz++] = (pkt){o->x, o->y};
    }
    for (int i = 0; i < G.n_shots; i++) {
        const thing_t *k = &G.shots[i];
        if ((!k->vx && !k->vy) || k->dist >= 700) continue;
        for (int t = 0; t < 40; t += 4)
            if (MAX(fabsf(G.x - k->x - k->vx * t), fabsf(G.y - k->y - k->vy * t)) < 150) {
                shots[nk++] = (shot_t){k->x, k->y, k->vx, k->vy};
                break;
            }
    }
    if (!n && !nk) {
        b->has_move = 0, run_target = NULL;
        return 0;
    }
    int here_sec = grid_sector(G.x, G.y);
    float weight = urgent ? 200 : !n || !has_ammo ? 90 : gunner_present ? 10 : 40;
    if (gamemap == 5 && grid_hurts(here_sec)) weight = MAX(weight, 120);   // in nukage stick to the route
    run_check_stuck(b);
    if (G.tic - b->since >= 3) {
        b->since = G.tic;
        float best_o = -1e8f, best_r = 0, here = MAX(G.z, F(here_sec));
        int best_i = -2;
        for (int i = -1; i < 16; i++) {
            float r = PI_F * i / 8, c = 0, d = 0, dl = 0, w = -20, px = G.x, py = G.y;
            if (i >= 0) {
                c = cosf(r), d = sinf(r), dl = 130, w = 0;
                for (;;) {
                    px = G.x + dl * c, py = G.y + dl * d;
                    if (grid_clear(G.x, G.y, px, py, 12) && grid_no_drop(G.x, G.y, px, py, here)) break;
                    if (dl < 100) { dl = 0; break; }
                    dl = 60, w = -30;
                }
                if (!dl) continue;
            }
            for (int j = 0; j < nk; j++)
                for (int t = 1; t < 30; t += 2) {
                    float s = MIN(t * RUN, dl), o = MAX(fabsf(G.x + c * s - shots[j].x - shots[j].vx * t), fabsf(G.y + d * s - shots[j].y - shots[j].vy * t));
                    if (o >= 40) continue;
                    w -= 80 + 2 * (40 - o) + 100.0f / t;
                    break;
                }
            int gunners = 0, enemies_seen = 0;
            for (int j = 0; j < n; j++) {
                const thing_t *o = visible[j];
                float dist = dist2(px, py, o->x, o->y);
                w -= bites(o) ? MAX(0, 180 - dist) * 1.5f : MAX(0, 300 - dist) * 0.25f;
                if (can_see_eye(px, py, o->x, o->y, o->z, F(grid_sector(px, py)))) enemies_seen++, gunners += hitscan(o);
            }
            for (int j = 0; j < nz; j++) w -= MAX(0, 260 - dist2(px, py, behind_bars[j].x, behind_bars[j].y)) * 0.4f;
            w += (enemies_seen ? 40 : 0) - 30 * MAX(0, gunners - 1) + 4 * MIN(8, grid_room(px, py));
            if (near_barrel(px, py, 165)) w -= n ? 300 : 60;
            if (grid_hurts(grid_sector(px, py))) w -= 60;
            if (i >= 0) {
                if (has_way) w += weight * cosf(r - way);
                if (b->has_move) w += 25 * cosf(r - b->move);
                if (b->has_bad && cosf(r - b->bad_dir) > 0.8f) w -= 200;
            }
            if (w > best_o) best_o = w, best_r = r, best_i = i;
        }
        b->has_move = best_i >= 0, b->move = best_r;
    }
    *aim = (aim_t){0};
    if (n) {
        const thing_t *best = NULL;
        float best_g = -1;
        for (int i = 0; i < n; i++) {
            const thing_t *o = visible[i];
            float dl = MAX(60, o->dist), g = hitscan(o) ? 3 : bites(o) ? (dl < 250 ? 3 : 0.8f) : 1.5f;
            g = g / dl * (o->mo == run_target ? 1.5f : 1) * (o->can_see ? 1.3f : 1);
            if (g > best_g) best_g = g, best = o;
        }
        run_target = best->mo;
        *aim = aim_at(best);
    }
    *has_move = b->has_move, *move = b->move * 180 / PI_F;
    return 1;
}

void combat_tic(void) { barrels_refresh(); }

void combat_reset(void)
{
    memset(given_up, 0, sizeof given_up);
    memset(&RUN_MAIN, 0, sizeof(run_state)), memset(&RUN_BARON, 0, sizeof(run_state)), memset(&RUN_DEMON, 0, sizeof(run_state));
    RUN_MAIN.since = RUN_BARON.since = RUN_DEMON.since = -99;
    given_up_i = target_since = n_barrels_seen = n_barrels_now = n_trail = has_cover = 0;
    wait_until = retreat_from = attacker_until = -1;
    hp_attack = hp_retreat = 100;
    target_mo = run_target = attacker = NULL, combat_wanted = NULL, combat_seen_at = demon_seen_at = -99;
}
