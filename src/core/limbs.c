/*
 * The machinery that the bosses of levels 2 and 3 share (stage C,
 * docs/plan.md), in plain C; see limbs.h. The original has every routine
 * twice, once per boss.
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"
#include "limbs.h"

#define G_LEFT    0x46ffa4u   /* word */
#define G_SEED    0x46ffa6u   /* word: the random seed */
#define G_SMOKE_X 0x46ff64u   /* dwords: the middle of its smoke */
#define G_SMOKE_Y 0x46ff5cu

/* ---- health ------------------------------------------------------------------------------------- */

/* 0x42930f, 0x42cd17 */
void boss_smoke(uint32_t smoke, place at)
{
    wr32(G_SMOKE_Y, at.y);
    wr32(G_SMOKE_X, at.x);
    static const piece_kind k_cloud = {0x40, 0x36, 1, 1, 1, 1, 0x10};
    const uint32_t level = GET(smoke_state, smoke, level);
    if (!level) return;
    add32_at(AT(smoke_state, smoke, wait), (uint32_t)-2);
    if ((int32_t)GET(smoke_state, smoke, wait) > 0) return;
    SET(smoke_state, smoke, wait, 0x19 - level / 0x28);
    for (uint32_t n = level / 0x258 + 1; n; n--) {
        if (!free_slot200()) continue;
        const uint32_t kind = rd16(G_SEED) & 7u, frames = B2_GET(smoke_pictures[kind]), spread = GET(smoke_state, smoke, spread);
        if (!(uint16_t)spread) rt_divide_error();
        uint32_t y = ((uint32_t)(core_random() % (uint16_t)spread) - spread / 2) << 14;
        uint32_t x = ((uint32_t)(core_random() % (uint16_t)spread) - spread / 2) << 14;
        y = (uint32_t)((int32_t)((y + rd32(G_SMOKE_Y) - 0x1b0000u) * 0x3c) >> 16);
        x = (uint32_t)((int32_t)(x + rd32(G_SMOKE_X) - 0x200000u) >> 15);
        piece(frames, 0, (uint16_t)x, (uint16_t)y, &k_cloud);
        if (!(rd16(G_SEED) & 1)) sound_panned(0x447c04, x + 0x40, 0x3ac + 8 * kind);
    }
}

void health_smoke(uint32_t health, uint32_t smoke, place at)
{
    if (!rd16(health + 2)) rt_divide_error();
    const uint32_t lost = 0x258 - ((uint32_t)rd16(health) << 8) / rd16(health + 2);
    if (lost <= 0x258) SET(smoke_state, smoke, level, lost);
    boss_smoke(smoke, (place){((uint32_t)rd16(G_SCROLL_X) << 15) + at.x, at.y});
}

/* 0x42975e, 0x42d0fc */
uint16_t health_stage(uint32_t e, uint32_t blink, unsigned whole)
{
    static const uint8_t period[9] = {8, 8, 8, 8, 8, 8, 9, 0xa, 1}, on[9] = {6, 5, 4, 3, 2, 1, 1, 1, 0};
    if (!rd16(e + 2)) rt_divide_error();
    const uint16_t stage = (uint16_t)(rd16(e) / rd16(e + 2));
    const unsigned row = (stage < whole ? stage : whole) + 8 - whole;
    wr16(blink, period[row]);
    wr16(blink + 2, on[row]);
    return stage;
}

void delays_at(const fire_delay *k, unsigned n, uint16_t stage)
{
    static const uint8_t k_below[4] = {10, 6, 2, 1};
    for (; n; n--, k++) {
        uint16_t v = rd16(k->from);
        for (unsigned i = 0; i < 4 && stage < k_below[i]; i++) v = (uint16_t)(v - k->less[i]);
        wr16(k->to, v);
    }
}
void delays_shorten(const fire_delay *k, unsigned n)
{
    for (; n; n--, k++)
        if (s16(k->to) > k->floor) add16_at(k->to, -1);
}

/* ---- moving --------------------------------------------------------------------------------------- */

uint32_t phase_pace(uint16_t stage) { return stage >= 14 ? 4 : stage >= 8 ? 4 + 2 * (14u - stage) : 0x18u - stage; }

/* 0x4299b8, 0x42d318 */
void boss_path(uint32_t path, uint32_t scale, uint32_t speed, uint32_t origin, uint32_t pos)
{
    if (!GET(path_place, path, path)) return;
    const uint32_t points = GET(path_place, path, path) + rd32(G_ARENA_BASE);
    uint32_t at = GET(path_place, path, at);
    wr32(pos, (uint32_t)s16(points + at) * scale + rd32(origin));
    wr32(pos + 4, (uint32_t)s16(points + at + 2) * scale + rd32(origin + 4));
    const uint32_t step = ((rd32(speed) + 0x8000u) >> 16) << 2;
    at += step > 0x20 ? 0x20 : step;
    SET(path_place, path, at, rd16(points + at) == 0x8000 ? 0 : at);
}

/* 0x429a5f, 0x42d38b, 0x42d3c8 */
void step_to(uint32_t at)
{
    const int32_t target = (int32_t)GET(glide, at, target), step = (int32_t)GET(glide, at, step);
    if ((int32_t)GET(glide, at, value) == target) return;
    const int32_t v = (int32_t)(GET(glide, at, value) + (uint32_t)step);
    SET(glide, at, value, (uint32_t)((step < 0 ? v < target : v > target) ? target : v));
}

/* Whether a shake ends (its curve reads 0x80000000); its entry is free then. */
static bool shake_over(uint32_t e, uint32_t curve, uint32_t count)
{
    if (rd32(curve) != 0x80000000u) return false;
    wr16(e, 0);
    add16_at(count, -1);
    return true;
}

/* 0x429a9c, 0x42d405: an angle, a strength and a curve. */
void shakes(uint32_t count, uint32_t before, uint32_t pos)
{
    uint32_t e = before;
    for (uint16_t n = rd16(count); n; n--) {
        do e += sizeof(shake_record); while (!GET(shake_record, e, active));
        wr16(G_LEFT, n);
        const uint32_t curve = GET(shake_record, e, curve);
        if (!shake_over(e, curve, count)) {
            const uint32_t across = GET(shake_record, e, strength);
            const place w = way(GET(shake_record, e, angle), (uint32_t)((int32_t)(across * 0xd555u) >> 16), across);
            const int32_t v = (int32_t)rd32(curve);
            add32_at(pos + 4, 0u - (uint32_t)(((int64_t)(int32_t)w.y * v) >> 24));
            add32_at(pos, (uint32_t)(((int64_t)(int32_t)w.x * v) >> 24));
            add32_at(AT(shake_record, e, curve), GET(shake_record, e, step));
        }
        wr16(G_LEFT, (uint16_t)(n - 1));
    }
}

/* 0x429b5f, 0x42d4c8: a strength and a curve. */
uint32_t twists(uint32_t count, uint32_t before, uint32_t angle)
{
    uint32_t e = before;
    for (uint16_t n = rd16(count); n; n--) {
        do e += sizeof(twist_record); while (!GET(twist_record, e, active));
        const uint32_t curve = GET(twist_record, e, curve);
        if (!shake_over(e, curve, count)) {
            angle = degrees(angle + (uint32_t)(((int64_t)(int32_t)GET(twist_record, e, strength) * (int32_t)rd32(curve)) >> 10));
            add32_at(AT(twist_record, e, curve), GET(twist_record, e, step));
        }
        wr16(G_LEFT, (uint16_t)(n - 1));
    }
    return angle;
}

/* 0x42ab8a, 0x42e1d1 */
uint32_t turned(uint32_t angle, uint32_t to, uint32_t most)
{
    int32_t d = (int32_t)(to - angle);
    if (d > 0xb40000) d -= (int32_t)CIRCLE;
    else if (d < -0xb40000) d += (int32_t)CIRCLE;
    if (d >= (int32_t)most) d = (int32_t)most;
    if (d <= -(int32_t)most) d = -(int32_t)most;
    return degrees(angle + (uint32_t)d);
}

/* 0x42aa58, 0x42e178 */
uint32_t angle_to_player(uint32_t pos, uint32_t ret)
{
    const int32_t x = (int32_t)rd32(pos), y = (int32_t)rd32(pos + 4);
    pick_nearer_player((uint16_t)(y >> 15), (uint16_t)(x >> 15));
    const uint32_t dx = ((uint32_t)(s16(G_TARGET_X) + 0x20) << 5) - (uint32_t)((int32_t)((uint32_t)x + 0x200) >> 10);
    const uint32_t dy = (uint32_t)((int32_t)((uint32_t)y + 0x200) >> 10) - ((uint32_t)(s16(G_TARGET_Y) + 0x24) << 5);
    WR_REG(R_ECX, 4, dx);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)(dy * 0x13333u) >> 16));
    core_call(f_42aab2, ret);
    return (uint32_t)(uint16_t)EBX << 15;
}

uint32_t picture_state(uint32_t flash_list, uint32_t flash_left, uint32_t period)
{
    const uint32_t left = rd32(flash_left), state = left ? rd32(left + rd32(flash_list)) : 0;
    if (state) return state;
    if (!rd16(period)) rt_divide_error();
    return rd16(G_FRAME) % rd16(period) < rd16(period + 2) ? 4 : 0;
}

/* ---- the limbs -------------------------------------------------------------------------------------- */

/* 0x42b030, 0x42e61e */
void limb_move(uint32_t motion, uint32_t next, uint32_t step)
{
    SET(limb_motion, motion, draws_in, 1);
    SET(limb_motion, motion, reaches_out, 0);
    SET(limb_motion, motion, next_path, next);
    SET(limb_motion, motion, step, step);
    SET(limb_motion, motion, limit, 0x10000);
}

/* 0x42ad07, 0x42e241 */
void limb_reach(uint32_t motion)
{
    const uint32_t step = GET(limb_motion, motion, step);
    if (GET(limb_motion, motion, draws_in)) {
        const int64_t left = (int64_t)(int32_t)GET(limb_motion, motion, reach) - (int32_t)step;
        SET(limb_motion, motion, reach, (uint32_t)left);
        if (left <= 0) {
            SET(limb_motion, motion, reach, 0);
            SET(limb_motion, motion, draws_in, 0);
            SET(limb_motion, motion, reaches_out, 1);
            SET(limb_motion, motion, on.path, GET(limb_motion, motion, next_path));
            SET(limb_motion, motion, on.at, 0);
        }
    }
    if (GET(limb_motion, motion, reaches_out)) {
        add32_at(AT(limb_motion, motion, reach), step);
        if ((int32_t)GET(limb_motion, motion, reach) >= (int32_t)GET(limb_motion, motion, limit)) {
            SET(limb_motion, motion, reach, GET(limb_motion, motion, limit));
            SET(limb_motion, motion, reaches_out, 0);
        }
    }
}

/* 0x42aee4, 0x42e495 */
void limb_follow(uint32_t motion, uint32_t upper, uint32_t lower)
{
    if (!GET(limb_motion, motion, on.path)) return;
    const uint32_t points = GET(limb_motion, motion, on.path) + rd32(G_ARENA_BASE), pos = GET(limb_motion, motion, on.at), size = lower ? 8 : 4;
    const int64_t reach = (int32_t)GET(limb_motion, motion, reach);
    wr32(upper, (uint32_t)((reach * (int32_t)rd32(points + pos)) >> 16));
    if (lower) wr32(lower, (uint32_t)((reach * (int32_t)rd32(points + pos + 4)) >> 16));
    SET(limb_motion, motion, on.at, rd32(points + pos + size) == 0x80000000u ? 0 : pos + size);
}

void limb_places(uint32_t e, place body, uint32_t angle, const radius r[5], int32_t near)
{
    const place shoulder = from_far(body, angle, r[0], near);
    angle = degrees(angle + GET(limb_record, e, upper_fixed) + GET(limb_record, e, upper_bend));
    SET(limb_record, e, upper_angle, angle);
    const place elbow = from_far(shoulder, angle, r[2], near);
    put(AT(limb_record, e, shoulder), shoulder);
    put(AT(limb_record, e, upper_mid), from_far(shoulder, angle, r[1], near));
    put(AT(limb_record, e, elbow), elbow);
    angle = degrees(angle + GET(limb_record, e, lower_fixed) + GET(limb_record, e, lower_bend));
    SET(limb_record, e, lower_angle, angle);
    put(AT(limb_record, e, lower_mid), from_far(elbow, angle, r[3], near));
    put(AT(limb_record, e, hand), from_far(elbow, angle, r[4], near));
}

/* ---- attacks ------------------------------------------------------------------------------------------- */

attack_step attack(uint32_t a, uint32_t left, uint32_t from_frame)
{
    if (!rd16(a)) return WAITS;
    add16_at(left, -1);
    const uint16_t n = rd16(left);
    if (!n) {
        wr16(a, 0);
        return ENDS;
    }
    return n > rd16(from_frame) ? WAITS : n == rd16(from_frame) ? STARTS : GOES_ON;
}

bool sees(uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top, uint32_t *dist)
{
    return player_distance((uint16_t)((int32_t)(rd32(at_y) - top) >> 15),
                           (uint16_t)(((int32_t)(rd32(at_x) - left) >> 15) + rd16(G_SCROLL_X)), dist);
}

bool gun_fires(const gun *g, uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top)
{
    uint32_t dist;
    if (!sees(at_x, at_y, left, top, &dist) || dist < g->near) return false;
    if (!rd32(g->range)) rt_divide_error();
    const uint32_t q = dist / rd32(g->range);
    const uint16_t least = (uint16_t)(rd16(G_SHOT_MIN) + g->faster), most = (uint16_t)(rd16(G_SHOT_MAX) + g->faster);
    uint16_t speed = (uint16_t)q, step = speed;
    if (speed < least) speed = least;
    if (speed > most) speed = most;
    wr32(G_SHOT_SPEED, (q & 0xffff0000u) | speed);
    if (g->left) {
        if (step < 1) step = 1;
        if (step > 0xc) step = 0xc;
        const int32_t was = s16(g->left);
        add16_at(g->left, -step);
        if (was > step) return false;
        wr16(g->left, rd16(g->left - 2));
    }
    wr16(G_SHOT_STEP, g->step);
    wr16(G_SHOT_PAIRS, g->pairs);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, g->type);
    return true;
}

bool flash(const gun_flash *k)
{
    const uint32_t s = free_slot100();
    if (!s) return false;
    SET(flash_record, s, frame, k->pictures);
    SET(flash_record, s, age, 0);
    SET(flash_record, s, x, 1);
    SET(flash_record, s, y, 1);
    SET(flash_record, s, at_x, k->x);
    SET(flash_record, s, at_y, k->y);
    SET(flash_record, s, dx, (uint16_t)k->left);
    SET(flash_record, s, dy, (uint16_t)k->top);
    SET(flash_record, s, w, k->w);
    SET(flash_record, s, h, k->h);
    SET(flash_record, s, every, k->every);
    SET(flash_record, s, mask, 0);
    SET(flash_record, s, layer, 0);
    SET(flash_record, s, blend, 8);
    add16_at(FLASHES_COUNT, 1);
    return true;
}

void hazard(const hazard_kind *k, uint32_t angle, uint32_t at_x, uint32_t at_y)
{
    wr16(0x46ff46u, k->v46);
    wr16(0x46ff44u, 4);
    wr16(0x46ff3cu, k->v3c);
    wr16(0x46ff42u, k->v42);
    wr16(0x46ff40u, k->v40);
    wr16(0x46ff3eu, k->v3e);
    wr16(0x46ff48u, 0x2710);
    wr32(G_SHOT_EFFECT, 0);
    hazard_spawn((uint16_t)((int32_t)(rd32(at_x) + 0x4000) >> 15), (uint16_t)((int32_t)(rd32(at_y) + 0x4000) >> 15),
                 (uint16_t)angle, k->dx);
}
