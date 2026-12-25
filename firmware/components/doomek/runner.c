// Leads the bot through the steps of the plan and picks things up on the way.
#include <stdio.h>
#include "bot.h"
#include "doomek.h"

BIG runner_t E;
#define UNTIL(w) (E.temp_until[w])
static const intent IDLE;

static int is_temporary(int sp) { return sp == 62 || sp == 63 || sp == 88 || sp == 90; }
static int is_switch(int w) { return S.cond[w].type_ == C_BOSS || (S.cond[w].type_ >= C_LOWER && S.cond[w].type_ <= C_LIFT); }

const char *describe(const plan_step *k)
{
    static char b[2][64];
    static int i;
    static const char *R[] = {"use", "cross", "key", "supply", "boss", "exit", "teleport", "item"};
    static const char *T[] = {"boss", "doors", "key", "lower", "open", "raise", "stairs", "lift", "supply"};
    i ^= 1;
    if (k->cond >= 0) snprintf(b[i], 64, "%s %d (%s %d)", R[k->kind], k->line, T[S.cond[k->cond].type_], S.cond[k->cond].nr);
    else snprintf(b[i], 64, "%s (%.0f, %.0f)", R[k->kind], k->aim.x, k->aim.y);
    return b[i];
}

void runner_reset(void)
{
    memset(&E, 0, sizeof E);
    E.used_at = E.no_route_at = -999;
    E.wait_since = -1;
    for (int w = 0; w < 64; w++) E.open_since[w] = -1;
}

static void drop_route(void) { E.count = 0; }

void runner_detour(plan_step k, int tic, float dist)
{
    E.detour = k, E.has_detour = 1, E.detour_since = tic, drop_route();
    E.detour_limit = 35 * (12 + dist / 100);
}

int runner_start(float x, float y)       // on an edge the player's centre may hang over a drop: take the nearest cell at the player's height
{
    int k = grid_nearest(x, y), best = k;
    if (F(S.sec[k]) >= G.z - STEP_HEIGHT) return k;
    float best_o = 1e9f;
    for (int a = -2; a <= 2; a++)
        for (int b = -2; b <= 2; b++) {
            int q = grid_cell(x + a * CELL, y + b * CELL);
            if (q < 0 || F(S.sec[q]) < G.z - STEP_HEIGHT) continue;
            pkt p = grid_centre(q);
            float o = dist2(p.x, p.y, x, y);
            if (o < best_o) best_o = o, best = q;
        }
    return best;
}

static void notice_changes(void)                  // lines crossed by accident: if the effect is visible, the condition is met
{
    for (int w = 4; w < S.n_conds; w++) {
        if (!is_switch(w) || E.met & BIT(w)) continue;
        int temporary = 0, reached = 0, yes = 1;
        for (int i = 0; i < S.cond[w].n_lines; i++) temporary |= is_temporary(S.spec[S.cond[w].lines_of[i]]);
        if (temporary) continue;
        for (int i = 0; i < S.cond[w].n_sectors; i++) {
            int s = S.cond[w].secs[i];
            for (int j = 0; j < S.n_options[s]; j++) {
                option_t *o = &S.options[s * MAX_OPTIONS + j];
                if (o->cond != w) continue;
                reached = 1;
                yes &= F(s) == o->f && C(s) == o->c && (F(s) != S.f0[s] || C(s) != S.c0[s]);
            }
        }
        if (reached && yes) E.met |= BIT(w), grid_make_permanent(w);
    }
}

static mask active(int tic)
{
    notice_changes();
    mask m = BIT(0) | E.keys | E.met;
    for (int w = 0; w < S.n_conds; w++)
        if (tic < UNTIL(w)) m |= BIT(w);
    return m;
}

static void make_plan(float x, float y, int tic)
{
    notice_changes();
    E.plan_n = grid_plan(runner_start(x, y), E.keys | E.met, E.plan, 48);
    E.plan_i = 0, E.has_plan = E.plan_n > 0;
    E.replans++;
    drop_route();
    logf_("plan: %s", E.has_plan ? "" : "NO WAY");
    for (int i = 0; i < E.plan_n; i++) logf_("   %d. %s", i + 1, describe(&E.plan[i]));
}

static int make_route(float x, float y, int tic, const plan_step *c)
{
    mask a = active(tic) | S.onsite_conds;
    grid_tic = tic;
    int st = runner_start(x, y);
    grid_flood(&Z1, st, a, FAR_AWAY, c->cell, 2, NULL, 0);
    if (Z1.from[c->cell] == 255) {
        memset(grid_avoid, 0, numsectors * sizeof(int32_t));
        grid_flood(&Z1, st, a, FAR_AWAY, c->cell, 0, NULL, 0);
        if (Z1.from[c->cell] == 255) return 0;
    }
    E.count = grid_path(&Z1, c->cell, E.cells, 2999);
    if (c->beyond >= 0) E.cells[E.count++] = c->beyond;
    E.idx = 0, E.look_i = 1, E.wait_since = -1, E.in_place = 0, E.route_since = tic, E.wiggles = 0;
    return 1;
}

static void record_step(const plan_step *k, int tic)
{
    if (k->kind == S_KEY) E.keys |= BIT(k->cond);
    else if (k->kind == S_SUPPLY) E.met |= BIT(k->cond);
    else if (k->kind != S_BOSS && is_temporary(S.spec[k->line])) UNTIL(k->cond) = tic + 35 * 5;
    else E.met |= BIT(k->cond), grid_make_permanent(k->cond);
}

int runner_urgent(int tic)                // it has just triggered a door or lift that will soon return
{
    for (int w = 0; w < S.n_conds; w++)
        if (tic < UNTIL(w)) return 1;
    return 0;
}

static int is_met(const plan_step *k, float x, float y)
{
    if (k->kind == S_KEY || k->kind == S_SUPPLY) return fabsf(x - k->aim.x) < 34 && fabsf(y - k->aim.y) < 34;
    if (k->kind == S_EXIT || k->kind == S_TELEPORT || k->cond < 0) return 0;
    for (int i = 0; i < S.cond[k->cond].n_sectors; i++) {
        int s = S.cond[k->cond].secs[i];
        const option_t *o = &S.options[s * MAX_OPTIONS + S.skip_initial[s]];
        if (o->f != F(s) || o->c != C(s)) return 1;
    }
    return 0;
}

static void watch_doors(int tic)            // since when the self-closing doors (line type 90) have been open
{
    for (int w = 0; w < S.n_conds; w++) {
        if (!(S.self_closing & BIT(w))) continue;
        int closed = 1;
        for (int i = 0; i < S.cond[w].n_sectors; i++) {
            int s = S.cond[w].secs[i];
            closed &= F(s) == S.f0[s] && C(s) == S.c0[s];
        }
        if (closed) E.open_since[w] = -1;
        else if (E.open_since[w] < 0) E.open_since[w] = tic;
    }
}

static int accomplished(int cond)                // all sectors of the condition are at their final height
{
    if (!(E.met & BIT(cond))) return 0;
    for (int i = 0; i < S.cond[cond].n_sectors; i++) {
        int s = S.cond[cond].secs[i], yes = 0;
        for (int j = 0; j < S.n_options[s]; j++) {
            option_t *o = &S.options[s * MAX_OPTIONS + j];
            yes |= o->cond == cond && o->f == F(s) && o->c == C(s);
        }
        if (!yes) return 0;
    }
    return 1;
}

static int press(int tic)
{
    if (tic - E.used_at <= 70) return 0;      // using an opening door again closes it
    E.used_at = tic;
    return 1;
}

static int crossed_line(const plan_step *c, float x, float y)       // it has crossed any of the lines that trigger the same condition
{
    crossing w[MAX_CROSSINGS];
    if (c->kind != S_CROSS || c->cond < 0 || !E.has_prev || dist2(E.ox, E.oy, x, y) > 64) return 0;
    int n = grid_crossings(E.ox, E.oy, x, y, w);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < S.cond[c->cond].n_lines; j++)
            if (S.cond[c->cond].lines_of[j] == w[i].line) return 1;
    return 0;
}

static intent go(float k) { return (intent){.has_move = 1, .has_look = 1, .move = k, .look = k}; }

static intent unstick(float k, float x, float y, int tic, intent n)
{
    if (E.has_stuck_pos && dist2(x, y, E.stuck_pos.x, E.stuck_pos.y) < 0.5f) E.still_for++;
    else E.still_for = 0;
    E.has_stuck_pos = 1, E.stuck_pos = (pkt){x, y};
    if (E.still_for > 8 && !E.wiggle) {
        E.wiggle = tic / 50 % 2 ? 12 : -12;
        if (++E.wiggles >= 4 && tic - E.route_since > 35) drop_route();
    }
    if (E.wiggle) {
        n.move = n.look = k + (E.wiggle > 0 ? -90 : 90), n.has_move = n.has_look = 1;
        E.wiggle += E.wiggle > 0 ? -1 : 1;
    }
    return n;
}

static int facing_switch(const plan_step *c, float x, float y)     // in front of the switch, within its width and within reach
{
    const line_t *l = &lines[c->line];
    float ax = l->v1->x >> 16, ay = l->v1->y >> 16, dx = l->dx >> 16, dy = l->dy >> 16, dl = hypotf(dx, dy);
    float along = ((x - ax) * dx + (y - ay) * dy) / dl, in_front = -(dx * (y - ay) - dy * (x - ax)) / dl;
    return 0 < in_front && in_front < 60 && 4 < along && along < dl - 4;
}

static int manual_or_use(int sp, int *is_use)
{
    *is_use = sp == 7 || sp == 18 || sp == 20 || sp == 23 || sp == 61 || sp == 62 || sp == 63 || sp == 70 || sp == 103;
    return *is_use || sp == 1 || sp == 31 || sp == 117 || sp == 118 || sp == 26 || sp == 32 || sp == 27 || sp == 34 || sp == 28 || sp == 33;
}

static intent wait_at(crossing b, float x, float y, int tic)
{
    if (E.wait_since < 0) E.wait_since = tic;
    int count = tic - E.wait_since, sp = S.spec[b.line], use_only, pressed = manual_or_use(sp, &use_only);
    const line_t *l = &lines[b.line];
    float ax = l->v1->x >> 16, ay = l->v1->y >> 16, dx = l->dx >> 16, dy = l->dy >> 16, dl2 = MAX(1, dx * dx + dy * dy);
    float edge = MIN(0.5f, 20 / sqrtf(dl2)), t = ((x - ax) * dx + (y - ay) * dy) / dl2;   // not at the very corner: there the use key hits the wall
    t = MAX(edge, MIN(1 - edge, t));
    float px = ax + t * dx, py = ay + t * dy, k = angle_to(x, y, px, py), dist = dist2(px, py, x, y);
    intent n = {.has_move = dist > (pressed ? 30 : 40), .move = k, .has_look = 1, .look = k};
    intent stand_still = {.has_look = 1, .look = k};
    n.press = pressed && dist < 60 && press(tic);
    if (n.press && doomek_log > 1) logf_("presses line %d (%d), %d (%d, %d) -> %d (%d, %d), waiting %d", b.line, sp, b.from, F(b.from), C(b.from), b.to, F(b.to), C(b.to), count);
    int here = grid_sector(x, y), on_lift = 0;
    for (int i = S.skip_initial[here]; i < S.n_options[here]; i++) {
        int w = S.options[here * MAX_OPTIONS + i].cond;
        on_lift |= w >= 0 && S.cond[w].type_ == C_LIFT;
    }
    if (on_lift && !pressed && count > 35 * 4 && count % 70 < 50) {    // the corner of the lift catches the low ceiling next to it (E1M9): go to the middle
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (int i = 0; i < sectors[here].linecount; i++)
            for (int j = 0; j < 2; j++) {
                const vertex_t *v = j ? sectors[here].lines[i]->v2 : sectors[here].lines[i]->v1;
                float vx = v->x >> 16, vy = v->y >> 16;
                x0 = MIN(x0, vx), x1 = MAX(x1, vx), y0 = MIN(y0, vy), y1 = MAX(y1, vy);
            }
        float sx = (x0 + x1) / 2, sy = (y0 + y1) / 2;
        if (dist2(sx, sy, x, y) > 6) return go(angle_to(x, y, sx, sy));
        n.has_move = 0;
    }
    int limit = pressed || on_lift ? 35 * 12 : 35 * 5, d = b.to;
    if (S.running && use_only) limit = 35 * 3;
    mask options_d = 0;
    for (int i = S.skip_initial[d]; i < S.n_options[d]; i++)
        if (S.options[d * MAX_OPTIONS + i].cond >= 0) options_d |= BIT(S.options[d * MAX_OPTIONS + i].cond);
    if (!pressed && !on_lift && count > 15 && !grid_avoid[d] && options_d & E.met) {
        mask disproved = options_d & E.met & ~E.withdrawn;
        if (!S.pillar[d] && disproved && F(d) == S.f0[d] && C(d) == S.c0[d]) {
            logf_("sector %d (%d, %d) never moved, starting over", d, F(d), C(d));
            E.met &= ~disproved, E.withdrawn |= disproved;
            for (int w = 0; w < S.n_conds; w++)
                if (disproved & BIT(w))
                    for (int i = 0; i < S.cond[w].n_sectors; i++) S.skip_initial[S.cond[w].secs[i]] = 0;
            E.wait_since = -1, E.has_plan = 0, drop_route();
            return stand_still;
        }
        logf_("sector %d (%d, %d) moved back, avoiding it", d, F(d), C(d));
        grid_avoid[d] = tic + 35 * 40;   // E1M5: the pillars in the nukage keep sinking and coming back
        E.wait_since = -1, drop_route();
        return stand_still;
    }
    if (count > limit) {
        grid_avoid[d] = 0, E.wait_since = -1;
        int cond = -1;
        for (int q = 0; q < 2 && cond < 0; q++) {
            int s = q ? b.from : d;
            for (int i = S.skip_initial[s]; i < S.n_options[s] && cond < 0; i++) {
                int w = S.options[s * MAX_OPTIONS + i].cond;
                if (w >= 0 && is_switch(w)) cond = w;
            }
        }
        if (cond >= 0 && !E.has_detour) {
            plan_step stp;
            float cost;
            grid_flood(&Z1, grid_nearest(x, y), active(tic) & ~BIT(cond), FAR_AWAY, -1, 0, NULL, 0);
            if (grid_trigger(cond, &Z1, &stp, &cost)) {
                E.detour = stp, E.has_detour = 1, E.detour_since = tic, drop_route();
                logf_("detour: %s, standing at (%.0f, %.0f), blocked by line %d", describe(&stp), x, y, b.line);
                return stand_still;
            }
        }
        logf_("stuck before line %d (%d), %d (%d, %d) -> %d (%d, %d)", b.line, sp, b.from, F(b.from), C(b.from), d, F(d), C(d));
        E.has_detour = 0, E.has_plan = 0;
    }
    return n;
}

static intent runner_tick(float x, float y, int tic);
intent runner_step(float x, float y, int tic)
{
    intent n = runner_tick(x, y, tic);
    E.has_prev = 1, E.ox = x, E.oy = y;
    return n;
}

static intent runner_tick(float x, float y, int tic)
{
    if (!E.has_plan && tic - E.no_route_at < 35) return IDLE;
    int here = grid_sector(x, y);
    if (S.boss && S.sec_special[here] == 11) return IDLE;        // the final room: nothing left but to wait
    if (!E.has_plan || tic - E.step_since > 35 * 90) {
        E.step_since = tic;
        make_plan(x, y, tic);
        if (!E.has_plan) E.no_route_at = tic;
    }
    watch_doors(tic);
    plan_step *p = &E.plan[E.plan_i];
    // door opened early by accident: wait on dry ground until it closes, then open it again (E1M9)
    if (E.has_plan && p->kind == S_CROSS && E.open_since[p->cond] >= 0 && tic - E.open_since[p->cond] > 35
        && tic - E.open_since[p->cond] < 35 * 12 && !grid_hurts(here)) return IDLE;
    while (E.has_plan && is_met(&E.plan[E.plan_i], x, y)) {
        record_step(&E.plan[E.plan_i], tic);
        logf_("done: %s", describe(&E.plan[E.plan_i]));
        if (++E.plan_i >= E.plan_n) E.has_plan = 0;
        drop_route(), E.has_detour = 0, E.step_since = tic;
    }
    if (!E.has_plan) return IDLE;
    if (S.running && E.has_detour && E.detour.kind == S_USE && is_met(&E.detour, x, y))
        record_step(&E.detour, tic), E.has_detour = 0, drop_route();          // the lift is already moving
    if (E.has_detour && (E.detour.kind == S_USE || E.detour.kind == S_CROSS) && accomplished(E.detour.cond))
        E.has_detour = 0, drop_route();       // the floor took longer than the bot waited (E1M3): do not go back to the switch
    plan_step aim = E.has_detour ? E.detour : E.plan[E.plan_i];
    if (crossed_line(&aim, x, y)) {          // at speed it flies over the line next to the chosen spot (E1M4)
        record_step(&aim, tic);
        if (E.has_detour) E.has_detour = 0;
        else {
            logf_("crossed: %s", describe(&aim));
            if (++E.plan_i >= E.plan_n) E.has_plan = 0;
            E.step_since = tic;
        }
        drop_route();
        return IDLE;
    }
    if (!E.count && !make_route(x, y, tic, &aim)) {
        logf_("no route to: %s", describe(&aim));
        E.has_detour = 0, E.has_plan = 0, E.no_route_at = tic - (S.running ? 30 : 0);
        return IDLE;
    }
    int best = E.idx;
    float best_o = 1e9f;
    for (int i = E.idx; i < MIN(E.count, E.idx + 25); i++) {
        pkt q = grid_centre(E.cells[i]);
        float o = dist2(q.x, q.y, x, y);
        if (o < best_o) best_o = o, best = i;
    }
    E.idx = best;
    int at_end = E.idx >= E.count - 2;
    if (best_o > 48 && tic - E.route_since > 35) {              // fell off, strayed or was pushed away
        drop_route();
        return IDLE;
    }
    int there = S.sec[E.cells[E.idx]];
    if (F(there) - MAX(G.z, F(here)) > STEP_HEIGHT && tic % 35 == 0) {     // G.z: on the edge of a lift the player's centre may already hang over the pit (E1M5)
        int on_route = 0;
        for (int i = MAX(0, E.idx - 4); i < MIN(E.count, E.idx + 5); i++) on_route |= S.sec[E.cells[i]] == here;
        if (!on_route) {
            logf_("fell off the route onto sector %d, finding a new one", here);
            drop_route();
            return IDLE;
        }
    }
    pkt last_pt = grid_centre(E.cells[E.count - 1]);
    if (at_end && (aim.kind == S_USE || aim.kind == S_EXIT)) {
        if (dist2(last_pt.x, last_pt.y, x, y) > 14 && !E.in_place && !facing_switch(&aim, x, y)) {     // first stand right in front of it
            float k = angle_to(x, y, last_pt.x, last_pt.y);
            return unstick(k, x, y, tic, go(k));
        }
        E.in_place = 1;
        intent n = go(angle_to(x, y, aim.aim.x, aim.aim.y));
        n.press = press(tic), n.final = 1;
        return n;
    }
    if (aim.kind == S_ITEM && (MAX(fabsf(x - aim.aim.x), fabsf(y - aim.aim.y)) < 34 || tic - E.detour_since > E.detour_limit)) {
        E.has_detour = 0, drop_route();
        return IDLE;
    }
    if (at_end && aim.kind == S_BOSS) return IDLE;
    if (at_end && (aim.kind == S_KEY || aim.kind == S_ITEM || aim.kind == S_SUPPLY || aim.kind == S_TELEPORT)) {
        float k = angle_to(x, y, aim.aim.x, aim.aim.y);
        return unstick(k, x, y, tic, go(k));
    }
    if (at_end && aim.kind == S_CROSS) {
        pkt a = grid_centre(aim.cell);
        crossing w[MAX_CROSSINGS];
        int n = grid_crossings(a.x, a.y, x, y, w), past_line = 0;
        for (int i = 0; i < n; i++) past_line |= w[i].line == aim.line;
        float o = dist2(last_pt.x, last_pt.y, x, y);
        if (o < 10 && !past_line) {                          // just short of the line (E1M6): one more step
            float k = angle_to(a.x, a.y, last_pt.x, last_pt.y);
            return unstick(k, x, y, tic, go(k));
        }
        if (past_line && o < 24) {
            record_step(&aim, tic);
            if (E.has_detour) E.has_detour = 0;
            else {
                logf_("crossed: %s", describe(&aim));
                if (++E.plan_i >= E.plan_n) E.has_plan = 0;
            }
            drop_route();
            return IDLE;
        }
        float k = angle_to(x, y, last_pt.x, last_pt.y);
        return unstick(k, x, y, tic, go(k));
    }
    // a moving obstacle right ahead: door, lift, moving floor
    int border = E.count - 1, blocked = 0;
    for (int i = E.idx; i < MIN(E.count - 1, E.idx + 4); i++) {
        crossing b;
        if (!grid_blocked(E.cells[i], grid_dir(E.cells[i], E.cells[i + 1]), &b)) continue;
        pkt q = grid_centre(E.cells[i]);
        if (i == E.idx || dist2(q.x, q.y, x, y) < 20) return wait_at(b, x, y, tic);
        border = i, blocked = 1;           // walk up first (or step onto the lift), then wait
        break;
    }
    if (!blocked) E.wait_since = -1;
    if (tic % 4 == 0 || E.look_i <= E.idx || E.look_i > border) {
        E.look_i = E.idx + 1;
        for (int i = MIN(border, E.idx + (!S.secret || runner_urgent(tic) ? 12 : 4)); i > E.idx; i--) {
            float low = 1e9f;
            for (int j = E.idx; j <= i; j++) low = MIN(low, F(S.sec[E.cells[j]]));
            pkt q = grid_centre(E.cells[i]);
            if (grid_clear(x, y, q.x, q.y, 12) && grid_no_drop(x, y, q.x, q.y, low)) {
                E.look_i = i;
                break;
            }
        }
    }
    pkt q = grid_centre(E.cells[MIN(E.look_i, E.count - 1)]);
    float k = angle_to(x, y, q.x, q.y);
    return unstick(k, x, y, tic, go(k));
}

// --- picking things up on the way ---

static BIG struct { const mobj_t *mo; int until; } skipped[64];
static int skipped_i, weapons_got;

void collector_reset(void)
{
    memset(skipped, 0, sizeof skipped);
    skipped_i = weapons_got = 0;
}

static float item_worth(int num, int min_wound)     // how long a walk this item is worth right now (0 = do not go)
{
    int missing = 100 - G.hp, ammo_now = num == 2007 || num == 2048 || num == 2008 || num == 2049 || num == 8;
    if ((num == 2012 || num == 2011) && missing >= min_wound) return (num == 2012 ? 1500 : 1200) + 25 * (missing - min_wound);
    if (ammo_now && G.ammo_now < 10) return 1500;
    if ((num == 2001 && !(weapons_got & 1)) || (num == 2002 && !(weapons_got & 2))) return 640;
    if (num == 2001 && S.running && G.shells < 40) return G.shells < 20 ? 500 : 250;
    if (num == 2012) return missing < 20 ? 0 : 200 + 6 * missing;
    if (num == 2011) return missing < 10 ? 0 : 100 + 5 * missing;
    if (num == 2013 || num == 83) return 640;
    if (num == 2018 || num == 2019) return G.armour < 50 ? 640 : 0;
    if (ammo_now) return G.ammo_now < 20 ? 500 : G.ammo_now < 60 ? 150 : 0;
    if (num == 2014 || num == 2015) return 80;
    return 0;
}

static void skip_item(const mobj_t *mo, int tic)
{
    for (int i = 0; i < 64; i++)
        if (skipped[i].mo == mo) { skipped[i].until = tic; return; }
    skipped[skipped_i].mo = mo, skipped[skipped_i].until = tic, skipped_i = (skipped_i + 1) % 64;
}

int collector_pick(plan_step *stp, int tic, int min_wound, int farthest)
{
    static BIG int goals[1500];
    static BIG struct { float w; const thing_t *o; } cand[MAX_THINGS];
    int n = 0, nc = 0;
    float reach = 640;
    for (int i = 0; i < G.n_things; i++) {
        const thing_t *o = &G.things[i];
        float w = item_worth(o->num, min_wound);
        int waiting = 0;
        for (int j = 0; j < 64 && w > 0; j++) waiting |= skipped[j].mo == o->mo && skipped[j].until >= tic;
        if (farthest) w = MIN(w, farthest);
        if (w <= 0 || waiting || o->dist >= w) continue;
        cand[n].w = w, cand[n++].o = o;
        reach = MAX(reach, w);
        for (int a = -3; a <= 3; a++)
            for (int b = -3; b <= 3 && nc < 1500; b++) {
                int k = grid_cell(o->x + a * CELL, o->y + b * CELL);
                if (k < 0) continue;
                pkt q = grid_centre(k);
                if (MAX(fabsf(q.x - o->x), fabsf(q.y - o->y)) <= 40) goals[nc++] = k;
            }
    }
    if (!n || !nc) return 0;
    mask a = active(tic);
    int st = grid_nearest(G.x, G.y), best_k = -1;
    grid_flood(&Z1, st, a, reach / CELL, -1, 1, goals, nc);
    float best = 0;
    const thing_t *best_o = NULL;
    for (int i = 0; i < n; i++) {
        int k = grid_item_cell(cand[i].o->x, cand[i].o->y, &Z1);
        if (k < 0) continue;
        float gain = cand[i].w - Z1.g[k] * CELL;
        if (gain > best) best = gain, best_k = k, best_o = cand[i].o;
    }
    if (!best_o) return 0;
    skip_item(best_o->mo, tic + 35 * 60);        // try again after a minute at the earliest
    grid_flood(&Z2, best_k, a, 2 * reach / CELL, st, 0, NULL, 0);
    if (Z2.from[st] == 255) return 0;       // no way back
    weapons_got |= best_o->num == 2001 ? 1 : best_o->num == 2002 ? 2 : 0;
    *stp = (plan_step){.kind = S_ITEM, .cond = -1, .cell = best_k, .beyond = -1, .line = -1, .aim = {best_o->x, best_o->y}, .thing = best_o->mo};
    return 1;
}
