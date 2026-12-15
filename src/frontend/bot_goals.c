/*
 * astro-bot's goals (bot.h).
 *
 *   full     play the whole game: the final boss can only be hurt by RAIDEN's
 *            mega bomb, so collect RAIDEN's parts and no other ship's, keep
 *            energy, and assemble RAIDEN at the boss
 *   ships    fly special ships 1-8 (ALPHA..POWER) one after another; and
 *   ships:N[,M...]  the listed ones (1-9): collect a ship's parts and no
 *            other ship's, keep the energy it needs, assemble it as soon as
 *            it can be and stay in it, so its weapons get used (for test
 *            coverage, docs/plan.md); RAIDEN at the final boss is the full
 *            goal's
 *   pickups:K[p1|p2][,...]  take capsule items of kind K (0-31), with the
 *            given player or with either; the run ends when all are taken
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"

static int popcount(uint32_t x) { int n = 0; while (x) { n += x & 1; x >>= 1; } return n; }

/* The pilot's parts (bot.h, PILOT). */
static int parts_of(int ship) { return popcount(rd32(PILOT(VA_PARTS)) >> (3 * (ship - 1)) & 7); }
static int parts_except(int ship) { return popcount(rd32(PILOT(VA_PARTS)) & 0x07ffffffu & ~(7u << (3 * (ship - 1)))); }
/* The other player's parts, all of them a hindrance: a capsule's part
 * depends on both players' parts together (OR'd), so any of the other
 * player's steers the capsules to that ship (its next part, or a part the
 * pilot then can't get). */
static int parts_partner(void)
{
    return g_players == 2 ? popcount(rd32(VA_PARTS + (uint32_t)(1 - g_pilot) * PLAYER2) & 0x07ffffffu) : 0;
}
static int energy_needed(int ship) { return ship <= 3 ? 8 : ship <= 6 ? 16 : 24; }

/* Assembling can start: the set is complete, the energy suffices, the main
 * ship is flying and fire 2 is not ignored. */
static bool can_assemble(int ship)
{
    return shell_current_level >= 1 && shell_current_level <= 6 && parts_of(ship) == 3 &&
           mem[PILOT(VA_ENERGY)] >= energy_needed(ship) && mem[PILOT(VA_SHIP)] == 0 && mem[PILOT(VA_WINDOW)] == 0 &&
           MEM_RD(PILOT(VA_RESPAWN), 2) == 0;
}

/* ---- full: the whole game ------------------------------------------------ */

/* Progress towards RAIDEN (special ship 9): parts collected (3 once
 * completed; assembling uses the parts up but the completed set stays
 * recorded). Any other ship's part blocks it: capsules offer the next part of
 * a started set first, and a new set wipes the others. */
#define RAIDEN_PART_WEIGHT 3e8      /* less than a ship (1e9), more than any score */
#define OTHER_PART_WEIGHT 2e8
#define ENERGY_WEIGHT 2000.0        /* RAIDEN needs 24 */

static int raiden_parts(void)
{
    if ((rd32(PILOT(VA_COMPLETE)) >> 24 & 7) == 7) return 3;
    return parts_of(9);
}

static double full_value(void)
{
    return RAIDEN_PART_WEIGHT * raiden_parts() - OTHER_PART_WEIGHT * (parts_except(9) + parts_partner()) +
           ENERGY_WEIGHT * mem[PILOT(VA_ENERGY)];
}

/* Only at the dome, while it is alive and can be hit. */
static bool full_assemble_ready(void)
{
    return shell_current_level == 6 && (int32_t)rd32(VA_BOSS) > 0 && MEM_RD(VA_BOSS_SHIELD, 2) == 0 &&
           can_assemble(9);
}

static void full_describe(char *buf, size_t size)
{
    snprintf(buf, size, "energy %d raiden %d other %d partner %d boss %d", mem[PILOT(VA_ENERGY)], raiden_parts(), parts_except(9),
             parts_partner(), (int)rd32(VA_BOSS));
}

static const bot_goal k_full = {"full", full_value, full_assemble_ready, full_describe, NULL, NULL};

/* ---- ships: fly a set of special ships ------------------------------------ */

/* The targets are flown one after another. A capsule's part goes to the
 * first ship of its mask whose set is started, else to the last one with no
 * part; complete sets (three parts, kept as complete after assembling) are
 * skipped, and a new set wipes the incomplete ones (Script_Run at 0x41f84b,
 * docs/modules.md). So the order is the game's, and every part capsule
 * matters: levels 1 and 2 hold just enough for ships 1, 4, 3, 5, 6 and the
 * start of 2. A ship counts as flown once it has been assembled; when every
 * target has flown, they all count as not flown again. Progress: all parts
 * of targets not flown yet (a set kept for later still counts, and a part
 * that wipes a started set scores less), less any other ship's parts.
 * Assembling trades three parts for a flown ship and flying it; both stay
 * below a life. */
#define FLOWN_WEIGHT 6e8
#define IN_SHIP_WEIGHT 3e8
#define SHIP_PART_WEIGHT 2e8

static uint32_t g_targets, g_flown;   /* bit n: ship n */
static int g_rounds;                  /* times every target has flown */

static uint32_t unflown(void)
{
    uint32_t u = g_targets & ~g_flown;
    return u ? u : g_targets;
}

/* A flight counts when the ship appears (assembled). */
static void ships_frame(void)
{
    static int prev;
    const int s = mem[PILOT(VA_SHIP)], was = prev;
    prev = s;
    if (s != was && shell_current_level >= 1 && shell_current_level <= 6 && s >= 1 && s <= 9 && (g_targets >> s & 1)) {
        g_flown |= 1u << s;
        if ((g_targets & ~g_flown) == 0) { g_rounds++; g_flown = 0; }   /* every target flown: start over */
    }
}

static double ships_value(void)
{
    const uint32_t u = unflown();
    int mine = 0, other = parts_partner(), need = 0;
    for (int s = 1; s <= 9; s++) {
        if (u >> s & 1) {
            mine += parts_of(s);
            if (energy_needed(s) > need) need = energy_needed(s);
        } else {
            other += parts_of(s);
        }
    }
    const int ship = mem[PILOT(VA_SHIP)], e = mem[PILOT(VA_ENERGY)];
    const int flights = g_rounds * popcount(g_targets) + popcount(g_flown);
    return FLOWN_WEIGHT * flights + IN_SHIP_WEIGHT * (ship >= 1 && ship <= 9 && (g_targets >> ship & 1)) +
           SHIP_PART_WEIGHT * mine - OTHER_PART_WEIGHT * other + ENERGY_WEIGHT * (e < need ? e : need);
}

static bool ships_assemble_ready(void)
{
    const uint32_t u = unflown();
    for (int s = 1; s <= 9; s++)
        if ((u >> s & 1) && can_assemble(s)) return true;
    return false;
}

static void ships_describe(char *buf, size_t size)
{
    char parts[10];
    for (int s = 1; s <= 9; s++) parts[s - 1] = (char)('0' + parts_of(s));
    parts[9] = 0;
    snprintf(buf, size, "energy %d ship %d parts %s flown %03x round %d", mem[PILOT(VA_ENERGY)], mem[PILOT(VA_SHIP)], parts,
             g_flown >> 1, g_rounds);
}

static const bot_goal k_ships = {"ships", ships_value, ships_assemble_ready, ships_describe, ships_frame, NULL};

/* ---- pickups: take given capsule items ------------------------------------- */

/* Capsules (Capsules_Update 0x4234be): state 1 closed, 2-15 opening, 0x10
 * open; contents word: high byte 1-27 a ship part, otherwise the item's kind in
 * the low byte (0xff: chosen when it opens), 0x8000 nothing (any more). The
 * script's choice among a capsule's possible contents uses the random seed
 * (Script_Run at 0x41f830), which depends on the play, so a rollout in which a
 * wanted kind appears scores more and the search steers towards it.
 *
 * Each step towards taking a wanted item is worth more than the one before,
 * and all of them less than a life. An item counts for the player nearest to it
 * when it is taken (both boxes touching it is player 1's: its contacts run
 * first); the profiling build tells for certain which handler ran. */
#define VA_CAPSULES 0x51f3b8u
#define CAPSULE_SLOTS 16            /* slots 1..16 */
#define VA_PLAYER_X 0x470164u
#define VA_PLAYER_Y 0x470166u
#define VA_VIEW_X   0x4b1f9au
#define TAKEN_WEIGHT 8e8
#define OPEN_WEIGHT 3e8
#define NEAR_OPEN_WEIGHT 2e8        /* at distance 0 */
#define CLOSED_WEIGHT 1e8
#define UNDER_WEIGHT 5e7            /* lined up below a closed one */
#define MAX_WANTS 32
#define DONE_DELAY 200              /* frames played on after the last one */

static struct { int kind, player; bool taken; } g_wants[MAX_WANTS];   /* player 0, 1; -1 either */
static int g_nwants;
static unsigned g_done_frames;

static int wanted(int kind, int player)
{
    for (int i = 0; i < g_nwants; i++)
        if (!g_wants[i].taken && g_wants[i].kind == kind && (player < 0 || g_wants[i].player < 0 || g_wants[i].player == player))
            return i;
    return -1;
}

static bool in_game(int player) { return rd32(VA_INGAME) >> player & 1; }

/* The kind of the item in a capsule, -1 for a part, nothing or a kind still
 * to be chosen. */
static int item_of(uint32_t e)
{
    const unsigned c = (unsigned)MEM_RD(e + 6, 2), hi = c >> 8;
    if (c == 0x8000 || (hi >= 1 && hi <= 0x1b) || (c & 0xff) > 0x1f) return -1;
    return (int)(c & 0xff);
}

/* Offsets from a player to a capsule, in pixels (the pickup boxes of
 * Pickups_Collect, relative to the player's position). */
static void offset_to(uint32_t e, int player, int *dx, int *dy)
{
    const uint32_t p = (uint32_t)player * PLAYER2;
    *dx = (int16_t)(MEM_RD(e + 2, 2) - MEM_RD(VA_VIEW_X, 2)) - (int16_t)MEM_RD(VA_PLAYER_X + p, 2);
    *dy = (int16_t)MEM_RD(e + 4, 2) / 30 - 43 - (int16_t)MEM_RD(VA_PLAYER_Y + p, 2);
}

static int distance_to(uint32_t e, int player)
{
    int dx, dy;
    offset_to(e, player, &dx, &dy);
    return abs(dx) + abs(dy);
}

static void pickups_frame(void)
{
    static int prev[CAPSULE_SLOTS + 1];              /* the open item in each slot + 1, 0 none */
    const bool playing = shell_current_level >= 1 && shell_current_level <= 6;
    bool all = true;
    for (int i = 1; i <= CAPSULE_SLOTS; i++) {
        const uint32_t e = VA_CAPSULES + 8u * (uint32_t)i;
        const bool open = playing && MEM_RD(e, 2) == 0x10;
        const int was = prev[i] - 1;
        prev[i] = open ? item_of(e) + 1 : 0;
        if (was < 0 || !open || MEM_RD(e + 6, 2) != 0x8000) continue;
        int pl = 0;
        if (g_players == 2 && (!in_game(0) || (in_game(1) && distance_to(e, 1) < distance_to(e, 0)))) pl = 1;
        const int w = wanted(was, pl);
        if (w >= 0) g_wants[w].taken = true;
    }
    for (int i = 0; i < g_nwants; i++) all &= g_wants[i].taken;
    if (all) g_done_frames++;
}

static double pickups_value(void)
{
    double v = 0;
    for (int i = 0; i < g_nwants; i++) v += TAKEN_WEIGHT * g_wants[i].taken;
    if (shell_current_level < 1 || shell_current_level > 6) return v;
    double best = 0;                                 /* the capsule furthest along */
    for (int i = 1; i <= CAPSULE_SLOTS; i++) {
        const uint32_t e = VA_CAPSULES + 8u * (uint32_t)i;
        const int state = (int)MEM_RD(e, 2);
        if (state < 1 || state > 0x10) continue;
        const int kind = item_of(e);
        if (kind < 0) continue;
        for (int pl = 0; pl < g_players; pl++) {
            if (!in_game(pl) || wanted(kind, pl) < 0) continue;
            double u;
            int dx, dy;
            offset_to(e, pl, &dx, &dy);
            if (state == 1) {
                const bool below = dy > -60 - 400 && dy < 0;       /* on the screen above the player */
                u = CLOSED_WEIGHT + (below && abs(dx) < 400 ? UNDER_WEIGHT * (1 - abs(dx) / 400.0) : 0);
            } else {
                const int d = abs(dx) + abs(dy);
                u = OPEN_WEIGHT + (d < 1000 ? NEAR_OPEN_WEIGHT * (1 - d / 1000.0) : 0);
            }
            if (u > best) best = u;
        }
    }
    /* whole numbers, like every other term (fitness) */
    return v + (double)(long long)best;
}

static bool pickups_assemble_ready(void) { return false; }
static bool pickups_done(void) { return g_done_frames > DONE_DELAY; }

static void pickups_describe(char *buf, size_t size)
{
    size_t n = (size_t)snprintf(buf, size, "pickups");
    for (int i = 0; i < g_nwants && n < size; i++)
        n += (size_t)snprintf(buf + n, size - n, " %d%s%s", g_wants[i].kind,
                              g_wants[i].player < 0 ? "" : g_wants[i].player ? "p2" : "p1", g_wants[i].taken ? "+" : "-");
}

static const bot_goal k_pickups = {"pickups", pickups_value, pickups_assemble_ready, pickups_describe, pickups_frame,
                                   pickups_done};

static const bot_goal *pickups_select(const char *p)
{
    for (g_nwants = 0; g_nwants < MAX_WANTS; g_nwants++) {
        char *end;
        const long k = strtol(p, &end, 10);
        int player = -1;
        if (end == p || k < 0 || k > 31) return NULL;
        if (*end == 'p') {
            if (end[1] != '1' && end[1] != '2') return NULL;
            player = end[1] - '1';
            if (player >= g_players) return NULL;
            end += 2;
        }
        g_wants[g_nwants].kind = (int)k;
        g_wants[g_nwants].player = player;
        if (*end == 0) { g_nwants++; return &k_pickups; }
        if (*end != ',') return NULL;
        p = end + 1;
    }
    return NULL;
}

const bot_goal *bot_goal_select(const char *spec)
{
    if (!spec || !*spec || strcmp(spec, "full") == 0) return &k_full;
    if (strcmp(spec, "ships") == 0) {
        g_targets = 0x1fe;                                     /* ALPHA..POWER */
        return &k_ships;
    }
    if (strncmp(spec, "ships:", 6) == 0) {
        const char *p = spec + 6;
        g_targets = 0;
        for (;;) {
            char *end;
            long n = strtol(p, &end, 10);
            if (end == p || n < 1 || n > 9) return NULL;
            g_targets |= 1u << n;
            if (*end == 0) break;
            if (*end != ',') return NULL;
            p = end + 1;
        }
        return &k_ships;
    }
    if (strncmp(spec, "pickups:", 8) == 0) return pickups_select(spec + 8);
    return NULL;
}
