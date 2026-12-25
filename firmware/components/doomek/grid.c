// Navigation grid and planner.
#include "grid.h"
#include "p_tick.h"
#include "bot_mem.h"
#include "r_main.h"

BIG grid_t S;
flood_t Z1, Z2;
int32_t *grid_avoid;
int grid_tic;

static const int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1}, DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
static const float DL[8] = {1, 1, 1, 1, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};
static const int OPPOSITE[8] = {1, 0, 3, 2, 7, 6, 5, 4};
#define NONE 255
#define ORIGIN 8

// --- 128x128 blocks with lists of lines ---
static int blk_x0, blk_y0, blk_w, blk_h;
static int *blk_first;
static int16_t *blk_lines;
static uint16_t *stamp, stamp_no;
static struct { float g; int k; } *heap;  // Dijkstra queue; the same cell may be in it several times
static int heap_n;
#define HEAP_MAX 12000

static int block_of(float v) { return (int)floorf(v / 128); }

static void blocks_build(int minx, int miny, int maxx, int maxy)
{
    blk_x0 = block_of(minx - PLAYER_RADIUS), blk_y0 = block_of(miny - PLAYER_RADIUS);
    blk_w = block_of(maxx + PLAYER_RADIUS) - blk_x0 + 1, blk_h = block_of(maxy + PLAYER_RADIUS) - blk_y0 + 1;
    blk_first = bot_alloc((blk_w * blk_h + 1) * sizeof(int));
    stamp = bot_alloc(numlines * sizeof(uint16_t));
    for (int round_no = 0; round_no < 2; round_no++) {
        for (int i = 0; i < numlines; i++) {
            const line_t *l = &lines[i];
            int ax = l->v1->x >> 16, ay = l->v1->y >> 16, bx = l->v2->x >> 16, by = l->v2->y >> 16;
            for (int x = block_of(MIN(ax, bx) - PLAYER_RADIUS); x <= block_of(MAX(ax, bx) + PLAYER_RADIUS); x++)
                for (int y = block_of(MIN(ay, by) - PLAYER_RADIUS); y <= block_of(MAX(ay, by) + PLAYER_RADIUS); y++) {
                    int b = (y - blk_y0) * blk_w + x - blk_x0;
                    if (!round_no) blk_first[b + 1]++;
                    else blk_lines[blk_first[b]++] = i;
                }
        }
        if (!round_no) {
            for (int b = 0; b < blk_w * blk_h; b++) blk_first[b + 1] += blk_first[b];
            blk_lines = bot_alloc((blk_first[blk_w * blk_h] + 1) * sizeof(int16_t));
        } else {
            for (int b = blk_w * blk_h; b > 0; b--) blk_first[b] = blk_first[b - 1];
            blk_first[0] = 0;
        }
    }
}

static void next_stamp(void)
{
    if (!++stamp_no) {
        memset(stamp, 0, numlines * sizeof(uint16_t));
        stamp_no = 1;
    }
}

int grid_sector(float x, float y) { return R_PointInSubsector((fixed_t)(x * 65536), (fixed_t)(y * 65536))->sector->iSectorID; }
int grid_hurts(int s) { int t = S.sec_special[s]; return t == 4 || t == 5 || t == 7 || t == 11 || t == 16; }

int grid_crossings(float ax, float ay, float bx, float by, crossing *w)
{
    float rx = bx - ax, ry = by - ay;
    int n = 0;
    next_stamp();
    int i0 = block_of(ax), i1 = block_of(bx), di = i1 >= i0 ? 1 : -1;
    for (int i = i0; i != i1 + di; i += di) {
        float y0 = ay, y1 = by;
        if (rx != 0) {                      // the part of the segment in this column of blocks
            float t0 = (i * 128 - ax) / rx, t1 = ((i + 1) * 128 - ax) / rx;
            if (t0 > t1) { float q = t0; t0 = t1; t1 = q; }
            y0 = ay + (t0 > 0 ? t0 : 0) * ry, y1 = ay + (t1 < 1 ? t1 : 1) * ry;
        }
        float e = ry >= 0 ? 0.01f : -0.01f;
        int j0 = block_of(y0 - e), j1 = block_of(y1 + e), dj = j1 >= j0 ? 1 : -1;
        if (i < blk_x0 || i >= blk_x0 + blk_w) continue;
        for (int j = j0; j != j1 + dj; j += dj) {
            if (j < blk_y0 || j >= blk_y0 + blk_h) continue;
            int b = (j - blk_y0) * blk_w + i - blk_x0;
            for (int q = blk_first[b]; q < blk_first[b + 1]; q++) {
                int k = blk_lines[q];
                if (stamp[k] == stamp_no) continue;
                stamp[k] = stamp_no;
                const line_t *l = &lines[k];
                float sx = l->dx >> 16, sy = l->dy >> 16, ux = (l->v1->x >> 16) - ax, uy = (l->v1->y >> 16) - ay;
                float m = rx * sy - ry * sx;
                if (m == 0) continue;
                float t = (ux * sy - uy * sx) / m, u = (ux * ry - uy * rx) / m;
                if (t < 0 || t > 1 || u < 0 || u > 1) continue;
                if (!l->backsector || l->flags & ML_BLOCKING || n >= MAX_CROSSINGS) return -1;
                int f = l->frontsector->iSectorID, bs = l->backsector->iSectorID;
                int on_right = sx * -uy - sy * -ux < 0, p = n++;
                while (p > 0 && w[p - 1].t > t) w[p] = w[p - 1], p--;
                w[p] = (crossing){k, on_right ? f : bs, on_right ? bs : f, t};
            }
        }
    }
    return n;
}

// --- height options and conditions ---

static int get_cond(int type_, int nr)
{
    for (int i = 0; i < S.n_conds; i++)
        if (S.cond[i].type_ == type_ && S.cond[i].nr == nr) return i;
    if (S.n_conds >= 62) return -1;
    S.cond[S.n_conds] = (cond_t){.type_ = type_, .nr = nr};
    return S.n_conds++;
}

static void add_option(int s, int f, int c, int cond)
{
    option_t *o = &S.options[s * MAX_OPTIONS];
    if (cond < 0) return;
    int present = 0;
    for (int i = 0; i < S.n_options[s]; i++) present |= o[i].f == f && o[i].c == c && o[i].cond == cond;
    if (!present && S.n_options[s] < MAX_OPTIONS) o[S.n_options[s]++] = (option_t){f, c, cond};
    cond_t *w = &S.cond[cond];
    for (int i = 0; i < w->n_sectors; i++)
        if (w->secs[i] == s) return;
    if (w->n_sectors < 24) w->secs[w->n_sectors++] = s;
}

static int other_side(const line_t *l, int s)    // the sector on the other side of the line, or -1
{
    if (!l->backsector || l->frontsector == l->backsector) return -1;
    return l->frontsector->iSectorID == s ? l->backsector->iSectorID : l->frontsector->iSectorID;
}

static int open_ceiling(int s)                   // ceiling of the open door
{
    int c = 99999;
    for (int i = 0; i < sectors[s].linecount; i++) {
        int d = other_side(sectors[s].lines[i], s);
        if (d >= 0 && S.c0[d] < c) c = S.c0[d];
    }
    return (c == 99999 ? S.c0[s] : c) - 4;
}

static int door_key(int sp)              // -1 not a door, 0 no key, 1 blue, 2 yellow, 3 red
{
    switch (sp) {
    case 1: case 31: case 117: case 118: return 0;
    case 26: case 32: return 1;
    case 27: case 34: return 2;
    case 28: case 33: return 3;
    }
    return -1;
}

static int door_cond(int key) { return key ? key : 0; }   // conditions 0-3 are doors and the three keys

static void stairs(int s, int tag, int cond)
{
    int h = S.f0[s] + 8, tex = sectors[s].floorpic, before[24], n = 0;
    before[n++] = s;
    while (n < 24) {
        int next_up = -1;
        for (int i = 0; i < numlines && next_up < 0; i++) {
            const line_t *l = &lines[i];
            if (!l->backsector || l->frontsector->iSectorID != s || l->backsector->floorpic != tex) continue;
            next_up = l->backsector->iSectorID;
            for (int j = 0; j < n; j++)
                if (before[j] == next_up) { next_up = -1; break; }
        }
        if (next_up < 0) return;
        h += 8;
        add_option(next_up, h, S.c0[next_up], cond);
        before[n++] = next_up;
        s = next_up;
    }
}

static void options_build(void)
{
    for (int s = 0; s < numsectors; s++) {
        S.options[s * MAX_OPTIONS] = (option_t){S.f0[s], S.c0[s], -1};
        S.n_options[s] = 1;
        S.manual[s] = -1;
    }
    get_cond(C_DOORS, 0);
    for (int k = 0; k < 3; k++) get_cond(C_KEY, k);
    for (int i = 0; i < numlines; i++) {
        const line_t *l = &lines[i];
        int sp = S.spec[i], lock = door_key(sp);
        if (lock >= 0 && l->backsector) {
            int d = l->backsector->iSectorID;
            S.manual[d] = lock;
            add_option(d, S.f0[d], open_ceiling(d), door_cond(lock));
            continue;
        }
        if (!l->tag) continue;
        for (int d = 0; d < numsectors; d++) {
            if (sectors[d].tag != l->tag) continue;
            int f = S.f0[d], c = S.c0[d], type_, min = 99999, max = -99999, next_up = 99999, minc = c;
            for (int j = 0; j < sectors[d].linecount; j++) {
                int o = other_side(sectors[d].lines[j], d);
                if (o < 0) continue;
                if (S.f0[o] < min) min = S.f0[o];
                if (S.f0[o] > max) max = S.f0[o];
                if (S.f0[o] > f && S.f0[o] < next_up) next_up = S.f0[o];
                if (S.c0[o] < minc) minc = S.c0[o];
            }
            if (min == 99999) min = max = f;
            switch (sp) {
            case 2: case 86: case 90: case 103: case 61: case 63: type_ = C_OPEN, c = open_ceiling(d); break;
            case 62: case 88: type_ = C_LIFT, f = MIN(min, f); break;
            case 36: case 70: case 98: type_ = C_LOWER, f = max + (max != f ? 8 : 0); break;
            case 23: case 82: type_ = C_LOWER, f = MIN(min, f); break;
            case 18: case 20: case 22: type_ = C_RAISE, f = next_up == 99999 ? f : next_up; break;
            case 5: case 91: type_ = C_RAISE, f = minc; break;
            case 7: case 8: type_ = C_STAIRS, f += 8; break;
            default: continue;
            }
            int w = get_cond(type_, l->tag);
            if (type_ == C_STAIRS) stairs(d, l->tag, w);
            add_option(d, f, c, w);
            if (w < 0) continue;
            cond_t *q = &S.cond[w];
            int present = 0;
            for (int j = 0; j < q->n_lines; j++) present |= q->lines_of[j] == i;
            if (!present && q->n_lines < 8) q->lines_of[q->n_lines++] = i;
        }
    }
    for (int w = 0; w < S.n_conds; w++) {
        cond_t *q = &S.cond[w];
        int only90 = q->n_lines > 0, onsite = 0;
        for (int i = 0; i < q->n_lines; i++) {
            only90 &= S.spec[q->lines_of[i]] == 90;
            const line_t *l = &lines[q->lines_of[i]];
            for (int j = 0; j < q->n_sectors; j++)
                onsite |= l->frontsector->iSectorID == q->secs[j] || (l->backsector && l->backsector->iSectorID == q->secs[j]);
        }
        if (only90) S.self_closing |= BIT(w);
        // a lift operated on the spot is not a separate step (on E1M8 the button is only in the middle, so there it is)
        if (q->type_ == C_LIFT && onsite && !S.boss) S.onsite_conds |= BIT(w);
    }
    for (int s = 0; s < numsectors; s++) {
        int op = 0, reached = 0;
        for (int i = 0; i < S.n_options[s]; i++) {
            int w = S.options[s * MAX_OPTIONS + i].cond;
            if (w >= 0) op |= S.cond[w].type_ == C_LOWER, reached |= S.cond[w].type_ == C_RAISE;
        }
        S.pillar[s] = op && reached;              // E1M5: sinks and comes back in turn
    }
    if (S.boss) {                           // the walls sink by themselves once the barons are dead
        int w = get_cond(C_BOSS, 666);
        for (int s = 0; s < numsectors; s++) {
            if (sectors[s].tag != 666) continue;
            int min = 99999;
            for (int j = 0; j < sectors[s].linecount; j++) {
                int o = other_side(sectors[s].lines[j], s);
                if (o >= 0 && S.f0[o] < min) min = S.f0[o];
            }
            if (min != 99999) add_option(s, min, S.c0[s], w);
        }
    }
}

void grid_make_permanent(int cond)
{
    for (int i = 0; i < S.cond[cond].n_sectors; i++) S.skip_initial[S.cond[cond].secs[i]] = 1;
}

#define OPTIONS(s, i, o) for (int i = S.skip_initial[s]; i < S.n_options[s]; i++) for (const option_t *o = &S.options[(s) * MAX_OPTIONS + i]; o; o = NULL)

static int may_pass_ever(int s, int t)  // the player fits with some combination of options
{
    OPTIONS(s, i, a) OPTIONS(t, j, b)
        if (MIN(a->c, b->c) - MAX(a->f, b->f) >= PLAYER_HEIGHT) return 1;
    return 0;
}

// --- cells ---

static int field_cell(int p)                // field -> cell number or -1
{
    uint32_t w = S.present[p >> 5], b = 1u << (p & 31);
    return w & b ? (int)(S.rank[p >> 5] + __builtin_popcount(w & (b - 1))) : -1;
}
static int cell_at(int i, int j) { return i < 0 || j < 0 || i >= S.width_ || j >= S.height_ ? -1 : field_cell(j * S.width_ + i); }

int grid_cell(float x, float y)
{
    int i = (int)floorf((x - S.x0) / CELL), j = (int)floorf((y - S.y0) / CELL);
    return cell_at(i, j);
}

static pkt field_centre(int p) { return (pkt){S.x0 + p % S.width_ * CELL + 8, S.y0 + p / S.width_ * CELL + 8}; }
pkt grid_centre(int k) { return field_centre(S.at_field[k]); }

int grid_step(int k, int d) { return cell_at(S.at_field[k] % S.width_ + DX[d], S.at_field[k] / S.width_ + DY[d]); }
static int neighbour(int k, int d)               // the same when the neighbour is known to exist
{
    return d == 0 ? k + 1 : d == 1 ? k - 1 : field_cell(S.at_field[k] + DX[d] + DY[d] * S.width_);
}

int grid_nearest(float x, float y)
{
    int i0 = (int)floorf((x - S.x0) / CELL), j0 = (int)floorf((y - S.y0) / CELL);
    static const int R[4] = {2, 6, 20, 1000};
    int k = grid_cell(x, y);
    if (k >= 0) return k;
    for (int q = 0; q < 4; q++) {
        int r = R[q], best = -1, best_d = 1 << 30;
        for (int j = MAX(0, j0 - r); j < MIN(S.height_, j0 + r + 1); j++)
            for (int i = MAX(0, i0 - r); i < MIN(S.width_, i0 + r + 1); i++) {
                int d = (i - i0) * (i - i0) + (j - j0) * (j - j0);
                if (d < best_d && (k = cell_at(i, j)) >= 0) best_d = d, best = k;
            }
        if (best >= 0 && (best_d <= r * r || r == 1000)) return best;
    }
    return 0;
}

static int in_sector(float x, float y, int s)     // parity test: the BSP returns some sector even outside the map
{
    int w = 0;
    for (int i = 0; i < sectors[s].linecount; i++) {
        const line_t *l = sectors[s].lines[i];
        if (l->frontsector == l->backsector) continue;
        float ax = l->v1->x >> 16, ay = l->v1->y >> 16, bx = l->v2->x >> 16, by = l->v2->y >> 16;
        if ((ay > y) != (by > y) && ax + (y - ay) * (bx - ax) / (by - ay) > x) w = !w;
    }
    return w;
}

static float dist_to_line(float x, float y, const line_t *l)
{
    float ax = l->v1->x >> 16, ay = l->v1->y >> 16, dx = l->dx >> 16, dy = l->dy >> 16, d2 = dx * dx + dy * dy;
    float t = d2 == 0 ? 0 : ((x - ax) * dx + (y - ay) * dy) / d2;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return dist2(x, y, ax + t * dx, ay + t * dy);
}

static int near_wall(float x, float y, const uint8_t *hard)
{
    next_stamp();
    for (int i = block_of(x - PLAYER_RADIUS); i <= block_of(x + PLAYER_RADIUS); i++)
        for (int j = block_of(y - PLAYER_RADIUS); j <= block_of(y + PLAYER_RADIUS); j++) {
            if (i < blk_x0 || j < blk_y0 || i >= blk_x0 + blk_w || j >= blk_y0 + blk_h) continue;
            int b = (j - blk_y0) * blk_w + i - blk_x0;
            for (int q = blk_first[b]; q < blk_first[b + 1]; q++) {
                int k = blk_lines[q];
                if (stamp[k] == stamp_no) continue;
                stamp[k] = stamp_no;
                if (hard[k] && dist_to_line(x, y, &lines[k]) < PLAYER_RADIUS) return 1;
            }
        }
    return 0;
}

static void pool_push(int v)
{
    if (S.pool_n == S.pool_max) {
        int frame_ready = S.pool_max + 32768;
        int16_t *p = bot_alloc(frame_ready * sizeof(int16_t));
        if (S.pool_n) memcpy(p, S.pool, S.pool_n * sizeof(int16_t));
        bot_free(S.pool);
        S.pool = p, S.pool_max = frame_ready;
    }
    S.pool[S.pool_n++] = v;
}

static void solids_collect(void)
{
    for (thinker_t *th = thinkercap.next; th != &thinkercap; th = th->next) {
        if ((void *)th->function != (void *)P_MobjThinker) continue;
        mobj_t *mo = (mobj_t *)th;
        if (mo->type == MT_BARREL || !(mo->flags & MF_SOLID) || mo->flags & MF_SHOOTABLE || mo->player || S.n_solids == 200) continue;
        S.solids[S.n_solids] = (pkt){mo->x >> 16, mo->y >> 16}, S.solids_r[S.n_solids++] = (mo->radius >> 16) + PLAYER_RADIUS - 1;
    }
}

static void flood_from_player(uint32_t *can_stand, int fields)
{
    const mobj_t *me = players[consoleplayer].mo;
    int gx = ((me->x >> 16) - S.x0) / CELL, gy = ((me->y >> 16) - S.y0) / CELL, start = -1, best = 1 << 30;
    for (int p = 0; p < fields; p++) {
        int i = p % S.width_ - gx, j = p / S.width_ - gy;
        if (i * i + j * j < best && can_stand[p >> 5] >> (p & 31) & 1) best = i * i + j * j, start = p;
    }
    if (start < 0) return;
    uint32_t *stack = bot_alloc((fields / 4 + 64) * 4);       // horizontal runs: one field of each goes on the stack
    int n = 0, max = fields / 4 + 64;
#define CAN(p) (can_stand[(p) >> 5] >> ((p) & 31) & 1)
#define DONE_BIT(p) (S.present[(p) >> 5] >> ((p) & 31) & 1)
    stack[n++] = start;
    while (n) {
        int p = stack[--n], w = p / S.width_ * S.width_, l = p, r = p;
        if (DONE_BIT(p)) continue;
        while (l > w && CAN(l - 1)) l--;
        while (r < w + S.width_ - 1 && CAN(r + 1)) r++;
        for (int q = l; q <= r; q++) S.present[q >> 5] |= 1u << (q & 31);
        for (int s = -1; s <= 1; s += 2) {
            int a = MAX(w, l - 1) + s * S.width_, b = MIN(w + S.width_ - 1, r + 1) + s * S.width_;
            if (a < 0 || b >= fields) continue;
            for (int q = a; q <= b; q++)
                if (CAN(q) && !DONE_BIT(q) && (q == a || !CAN(q - 1)) && n < max) stack[n++] = q;
        }
    }
    bot_free(stack);
}

static void cells_build(void)
{
    solids_collect();
    uint8_t *hard = bot_alloc(numlines);
    for (int i = 0; i < numlines; i++) {
        const line_t *l = &lines[i];
        hard[i] = !l->backsector || l->flags & ML_BLOCKING
                    || !may_pass_ever(l->frontsector->iSectorID, l->backsector->iSectorID);
    }
    uint8_t *fits = bot_alloc(numsectors);
    for (int s = 0; s < numsectors; s++) {
        int best = -99999;
        OPTIONS(s, i, o) best = MAX(best, o->c - o->f);
        fits[s] = best >= PLAYER_HEIGHT;
    }
    int fields = S.width_ * S.height_, slow = fields / 32 + 1;
    uint32_t *can_stand = bot_alloc(slow * 4);
    for (int p = 0; p < fields; p++) {
        pkt q = field_centre(p);
        int s = grid_sector(q.x, q.y);
        if (fits[s] && in_sector(q.x, q.y, s) && !near_wall(q.x, q.y, hard)) can_stand[p >> 5] |= 1u << (p & 31);
    }
    for (int i = 0; i < S.n_solids; i++) {       // lamps and columns
        int i0 = (S.solids[i].x - S.x0) / CELL, j0 = (S.solids[i].y - S.y0) / CELL;
        for (int j = MAX(0, j0 - 4); j <= MIN(S.height_ - 1, j0 + 4); j++)
            for (int q = MAX(0, i0 - 4); q <= MIN(S.width_ - 1, i0 + 4); q++) {
                pkt p = field_centre(j * S.width_ + q);
                if (MAX(fabsf(p.x - S.solids[i].x), fabsf(p.y - S.solids[i].y)) <= S.solids_r[i]) can_stand[(j * S.width_ + q) >> 5] &= ~(1u << ((j * S.width_ + q) & 31));
            }
    }
    // keep only the fields connected to the player's position
    S.present = bot_alloc(slow * 4), S.rank = bot_alloc(slow * 4);
    flood_from_player(can_stand, fields);
    for (int i = 0; i < slow; i++) S.rank[i] = S.n, S.n += __builtin_popcount(S.present[i]);
    bot_free(can_stand);
    S.at_field = bot_alloc(S.n * 4), S.sec = bot_alloc(S.n), S.ok = bot_alloc(S.n), S.lines_of = bot_alloc(S.n), S.cost4 = bot_alloc(S.n), S.room = bot_alloc(S.n);
    memset(S.room, 255, S.n);
    for (int i = 0; i < 2; i++) {
        flood_t *z = i ? &Z2 : &Z1;
        z->g = bot_alloc(S.n * sizeof(float)), z->from = bot_alloc(S.n);
    }
    heap = bot_alloc(HEAP_MAX * sizeof *heap);
    for (int p = 0, k = 0; p < fields; p++) {
        if (!(S.present[p >> 5] >> (p & 31) & 1)) continue;
        pkt q = field_centre(p);
        S.at_field[k] = p, S.sec[k] = grid_sector(q.x, q.y), S.cost4[k] = grid_hurts(S.sec[k]) ? 48 : 4;
        k++;
    }
    for (thinker_t *th = thinkercap.next; th != &thinkercap; th = th->next) {
        if ((void *)th->function != (void *)P_MobjThinker) continue;
        mobj_t *mo = (mobj_t *)th;
        if (mo->type != MT_BARREL) continue;
        float x = mo->x >> 16, y = mo->y >> 16;
        int r = mo->radius >> 16;
        for (int j = -4; j <= 4; j++)
            for (int i = -4; i <= 4; i++) {
                int k = grid_cell(x + i * CELL, y + j * CELL);
                if (k < 0) continue;
                pkt p = grid_centre(k);
                if (MAX(fabsf(p.x - x), fabsf(p.y - y)) < r + PLAYER_RADIUS) S.cost4[k] = MIN(255, S.cost4[k] + 100);
            }
    }
    uint32_t *pool_at = bot_alloc(S.n * 4);
    // which lines a step between neighbouring cells crosses: worked out once, after that only the heights matter
    static crossing w[MAX_CROSSINGS];
    int n_lined = 0;
    for (int k = 0; k < S.n; k++) {
        pkt a = grid_centre(k);
        int first = S.pool_n;
        for (int d = 0; d < 8; d++) {
            int q = grid_step(k, d);
            if (q < 0) continue;
            pkt b = grid_centre(q);
            if (d >= 4 && (grid_step(k, DX[d] > 0 ? 0 : 1) < 0 || grid_step(k, DY[d] > 0 ? 2 : 3) < 0)) {
                // corner: diagonally only if the full width of the player fits (e.g. a door set at an angle)
                float ox = -DY[d] * 10, oy = DX[d] * 10;
                if (grid_crossings(a.x + ox, a.y + oy, b.x + ox, b.y + oy, w) < 0
                    || grid_crossings(a.x - ox, a.y - oy, b.x - ox, b.y - oy, w) < 0) continue;
            }
            int n = grid_crossings(a.x, a.y, b.x, b.y, w);
            if (n < 0) continue;
            S.ok[k] |= 1 << d;
            if (!n) continue;
            S.lines_of[k] |= 1 << d;
            pool_push(n);
            for (int i = 0; i < n; i++) {
                pool_push(w[i].line), pool_push(w[i].from), pool_push(w[i].to);
                if (!S.spec[w[i].line]) continue;
                if (S.n_over == S.over_max) {
                    int frame_ready = S.over_max + 1024;
                    void *p = bot_alloc(frame_ready * sizeof *S.over);
                    if (S.n_over) memcpy(p, S.over, S.n_over * sizeof *S.over);
                    bot_free(S.over);
                    S.over = p, S.over_max = frame_ready;
                }
                S.over[S.n_over].line = w[i].line, S.over[S.n_over].a = k, S.over[S.n_over++].b = q;
            }
        }
        if (S.lines_of[k]) pool_at[n_lined++] = first;
    }
    S.pool_at = bot_alloc((n_lined + 1) * 4), S.lined = bot_alloc((S.n / 32 + 1) * 4), S.lined_rank = bot_alloc((S.n / 32 + 1) * 4);
    memcpy(S.pool_at, pool_at, n_lined * 4), bot_free(pool_at);
    for (int k = 0; k < S.n; k++)
        if (S.lines_of[k]) S.lined[k >> 5] |= 1u << (k & 31);
    for (int i = 0, n = 0; i <= S.n / 32; i++) S.lined_rank[i] = n, n += __builtin_popcount(S.lined[i]);
    bot_free(hard), bot_free(fits);
}

static int pool_start(int k)
{
    uint32_t b = 1u << (k & 31), w = S.lined[k >> 5];
    return S.pool_at[S.lined_rank[k >> 5] + __builtin_popcount(w & (b - 1))];
}

static float nukage_nearness(int k)             // 0-1: how close the damaging floor of another sector is (0 = more than 5 cells away)
{
    float best = 5;
    int i0 = S.at_field[k] % S.width_, j0 = S.at_field[k] / S.width_;
    for (int j = MAX(0, j0 - 5); j <= MIN(S.height_ - 1, j0 + 5); j++)
        for (int i = MAX(0, i0 - 5); i <= MIN(S.width_ - 1, i0 + 5); i++) {
            int q = cell_at(i, j), s = q < 0 ? -1 : S.sec[q];
            if (s >= 0 && s != S.sec[k] && grid_hurts(s)) best = MIN(best, hypotf(i - i0, j - j0));
        }
    return 1 - best / 5;
}

static const struct { int8_t map_no; int16_t x, y; } SUPPLIES_MAP[] = {
    // E1M9: chaingun and 4 boxes in the pit behind the lift; after the switch, shells, bullets and a medkit in the corridor it opens
    {9, 1280, -512}, {9, 1280, -560}, {9, 1280, -480}, {9, 1312, -512}, {9, 1232, -512}, {9, -320, -1408}, {9, -128, -1408}, {9, 448, -1408},
    // E1M4: shells and a backpack at the start, the sergeant's spot (the only shotgun is under him), then the round room with a chaingun
    {4, 1952, 992}, {4, 1904, 992}, {4, 976, 1776}, {4, 96, 560},
    // E1M5: shotgun and a box of shells in a closet near the start, soulsphere and another box by the nukage hall
    {5, 288, 352}, {5, 368, 352}, {5, -1856, 448}, {5, -912, 1280},
    // E1M6: shotgun and a box of shells at the start, chaingun and two boxes of bullets before the red key ambush
    {6, -544, -1376}, {6, -544, -1328}, {6, 1280, -1536}, {6, 1296, -1616}, {6, 1088, -1472}};
static const int16_t SUPPLIES_BOSS[] = {2001, 2049, 2002, 2048, 2018, 2013};

static void things_collect(void)
{
    int nr = S.boss ? 6 : (int)(sizeof SUPPLIES_MAP / sizeof *SUPPLIES_MAP);
    for (int p = 0; p < nr; p++)
        for (thinker_t *th = thinkercap.next; th != &thinkercap; th = th->next) {
            if ((void *)th->function != (void *)P_MobjThinker) continue;
            mobj_t *mo = (mobj_t *)th;
            int type_ = mobjinfo[mo->type].doomednum, x = mo->x >> 16, y = mo->y >> 16;
            if (!(mo->flags & MF_SPECIAL)) continue;
            if (!p) {
                int lock = type_ == 5 || type_ == 40 ? 0 : type_ == 6 || type_ == 39 ? 1 : type_ == 13 || type_ == 38 ? 2 : -1;
                if (lock >= 0) S.has_key[lock] = 1, S.keys[lock] = (pkt){x, y};
            }
            int matches = S.boss ? type_ == SUPPLIES_BOSS[p] : SUPPLIES_MAP[p].map_no == gamemap && x == SUPPLIES_MAP[p].x && y == SUPPLIES_MAP[p].y;
            if (matches && S.n_things < 16) {
                S.supply_type[S.n_things] = type_;
                S.supply_xy[S.n_things++] = (pkt){x, y};
            }
        }
    S.supplies = !S.boss && S.n_things > 0;
}

void grid_build(void)
{
    extern int doomek_secret;
    bot_free_all();
    memset(&S, 0, sizeof S);
    S.boss = gamemap == 8;
    S.secret = gamemap == 3 && doomek_secret;
    S.running = !S.boss;
    int minx = 99999, miny = 99999, maxx = -99999, maxy = -99999;
    for (int i = 0; i < numlines; i++)
        for (int j = 0; j < 2; j++) {
            const vertex_t *v = j ? lines[i].v2 : lines[i].v1;
            minx = MIN(minx, v->x >> 16), maxx = MAX(maxx, v->x >> 16), miny = MIN(miny, v->y >> 16), maxy = MAX(maxy, v->y >> 16);
        }
    // cell centres fall on 4 mod 8: walls in Doom sit on a grid of 8, so a centre never lands exactly on a line
    S.x0 = (minx >> 4) * 16 - 4, S.y0 = (miny >> 4) * 16 - 4;
    S.width_ = (maxx - S.x0) / CELL + 2, S.height_ = (maxy - S.y0) / CELL + 2, S.n = 0;
    S.spec = bot_alloc(numlines * 2);
    for (int i = 0; i < numlines; i++) S.spec[i] = lines[i].special;
    S.sec_special = bot_alloc(numsectors * 2), S.f0 = bot_alloc(numsectors * 2), S.c0 = bot_alloc(numsectors * 2);
    for (int s = 0; s < numsectors; s++) S.sec_special[s] = sectors[s].special, S.f0[s] = F(s), S.c0[s] = C(s);
    S.options = bot_alloc(numsectors * MAX_OPTIONS * sizeof(option_t));
    S.n_options = bot_alloc(numsectors), S.skip_initial = bot_alloc(numsectors), S.pillar = bot_alloc(numsectors);
    S.manual = bot_alloc(numsectors);
    grid_avoid = bot_alloc(numsectors * sizeof(int32_t));
    blocks_build(minx, miny, maxx, maxy);
    options_build();
    things_collect();
    cells_build();
    if (S.secret) {                          // on E1M3 the way leads over a bridge above nukage with no way back up: keep to the middle
        float *d = bot_alloc(S.n * sizeof(float));
        for (int k = 0; k < S.n; k++)
            d[k] = 6 * nukage_nearness(k);
        S.extra_cost = d;
    }
}

int grid_room(float x, float y)            // in how many of 16 directions there are 300 units of free space
{
    int k = grid_cell(x, y);
    if (k < 0) return 0;
    if (S.room[k] == 255) {
        int count = 0;
        for (int i = 0; i < 16; i++) {
            float c = cosf(PI_F * i / 8), d = sinf(PI_F * i / 8);
            int r = 30, q;
            for (; r <= 300; r += 30)
                if ((q = grid_cell(x + c * r, y + d * r)) < 0) break;
            count += r > 300;
        }
        S.room[k] = count;
    }
    return S.room[k];
}

// --- steps ---

static int opens(int line, int from, int cond)    // manual doors: only from the front and with the right key (E1M5: not from the back)
{
    int lock = door_key(S.spec[line]);
    return lock >= 0 && lines[line].frontsector->iSectorID == from && cond == door_cond(lock);
}

static int teleport(int line) { return S.spec[line] == 39 || S.spec[line] == 97; }

static const int16_t *step_lines(int k, int d, int *count)
{
    *count = 0;
    if (!(S.lines_of[k] >> d & 1)) return NULL;
    const int16_t *p = S.pool + pool_start(k);
    for (int i = 0; i < d; i++)
        if (S.lines_of[k] >> i & 1) p += 1 + 3 * p[0];
    *count = p[0];
    return p + 1;
}

mask grid_conds(int k, int d, mask active)
{
    if (!(S.ok[k] >> d & 1)) return IMPOSSIBLE;
    int n;
    const int16_t *p = step_lines(k, d, &n);
    mask result = 0;
    for (; n--; p += 3) {
        int s = p[1], t = p[2];
        if (teleport(p[0])) return IMPOSSIBLE;
        if (s == t) continue;
        mask best = IMPOSSIBLE;
        int best_n = 99;
        OPTIONS(s, i, a) {
            if (a->cond >= 0 && !(active & BIT(a->cond))) continue;
            OPTIONS(t, j, b) {
                if (b->cond >= 0 && !(active & BIT(b->cond))) continue;
                if (b->cond >= 0 && b->cond < 4 && !opens(p[0], s, b->cond)) continue;
                if (b->f - a->f > STEP_HEIGHT || MIN(a->c, b->c) - MAX(a->f, b->f) < PLAYER_HEIGHT) continue;
                mask m = (a->cond >= 0 ? BIT(a->cond) : 0) | (b->cond >= 0 ? BIT(b->cond) : 0);
                int q = __builtin_popcountll(m);
                if (q < best_n) best_n = q, best = m;
            }
        }
        if (best_n == 99) return IMPOSSIBLE;
        result |= best;
    }
    return result;
}

int grid_passable_now(int s, int t)
{
    return F(t) - F(s) <= STEP_HEIGHT && MIN(C(s), C(t)) - MAX(F(s), F(t)) >= PLAYER_HEIGHT;
}

int grid_blocked(int k, int d, crossing *b)
{
    int n;
    const int16_t *p = step_lines(k, d, &n);
    for (; n--; p += 3)
        if (p[1] != p[2] && !grid_passable_now(p[1], p[2])) {
            *b = (crossing){p[0], p[1], p[2], 0};
            return 1;
        }
    return 0;
}

int grid_segment(float ax, float ay, float bx, float by)
{
    crossing w[MAX_CROSSINGS];
    int n = grid_crossings(ax, ay, bx, by, w);
    if (n < 0) return 0;
    for (int i = 0; i < n; i++)
        if (teleport(w[i].line) || (w[i].from != w[i].to && !grid_passable_now(w[i].from, w[i].to))) return 0;
    return 1;
}

static int hits_square(float ax, float ay, float bx, float by, pkt p, float z)
{
    float t0 = 0, t1 = 1;
    for (int i = 0; i < 2; i++) {
        float a = i ? ay : ax, d = (i ? by : bx) - a, q = i ? p.y : p.x;
        if (d == 0) {
            if (fabsf(a - q) >= z) return 0;
            continue;
        }
        float u = (q - z - a) / d, v = (q + z - a) / d;
        t0 = MAX(t0, MIN(u, v)), t1 = MIN(t1, MAX(u, v));
    }
    return t0 < t1;
}

int grid_clear(float ax, float ay, float bx, float by, float width_)
{
    for (int i = 0; i < S.n_solids; i++) {   // not through lamps and columns
        pkt p = S.solids[i];
        float z = S.solids_r[i];
        if (MIN(ax, bx) - z < p.x && p.x < MAX(ax, bx) + z && MIN(ay, by) - z < p.y && p.y < MAX(ay, by) + z
            && hits_square(ax, ay, bx, by, p, z)) return 0;
    }
    float dl = dist2(ax, ay, bx, by);
    if (dl < 1) return 1;
    float nx = -(by - ay) / dl * width_, ny = (bx - ax) / dl * width_;
    return grid_segment(ax, ay, bx, by) && grid_segment(ax + nx, ay + ny, bx + nx, by + ny)
           && grid_segment(ax - nx, ay - ny, bx - nx, by - ny);
}

int grid_no_drop(float ax, float ay, float bx, float by, float lowest)
{
    if (F(grid_sector(bx, by)) < lowest - STEP_HEIGHT) return 0;
    float dl = dist2(ax, ay, bx, by);
    if (dl == 0) dl = 1;
    float nx = -(by - ay) / dl * 12, ny = (bx - ax) / dl * 12;
    crossing w[MAX_CROSSINGS];
    for (int z = -1; z <= 1; z++) {
        int n = grid_crossings(ax + z * nx, ay + z * ny, bx + z * nx, by + z * ny, w);
        for (int i = 0; i < n; i++)
            if (F(w[i].to) < lowest - STEP_HEIGHT) return 0;
    }
    return 1;
}

// --- Dijkstra: a queue with duplicates; settled cells carry an extra bit in `from`, removed at the end ---

#define SETTLED 0x40
int grid_heap_peak;

static void heap_push(float g, int k)
{
    if (heap_n == HEAP_MAX) return;     // for the peak seen so far, see grid_heap_peak
    int i = heap_n++;
    for (; i > 0 && heap[(i - 1) / 2].g > g; i = (i - 1) / 2) heap[i] = heap[(i - 1) / 2];
    heap[i].g = g, heap[i].k = k;
    if (heap_n > grid_heap_peak) grid_heap_peak = heap_n;
}

static int heap_pop(void)
{
    int best = heap[0].k, i = 0;
    float g = heap[--heap_n].g;
    int k = heap[heap_n].k;
    for (int d; (d = 2 * i + 1) < heap_n; i = d) {
        if (d + 1 < heap_n && heap[d + 1].g < heap[d].g) d++;
        if (heap[d].g >= g) break;
        heap[i] = heap[d];
    }
    heap[i].g = g, heap[i].k = k;
    return best;
}

void grid_flood(flood_t *z, int start, mask active, float max_g, int goal, int avoid, const int *goals, int n_goals)
{
    memset(z->from, NONE, S.n);
    z->start = start;
    z->from[start] = ORIGIN, z->g[start] = 0;
    heap_n = 0, heap_push(0, start);
    while (heap_n) {
        int k = heap_pop();
        if (z->from[k] & SETTLED) continue;
        z->from[k] |= SETTLED;
        float d = z->g[k];
        if (d > max_g || k == goal) break;
        if (n_goals) {
            int remaining = 0;
            for (int i = 0; i < n_goals && !remaining; i++) remaining = z->from[goals[i]] == NONE || !(z->from[goals[i]] & SETTLED);
            if (!remaining) break;
        }
        for (int r = 0; r < 8; r++) {
            if (!(S.ok[k] >> r & 1)) continue;
            int b = neighbour(k, r), known = z->from[b] != NONE;
            if (known && z->from[b] & SETTLED) continue;
            float new_g = d + DL[r] * (S.cost4[b] * 0.25f + (S.extra_cost ? S.extra_cost[b] : 0));
            if (known && new_g >= z->g[b]) continue;
            if (S.lines_of[k] >> r & 1) {
                mask w = grid_conds(k, r, active);
                if (w == IMPOSSIBLE) continue;
                new_g += 15 * __builtin_popcountll(w);
                if (avoid && (S.pillar[S.sec[b]] || (avoid == 2 && grid_tic < grid_avoid[S.sec[b]]))) continue;
                if (known && new_g >= z->g[b]) continue;
            }
            z->g[b] = new_g, z->from[b] = r;
            heap_push(new_g, b);
        }
    }
    for (int k = 0; k < S.n; k++)
        if (z->from[k] != NONE) z->from[k] &= ~SETTLED;
    // unsettled cells keep an approximate cost
}

static int prev_cell(const flood_t *z, int k) { return neighbour(k, OPPOSITE[z->from[k]]); }

int grid_path(const flood_t *z, int k, int *w, int max)
{
    int n = 0;
    for (int q = k; ; q = prev_cell(z, q)) {
        n++;
        if (z->from[q] == ORIGIN) break;
    }
    int i = n;
    for (int q = k; i--; q = i ? prev_cell(z, q) : q)
        if (i < max) w[i] = q;
    return MIN(n, max);
}

mask grid_needs(const flood_t *z, int k, mask active)
{
    mask m = 0;
    while (z->from[k] != ORIGIN) {
        int p = prev_cell(z, k);
        if (S.lines_of[p] >> z->from[k] & 1) m |= grid_conds(p, z->from[k], active);
        k = p;
    }
    return m;
}

int grid_dir(int a, int b)
{
    for (int d = 0; d < 8; d++)
        if (grid_step(a, d) == b) return d;
    return -1;
}

// --- planner ---

pkt grid_before_line(int i, float dist, pkt *mid)
{
    const line_t *l = &lines[i];
    float ax = l->v1->x >> 16, ay = l->v1->y >> 16, dx = l->dx >> 16, dy = l->dy >> 16, dl = hypotf(dx, dy);
    pkt m = {ax + dx / 2, ay + dy / 2};
    if (mid) *mid = m;
    return (pkt){m.x + dy / dl * dist, m.y - dx / dl * dist};
}

static int stand_before(int i, const flood_t *z)        // a reachable cell from which the line can be pressed (front side)
{
    const line_t *l = &lines[i];
    float ax = l->v1->x >> 16, ay = l->v1->y >> 16, dx = l->dx >> 16, dy = l->dy >> 16;
    int ahead = l->frontsector->iSectorID, best = -1;
    pkt m, p = grid_before_line(i, 30, &m);
    float best_o = 1e9f;
    crossing w[MAX_CROSSINGS];
    for (int a = -3; a <= 3; a++)
        for (int b = -3; b <= 3; b++) {
            int k = grid_cell(p.x + a * CELL, p.y + b * CELL);
            if (k < 0 || z->from[k] == NONE) continue;
            pkt q = grid_centre(k);
            if (S.sec[k] != ahead) {        // the use key must reach: no wall in between (E1M4: switch in a shallow recess)
                float dl = dist2(m.x, m.y, q.x, q.y);
                int n = grid_crossings(q.x, q.y, m.x - (m.x - q.x) / dl * 2, m.y - (m.y - q.y) / dl * 2, w), wrong = n < 0;
                for (int j = 0; j < n && !wrong; j++) {
                    int gap = 0;
                    OPTIONS(w[j].from, u, o1) OPTIONS(w[j].to, v, o2) gap |= MIN(o1->c, o2->c) > MAX(o1->f, o2->f);
                    wrong = !gap;
                }
                if (wrong) continue;
            }
            if (dx * (q.y - ay) - dy * (q.x - ax) >= 0 || dist2(q.x, q.y, m.x, m.y) > 56) continue;
            float o = dist2(q.x, q.y, p.x, p.y);
            if (o < best_o) best_o = o, best = k;
        }
    return best;
}

int grid_item_cell(float x, float y, const flood_t *z)
{
    // the engine checks horizontal distance (36) and lets the player reach up, so a key on a ledge can be taken from below (E1M7)
    int h = S.f0[grid_sector(x, y)], best = -1;
    float best_o = 1e9f;
    for (int a = -3; a <= 3; a++)
        for (int b = -3; b <= 3; b++) {
            int k = grid_cell(x + a * CELL, y + b * CELL);
            if (k < 0 || z->from[k] == NONE) continue;
            pkt q = grid_centre(k);
            int r = h - S.f0[S.sec[k]];
            if (MAX(fabsf(q.x - x), fabsf(q.y - y)) > 40 || r < -8 || r > 50) continue;
            float o = dist2(q.x, q.y, x, y);
            if (o < best_o) best_o = o, best = k;
        }
    return best;
}

static int is_use(int sp)
{
    return sp == 7 || sp == 18 || sp == 20 || sp == 23 || sp == 61 || sp == 62 || sp == 63 || sp == 70 || sp == 103;
}

int grid_trigger(int cond, const flood_t *z, plan_step *stp, float *cost)
{
    int present = 0;
    for (int j = 0; j < S.cond[cond].n_lines; j++) {
        int i = S.cond[cond].lines_of[j];
        if (is_use(S.spec[i])) {
            int k = stand_before(i, z);
            if (k < 0 || (present && z->g[k] >= *cost)) continue;
            *cost = z->g[k], present = 1;
            *stp = (plan_step){.kind = S_USE, .cond = cond, .cell = k, .beyond = -1, .line = i};
            grid_before_line(i, 30, &stp->aim);
            continue;
        }
        for (int p = 0; p < S.n_over; p++) {
            if (S.over[p].line != i) continue;
            int a = S.over[p].a, b = S.over[p].b;
            if (z->from[a] == NONE || z->from[b] == NONE) continue;
            float g = z->g[a] + (S.secret ? 300 * nukage_nearness(b) : 0);   // a line drawn across the bridge at an angle: cross it in the middle
            if (present && g >= *cost) continue;
            *cost = g, present = 1;
            *stp = (plan_step){.kind = S_CROSS, .cond = cond, .cell = a, .beyond = b, .line = i, .aim = grid_centre(b)};
        }
    }
    return present;
}

typedef struct { plan_step runner_tick; mask needs; uint8_t present; } method;
static BIG method how[64];
static mask added;
static plan_step *plan_out;
static int plan_n, plan_max;

static void append_step(mask conditions)
{
    // order by type; on the boss map, lifts come after supplies
    for (int round_no = 0; round_no < 2; round_no++)
        for (int type_ = 0; type_ <= C_SUPPLY; type_++)
            for (;;) {
                int best = -1;
                for (int w = 0; w < S.n_conds; w++)
                    if (conditions & BIT(w) && S.cond[w].type_ == type_ && (S.boss && type_ == C_LIFT) == round_no
                        && (best < 0 || S.cond[w].nr < S.cond[best].nr)) best = w;
                if (best < 0) break;
                conditions &= ~BIT(best);
                if (!how[best].present || added & BIT(best)) continue;
                added |= BIT(best);
                append_step(how[best].needs);
                if (!(S.onsite_conds & BIT(best)) && plan_n < plan_max) plan_out[plan_n++] = how[best].runner_tick;
            }
}

int grid_plan(int start, mask skip_item, plan_step *plan, int max)
{
    static BIG method fresh[64];
    static const pkt ARENA = {40, 2960};    // E1M8: open space west of the barons' podium
    mask active = skip_item | BIT(0);
    plan_step goal;
    mask pots_end = 0;
    memset(how, 0, sizeof how);
    int exit_line = S.secret ? 51 : 11;
    for (int round_no = 0; ; round_no++) {
        if (round_no > 40) return 0;
        grid_flood(&Z1, start, active, FAR_AWAY, -1, 0, NULL, 0);
        int present = 0, exits = 0;
        for (int i = 0; i < numlines && !present; i++) {
            if (S.spec[i] != exit_line) continue;
            exits = 1;
            int k = stand_before(i, &Z1);
            if (k < 0) continue;
            goal = (plan_step){.kind = S_EXIT, .cond = -1, .cell = k, .beyond = -1, .line = i};
            grid_before_line(i, 30, &goal.aim);
            pots_end = grid_needs(&Z1, k, active), present = 1;
        }
        if (S.boss && !exits) {        // E1M8: teleport to the sector that hurts and ends the episode
            float best = 1e18f;
            for (int p = 0; p < S.n_over; p++) {
                int i = S.over[p].line, a = S.over[p].a, to_end = 0;
                if (!teleport(i)) continue;
                for (int s = 0; s < numsectors; s++) to_end |= sectors[s].tag == lines[i].tag && S.sec_special[s] == 11;
                if (!to_end || Z1.from[a] == NONE || S.sec[a] != lines[i].frontsector->iSectorID || Z1.g[a] >= best) continue;
                best = Z1.g[a], present = 1;
                goal = (plan_step){.kind = S_TELEPORT, .cond = -1, .cell = a, .beyond = S.over[p].b, .line = i, .aim = grid_centre(S.over[p].b)};
            }
            if (present) pots_end = grid_needs(&Z1, goal.cell, active);
        }
        if (present) break;
        memset(fresh, 0, sizeof fresh);
        mask was_added = 0, supplies = 0, lifts = 0;
        for (int w = 0; w < S.n_conds; w++) {
            if (S.cond[w].type_ == C_LIFT) lifts |= BIT(w);
            if (S.cond[w].type_ == C_SUPPLY && active & BIT(w)) supplies |= BIT(w);
        }
        for (int i = 0; i < 3; i++) {
            if (!S.has_key[i] || active & BIT(i + 1)) continue;
            int k = grid_item_cell(S.keys[i].x, S.keys[i].y, &Z1);
            if (k < 0) continue;
            fresh[i + 1] = (method){{.kind = S_KEY, .cond = i + 1, .cell = k, .beyond = -1, .line = -1, .aim = S.keys[i]}, grid_needs(&Z1, k, active), 1};
        }
        for (int i = 0; i < S.n_things; i++) {
            int w = get_cond(C_SUPPLY, i);
            if (w < 0 || active & BIT(w)) continue;
            int k = grid_item_cell(S.supply_xy[i].x, S.supply_xy[i].y, &Z1);
            if (k < 0) continue;
            mask needs = grid_needs(&Z1, k, active);
            if (!S.supplies && needs & lifts) continue;
            fresh[w] = (method){{.kind = S_SUPPLY, .cond = w, .cell = k, .beyond = -1, .line = -1, .aim = S.supply_xy[i]}, needs, 1};
        }
        if (S.boss) {
            int w = get_cond(C_BOSS, 666), k = grid_nearest(ARENA.x, ARENA.y);
            if (!(active & BIT(w)) && Z1.from[k] != NONE)
                fresh[w] = (method){{.kind = S_BOSS, .cond = w, .cell = k, .beyond = -1, .line = -1, .aim = ARENA}, grid_needs(&Z1, k, active) | supplies, 1};
        }
        for (int w = 0; w < S.n_conds; w++) {
            float cost;
            plan_step stp;
            if (!(active & BIT(w)) && !fresh[w].present && grid_trigger(w, &Z1, &stp, &cost))
                fresh[w] = (method){stp, grid_needs(&Z1, stp.cell, active), 1};
        }
        if (S.secret) {                      // only steps that leave a way back (the line above the nukage is tempting right away)
            mask good = 0;
            for (int w = 0; w < S.n_conds; w++) {
                if (!fresh[w].present) continue;
                grid_flood(&Z2, fresh[w].runner_tick.beyond >= 0 ? fresh[w].runner_tick.beyond : fresh[w].runner_tick.cell, active, FAR_AWAY, start, 0, NULL, 0);
                if (Z2.from[start] == NONE) continue;
                good |= BIT(w);
                fresh[w].needs |= grid_needs(&Z2, start, active);
            }
            for (int w = 0; w < S.n_conds && good; w++) fresh[w].present &= good >> w & 1;
        }
        for (int w = 0; w < S.n_conds; w++)
            if (fresh[w].present) how[w] = fresh[w], was_added |= BIT(w);
        if (!was_added) return 0;
        active |= was_added;
    }
    added = 0, plan_out = plan, plan_n = 0, plan_max = max - 1;
    if (S.supplies)                           // weapons first, then keys
        for (int i = 0; i < S.n_things; i++) append_step(BIT(get_cond(C_SUPPLY, i)));
    append_step(pots_end);
    plan[plan_n++] = goal;
    return plan_n;
}
