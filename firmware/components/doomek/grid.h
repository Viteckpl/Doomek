// A 16x16 navigation grid with conditions (keys, doors, lifts, switches), and planning on it.
#ifndef GRID_H
#define GRID_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "doomstat.h"
#include "doomtype.h"
#include "p_mobj.h"
#include "r_state.h"

#ifdef DOOMEK_PC
#define BIG                                // large static tables: in PSRAM on the board, internal memory is for the picture
#else
#include "esp_attr.h"
#define BIG EXT_RAM_BSS_ATTR
#endif

#define CELL 16
#define PLAYER_RADIUS 16
#define STEP_HEIGHT 24
#define PLAYER_HEIGHT 56
#define PI_F 3.14159265f
#define FAR_AWAY 1e18f
#define MAX_CROSSINGS 48

typedef uint64_t mask;                     // a set of conditions
#define BIT(w) ((mask)1 << (w))
#define IMPOSSIBLE ((mask)-1)

typedef struct { float x, y; } pkt;

enum { C_BOSS, C_DOORS, C_KEY, C_LOWER, C_OPEN, C_RAISE, C_STAIRS, C_LIFT, C_SUPPLY };   // the order matters for planning
typedef struct {
    uint8_t type_;
    int16_t nr;                             // line tag, key number (0-2) or supply number
    int16_t lines_of[8], n_lines;            // what triggers it
    int16_t secs[24], n_sectors;
} cond_t;

typedef struct { int16_t f, c; int8_t cond; } option_t;     // cond -1 = initial state
typedef struct { int16_t line, from, to; float t; } crossing;

enum { S_USE, S_CROSS, S_KEY, S_SUPPLY, S_BOSS, S_EXIT, S_TELEPORT, S_ITEM };
typedef struct {
    uint8_t kind;
    int8_t cond;
    int cell, beyond;                         // beyond: the cell past the line, or -1
    int16_t line;
    pkt aim;
    mobj_t *thing;
} plan_step;

typedef struct { float *g; uint8_t *from; int start; } flood_t;     // from: direction of entry (8 = origin, 255 = unreachable)

typedef struct {
    int x0, y0, width_, height_, n;               // n: number of reachable cells; only these have numbers and room in the tables
    uint32_t *present, *rank, *at_field;         // bitmap of fields; cells before a given word; cell -> field (y * width_ + x)
    uint8_t *sec;                           // cell -> sector
    uint8_t *ok, *lines_of, *cost4, *room;     // direction masks: possible / crosses a line; entry cost * 4; free room 0-16 (255 = unknown)
    uint32_t *pool_at, *lined, *lined_rank;      // position in the crossing pool, only for cells with lines (bitmap with ranks)
    int16_t *pool;
    int pool_n, pool_max;
    float *extra_cost;                         // extra cost near nukage (only on the way to the secret exit)
    int16_t *spec, *sec_special, *tag_sek;     // specials at the start of the map (the engine clears them after use)
    int16_t *f0, *c0;
    option_t *options;                           // MAX_OPTIONS per sector
    uint8_t *n_options, *skip_initial, *pillar;
    int8_t *manual;                         // sector: -1 not a door, 0 plain, 1-3 key
    cond_t cond[64];
    int n_conds;
    mask self_closing, onsite_conds;
    struct { int16_t line; int a, b; } *over;
    int n_over, over_max;
    int secret, boss, supplies, running;       // map settings
    pkt solids[200];
    int n_solids, solids_r[200];
    pkt supply_xy[16];                      // supplies in order
    int supply_type[16], n_things;
    pkt keys[3];
    int has_key[3];
} grid_t;
#define MAX_OPTIONS 8

extern grid_t S;

void grid_build(void);
int grid_cell(float x, float y);                    // -1 outside the map
pkt grid_centre(int k);
int grid_nearest(float x, float y);
int grid_sector(float x, float y);
int grid_crossings(float ax, float ay, float bx, float by, crossing *w);  // the count, or -1 for a wall
int grid_step(int k, int d);                          // neighbouring cell or -1


mask grid_conds(int k, int d, mask active);      // IMPOSSIBLE = no way
int grid_passable_now(int s, int t);                         // can the player pass from sector s to t right now, according to the engine
int grid_blocked(int k, int d, crossing *b);     // is the step impossible right now; b = which line
int grid_dir(int a, int b);
int grid_segment(float ax, float ay, float bx, float by);
int grid_clear(float ax, float ay, float bx, float by, float width_);
int grid_no_drop(float ax, float ay, float bx, float by, float lowest);
void grid_flood(flood_t *z, int start, mask active, float max_g, int goal, int avoid, const int *goals, int n_goals);   // avoid: 1 = pillars, 2 = pillars and sectors on the avoid list
int grid_path(const flood_t *z, int k, int *w, int max);
mask grid_needs(const flood_t *z, int k, mask active);
int grid_trigger(int cond, const flood_t *z, plan_step *stp, float *cost);
int grid_item_cell(float x, float y, const flood_t *z);
pkt grid_before_line(int i, float dist, pkt *mid);
void grid_make_permanent(int cond);
int grid_room(float x, float y);
int grid_plan(int start, mask skip_item, plan_step *plan, int max);
int grid_hurts(int s);
extern int32_t *grid_avoid;                          // sector -> tic until which routes avoid it
extern int grid_tic;
extern flood_t Z1, Z2;

#define F(s) (sectors[s].floorheight >> 16)
#define C(s) (sectors[s].ceilingheight >> 16)
static inline float dist2(float ax, float ay, float bx, float by) { return hypotf(ax - bx, ay - by); }
static inline float angle_to(float x, float y, float tx, float ty) { return atan2f(ty - y, tx - x) * (180 / PI_F); }
static inline float angle_diff(float a, float b)
{
    float d = fmodf(a - b + 180, 360);
    return (d < 0 ? d + 360 : d) - 180;
}
#endif
