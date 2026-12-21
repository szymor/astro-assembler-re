/*
 * What a hit does to the enemies, the bosses and the script's objects, and
 * how they die (deaths.c, bosses.c). Shared by the shots (collide.c), the
 * players' contacts (contacts.c), the moving objects (movers.c), the blast's
 * burst and "destroy everything" (sweep.c). The points go to the score
 * that the dword at 0x46ffe8 points to.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* A hit: the damage and, for those it matters to, what else it carries. */
typedef struct {
    uint32_t damage;            /* (32 bits for the last boss's parts, 16 for the rest) */
    uint16_t armour;            /* what it takes off an armoured object's plate */
    uint32_t angle;             /* bosses 2 and 3: the shake, for when this hit */
    uint32_t strength, frames;  /* runs their stagger counter out */
} blow;

/* The record at e takes a blow; dead ones are left alone. Bosses with one
 * body ignore e. */
typedef void (*hit_func)(uint32_t e, const blow *b);
void enemy1_hit(uint32_t e, const blow *b);          /* 0x438c23 */
void enemy2_hit(uint32_t e, const blow *b);          /* 0x439024 */
void enemy3_hit(uint32_t e, const blow *b);          /* 0x439421 */
void enemy4_hit(uint32_t e, const blow *b);          /* 0x439bb9 */
void enemy5_hit(uint32_t e, const blow *b);          /* 0x439ffe */
void enemy6_hit(uint32_t e, const blow *b);          /* 0x43ba76 */
void enemy7_hit(uint32_t e, const blow *b);          /* 0x43c0b3 */
void enemy8_hit(uint32_t e, const blow *b);          /* 0x43c54c */
void enemy9_hit(uint32_t e, const blow *b);          /* 0x43fa51 */
void class10_hit(uint32_t e, const blow *b);         /* 0x43fdf2 */
void armoured_hit(uint32_t e, const blow *b);        /* 0x43a6b9 */
void big_enemy_hit(uint32_t e, const blow *b);       /* 0x43aa70 */
void boss2_hit(uint32_t e, const blow *b);           /* 0x43ca17 */
void boss2_arm_hit(uint32_t e, const blow *b);       /* 0x43d0dd */
void boss3_hit(uint32_t e, const blow *b);           /* 0x43d536 */
void boss4_hit(uint32_t e, const blow *b);           /* 0x43da54: e is the segment hit */
void boss5_hit(uint32_t e, const blow *b);           /* 0x43e0fd */
void final_outer_hit(uint32_t e, const blow *b);     /* 0x43e6ba */
void final_dome_hit(uint32_t e, const blow *b);      /* 0x43ef55 */
void final_turret_hit(uint32_t e, const blow *b);    /* 0x43f263 */
void final_core_hit(uint32_t e, const blow *b);      /* 0x43f66e */
/* These go at the first hit, whatever its damage (b may be NULL). */
void pickup_hit(uint32_t e, const blow *b);          /* 0x437774 */
void object1_hit(uint32_t e, const blow *b);         /* 0x4379a8 */
void object2_hit(uint32_t e, const blow *b);         /* 0x437c3a */
void object3_hit(uint32_t e, const blow *b);         /* 0x437ea0 */
void object4_hit(uint32_t e, const blow *b);         /* 0x4384b7 */

/* The record at e, an enemy of class 1..10, dies at once: its points (or the
 * bonus they are worth), its death handler, and the record is free. */
void enemy_die(unsigned enemy_class, uint32_t e);
/* The middle of an enemy of class 2..10, in pixels of the level (class 2: of
 * the screen). */
typedef struct { uint16_t x, y; } point;
point enemy_centre(unsigned enemy_class, uint32_t e);
void final_turret_die(uint32_t e);                   /* 0x43f288 */

/* A hit on a big enemy needs the part it lands on. */
#define G_BIG_PART  0x46ff74u   /* dword: its record's offset in the enemy's */
#define G_BIG_X     0x46ff42u   /* words: where it is (half pixels) */
#define G_BIG_Y     0x46ff44u
#define G_BIG_LEVEL 0x46ff4au   /* word: the damage is multiplied by this */
/* 0x4343b1: the centre of its part at byte offset `at` in the part list, to
 * G_BIG_X and G_BIG_Y. */
void big_enemy_part(uint32_t e, uint32_t at);

/* Smoke from a damaged boss: n puffs' worth, one only every other frame. */
typedef struct { uint8_t from, n; } smoke_step;
void damage_smoke(uint32_t health, const smoke_step *steps, uint16_t x, uint16_t y, uint8_t layer, uint8_t speed);

/* Bosses 2 and 3 shake: an entry in their shake lists. */
void boss3_arm_shake(uint32_t strength, uint32_t frames);   /* 0x42d529 */

/* They throw themselves at the player: a shake along a longer curve. */
void boss2_kick(uint32_t angle, uint32_t strength);
void boss3_kick(uint32_t angle, uint32_t strength);

/* The level's next script will be this section's (the difficulty's variant). */
void next_script(uint32_t section);

/* Adds points to the current score. */
void add_score(uint32_t points);
/* The same, shown at (x, y) for 120 frames; a negative score becomes 0. */
void show_bonus(uint16_t picture, uint32_t points, uint16_t x, uint16_t y);

/* The frame's blasts that burst (0x436399) and "destroy everything"
 * (KillAll, 0x4241f2) are entries in sweep.c. */
/* KillObjects (0x424252, sweep.c): the pickups and the objects on the screen
 * killed (the mega bomb's). */
void kill_objects(void);
