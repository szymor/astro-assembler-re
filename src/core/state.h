/*
 * The game state's layouts (docs/plan.md, "Game state in C structs"): the
 * records the core keeps in its data, as C structs with the original's field
 * offsets and widths. The state stays in the emulated memory, where the
 * original keeps it, so every access still goes through MEM_RD / MEM_WR and
 * the differential build's checks see it; the structs give the fields names
 * and types:
 *
 *   GET(T, base, field)       the field of the T at `base`, read as its type
 *   SET(T, base, field, v)    written (v converted to the field's type)
 *   AT(T, base, field)        its address (for arrays, other widths, callees)
 *
 * The field may be nested (`ship.step_x`) or indexed (`readers[2]`). A read
 * or write of another width than the field's (the original does that in
 * places) stays explicit: rd32(AT(...)).
 *
 * Signedness follows the widths for now (as the code read them before);
 * comments say where a field holds a signed value.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define AT(T, base, f)      ((uint32_t)(base) + (uint32_t)offsetof(T, f))
#define FIELD_TYPE(T, f)    __typeof__(((T *)0)->f)
#define GET(T, base, f)     ((FIELD_TYPE(T, f))MEM_RD(AT(T, base, f), (int)sizeof(FIELD_TYPE(T, f))))
#define SET(T, base, f, v)  MEM_WR(AT(T, base, f), (int)sizeof(FIELD_TYPE(T, f)), (uint64_t)(FIELD_TYPE(T, f))(v))

#define LAYOUT_AT(T, f, off) _Static_assert(offsetof(T, f) == (off), #T "." #f " is not at " #off)

#pragma pack(push, 1)

/* A position on the screen (pixels, signed). */
typedef struct { uint16_t x, y; } position;

/* ---- the players (player 1 at 0x47004c, player 2 at 0x4701a4) -------------- */

/* The current ship type's record, copied from the ship table when the type
 * changes (Core_CopyRecord1). */
typedef struct {
    uint16_t step_x, step_y;    /* the speed across and up and down */
    uint8_t tilt_max;           /* the most it tilts */
    uint8_t tilt_steps;         /* tilt per frame of the sprite */
    uint16_t tilt_frame0;       /* the level sprite (0: the ship does not tilt) */
    uint32_t sprites;           /* the sprites by tilt */
    uint32_t unk_0c;
    uint16_t drain_period;      /* frames per energy point a special ship uses */
    uint16_t drain_left;        /* and frames to the next */
    uint32_t flames;            /* the exhaust flames (0: none) */
    uint16_t flame_y;           /* their offset down */
    uint16_t flame_row;    /* the distance between rows, by `vertical` */
    uint32_t draw_hook;         /* the ship type's drawing hook, or 0 */
} ship_record;

typedef struct {
    uint8_t energy_max;         /* 0x00: the energy cap, up by one a pickup to 0x20 (tentative) */
    uint8_t shown_energy;       /* the energy shown, counting towards `energy` */
    uint8_t energy;             /* 8/16/24 assemble the special ships */
    uint8_t lives;
    uint32_t score;             /* 0x04 */
    uint32_t score_before;      /* the score at the frame's start (the extra lives' thresholds) */
    uint16_t fire_cooldown;     /* 0x0c: frames until the main weapon may fire again */
    uint8_t weapon;             /* the main weapon's power (1-3), up every third pickup */
    uint8_t weapon_step;        /* pickups towards the next (0-2) */
    uint8_t weapon2;            /* 0x10: the second weapon's level (0 none, up to 4; read as a dword in places) */
    uint8_t pad_11[3];
    uint8_t weapon2_delay;      /* 0x14: frames between its shots (75 at the start, 25 at best; a hit adds 25) */
    uint8_t weapon2_cooldown;   /* frames until it fires again */
    uint8_t weapon2_hold;       /* a hold timer */
    uint8_t pad_17;
    uint32_t spread;            /* 0x18: ship 2's next gun (0, 2, 4, 6) */
    uint16_t launcher;          /* 0x1c: frames until ship 2's missiles may fire */
    uint16_t pad_1e;
    uint32_t shield_size;       /* 0x20: ship 4's shield, as the sphere */
    uint16_t shield_angles[6];  /* 0x24 */
    uint16_t charge_wait;       /* 0x30: ship 6's wait after a charge, */
    uint16_t charge;            /* and its charge */
    uint16_t sat_wait;          /* 0x34: frames until ship 6's satellites may launch */
    uint8_t sat_back;           /* one has gone back to the ship */
    uint8_t pad_37;
    uint16_t wave_wait;         /* 0x38: ship 7's */
    uint16_t bomb_wait;         /* RAIDEN's */
    uint8_t turned;             /* 0x3c: frames the ship window has turned in */
    uint8_t window;             /* the ship window: 0 closed, 1 open, 2 showing a collected part */
    uint16_t pad_3e;
    uint32_t parts;             /* 0x40: the parts collected, three bits a ship */
    uint32_t parts_done;        /* the ships completed */
    uint16_t window_sel;        /* 0x48: where the window's list stands (0x50 a ship), */
    uint16_t window_cur;        /* where it scrolls to (its cursor), */
    uint16_t window_slot;       /* and by how much a frame (the cursor's slot, x 8) */
    uint16_t lean_max;          /* 0x4e: the view's lean range, */
    uint16_t lean;              /* and position */
    uint16_t protect_speed;     /* 0x52: keep `speed` on the next hit (script command 23), */
    uint16_t protect_weapon;    /* `weapon` (24), */
    uint16_t protect_weapon2;   /* `weapon2` (25) */
    uint16_t disabled;          /* 0x58: frames it cannot act (being brought back, invulnerable after a hit) */
    uint16_t out;               /* the player is out of the game */
    uint16_t flashing;          /* 0x5c: frames the ship flashes (every 8th frame white) */
    uint16_t unk_5e;
    uint32_t readers[6];        /* 0x60: the control readers, by scheme */
    uint16_t swapped;           /* 0x78: controls swapped (left-right, up-down) while */
    uint16_t swap_left;         /* this counts down */
    uint32_t sphere;            /* 0x7c: the sphere around the ship: shown, */
    uint32_t sphere_wait;       /* its wait (the ship may not fire), */
    uint32_t sphere_size;       /* the model offset, */
    uint32_t sphere_step;       /* its step */
    uint32_t sphere_end;        /* and the last one */
    uint16_t sphere_angles[6];  /* 0x90 */
    uint16_t autopilot;         /* 0x9c: 0 off, 1 on, else until the controls change; */
    uint16_t auto_x, auto_y;    /* where it flies (signed), */
    uint16_t auto_dx, auto_dy;  /* and its speeds (signed) */
    uint8_t ship_type;          /* 0xa6: 0 the main ship, 1-9 ALPHA .. RAIDEN */
    uint8_t assembling;         /* the special ship being assembled */
    uint8_t last_ship;          /* the ship type before it came apart */
    uint8_t pad_a9;
    uint16_t assembly;          /* 0xaa: the assembly's spread (pixels x2), down by 0x12 a frame */
    uint32_t parts_flag;        /* 0xac */
    uint16_t parts_x, parts_y;  /* 0xb0: where it came apart (pixels) */
    position trail[25];         /* 0xb4: the positions of the last 25 frames, the oldest first */
    uint16_t x, y;              /* 0x118: the position (signed; moved into `trail` every frame) */
    ship_record ship;           /* 0x11c */
    uint8_t tilt_right;         /* 0x13c: its tilt each way, */
    uint8_t tilt_left;
    uint8_t moved;              /* and whether it moved across */
    uint8_t pad_13f;
    uint32_t frame;             /* 0x140: the sprite drawn (by tilt) */
    uint32_t vertical;          /* 2 moving down, 1 up, 0 neither */
    uint32_t unk_148;
    uint16_t burst;             /* 0x14c: a flame burst's countdown (a faster ship), */
    uint16_t burst_rate;        /* frames per step (its low byte used), */
    uint16_t burst_last;        /* and last step */
    uint8_t speed;              /* 0x152: half pixels per frame (2-4; the main ship's record takes it) */
    uint8_t pad_153;
    uint16_t speed_shown;       /* 0x154 */
    uint16_t pad_156;
} player_state;

#pragma pack(pop)

_Static_assert(sizeof(position) == 4, "position is 4 bytes");
_Static_assert(sizeof(ship_record) == 0x20, "ship_record is 0x20 bytes");
_Static_assert(sizeof(player_state) == 0x158, "player_state is 0x158 bytes");
LAYOUT_AT(player_state, score, 0x04);
LAYOUT_AT(player_state, weapon2_delay, 0x14);
LAYOUT_AT(player_state, shield_angles, 0x24);
LAYOUT_AT(player_state, turned, 0x3c);
LAYOUT_AT(player_state, parts, 0x40);
LAYOUT_AT(player_state, readers, 0x60);
LAYOUT_AT(player_state, swapped, 0x78);
LAYOUT_AT(player_state, sphere_angles, 0x90);
LAYOUT_AT(player_state, autopilot, 0x9c);
LAYOUT_AT(player_state, ship_type, 0xa6);
LAYOUT_AT(player_state, trail, 0xb4);
LAYOUT_AT(player_state, x, 0x118);
LAYOUT_AT(player_state, ship, 0x11c);
LAYOUT_AT(player_state, frame, 0x140);
LAYOUT_AT(player_state, burst, 0x14c);
LAYOUT_AT(player_state, speed, 0x152);

_Static_assert(sizeof(player_state) == PLAYER_STRIDE, "PLAYER_STRIDE (game.h) is the player's size");

/* @place player_state 47004c 2 (re/ghidra_scripts/ApplyLayouts.java) */
#define PLAYERS             0x47004cu   /* player 1's record; player 2's follows */
#define PLAYER(p)           (PLAYERS + (uint32_t)(p) * (uint32_t)sizeof(player_state))
#define PL_GET(p, f)        GET(player_state, PLAYER(p), f)
#define PL_SET(p, f, v)     SET(player_state, PLAYER(p), f, v)
#define PL_AT(p, f)         AT(player_state, PLAYER(p), f)

/* ---- the players' shots -------------------------------------------------------
 * One list per weapon, one after the other in memory. A record is in use while
 * its first field is not 0. The X constants: the record before the first (the
 * original starts there and steps before it looks), the word that counts the
 * records in use, and how many there can be. Positions are the ship's (half
 * pixels) unless noted; `owner` is the player, 0 or 4. */
#pragma pack(push, 1)

/* The main gun's, ship 2's and ship 3's shots. */
typedef struct {
    uint16_t y, x;              /* up to y 0 */
    uint32_t frame;             /* an offset into the pictures */
    uint32_t owner;
} shot_record;

/* The second weapon's bombs; speed .. drop_every come from the level's record. */
typedef struct {
    uint16_t live;
    uint16_t x, y;              /* y in 64ths of a pixel (signed) */
    uint16_t speed, accel;      /* up the screen, and its growth per frame */
    uint16_t w, h;              /* of the picture */
    uint16_t drop_y;            /* 0x0e: where the small shots are dropped, */
    uint32_t level;             /* 0x10: their sprite (an offset by level) */
    uint32_t frame_last;
    uint32_t pictures;          /* 0x18: the list `frame` is an offset into */
    uint16_t drop_every;        /* 0x1c: frames between the drops (its low byte used) */
    uint32_t frame;             /* 0x1e */
    uint32_t owner;             /* 0x22 */
} bomb_record;

/* Ship 1's shots. */
typedef struct {
    uint32_t y, x;              /* 16.16 */
    uint32_t dy, dx;
    uint16_t picture, frame;    /* 0x10 */
    uint32_t owner;
} ship1_record;

/* Ship 2's homing missiles. */
typedef struct {
    uint16_t age;               /* from 1 */
    uint16_t x, y;              /* in 64ths of a pixel */
    uint16_t angle;             /* 0..0x2cf */
    uint16_t turn;              /* 8.8: the most it turns a frame */
    uint16_t speed;
    uint32_t owner;
} missile_record;

/* Ship 5's beam segments. */
typedef struct {
    uint16_t y, x;
    uint16_t start;             /* 8 down to 0: the pictures as it leaves the ship */
    uint16_t flicker;           /* 0 or 2 */
    uint16_t age;
    uint32_t owner;
} beam_record;

/* Ship 6's charge shots, copied from the strength's record. */
typedef struct {
    uint16_t power;             /* what it can still wear down */
    uint16_t x, y;
    uint32_t picture;           /* 0x06 */
    uint8_t w, h;
    uint16_t core_x, core_y, core_w, core_h;    /* 0x0c: the box it hits hard with, from x, y */
    uint16_t edge_x, edge_y, edge_w, edge_h;    /* 0x14: and the one it grazes with */
    uint32_t strength;          /* 0x1c: 0..3, times 2 */
    uint32_t owner;
} charge_record;

/* Ship 6's satellites. */
typedef struct {
    uint16_t life;
    uint16_t phase;             /* 0..0xc8: picks the circle's radius */
    uint32_t angle;             /* 0..0xb3f, an offset into the sines */
    uint32_t frame;             /* 0x08 */
    uint16_t x, y;              /* 0x0c */
    uint16_t centre_x, centre_y;
    uint16_t turn;              /* 0x14: its turn to go back to the ship (compared with `life`) */
    uint32_t owner;
} satellite_record;

/* Ship 7's waves. */
typedef struct {
    uint16_t life;              /* explodes at 10 */
    uint16_t x, y;              /* x on the playfield */
    uint32_t frame;
    uint32_t owner;
} wave_record;

/* Ship 9's mega bombs. */
typedef struct {
    uint32_t frame;             /* from 1 */
    uint16_t x, y;
    uint32_t owner;
} megabomb_record;

/* ---- the enemies' shots -------------------------------------------------------
 * The same kind of lists. Each record's `kind` is an offset into its table of
 * pointers to the kinds (X_KINDS). */

typedef struct {
    uint16_t picture;           /* an offset into the kind's list, from 2 */
    uint16_t y, x;              /* times 16 */
    uint16_t dy, dx;            /* subtracted */
    uint16_t kind;
} bullet_record;

typedef struct {
    uint8_t every;              /* frames per picture */
    uint16_t loop;              /* the pictures go back to 2 here; from here on it is spent */
    uint16_t end;               /* and is over here */
    uint32_t pictures, sprites;
    uint32_t mask;              /* 0x0d: for the test against the ship's pixels */
    uint8_t damage;
    uint16_t w, h;              /* 0x12 */
    uint16_t box_x, box_y, box_w, box_h;
} bullet_spec;

/* Textures that turn along a list of steps. */
typedef struct {
    uint16_t picture;           /* as a bullet's */
    uint32_t x, y;              /* 17.15 (on the playfield) and 17.15 */
    uint16_t angle;             /* 0..0xb3f */
    uint16_t turn, turn_left;   /* per frame, and for how long */
    uint32_t turns;             /* 0x10: the next (frames, turn) pair */
    uint16_t speed;
    uint16_t kind;
} hazard_record;

typedef struct {
    uint8_t every;
    uint16_t loop, end;
    uint32_t pictures, sprites;
    uint8_t damage;             /* 0x0d */
    uint16_t centre_x, centre_y;
    uint16_t w, h;              /* 0x12 */
    uint16_t size;              /* of the texture */
    uint16_t box_x, box_y, box_w, box_h;    /* x and y subtracted */
} hazard_spec;

/* Sprites that speed up and home in for a while. */
typedef struct {
    uint16_t home;              /* frames left to home in, down to 1 */
    uint32_t x, y;              /* 17.15, on the screen */
    uint16_t angle;             /* 0..0xb3f */
    uint16_t turn_max, turn_less;   /* the most it turns a frame, and what that loses */
    uint16_t speed, accel, speed_max;
    uint16_t kind;              /* 0x16 */
    uint16_t less_every;        /* every so many frames */
    uint32_t picture;           /* 0x1a: an offset into the kind's list */
} shape_record;

typedef struct {
    uint32_t pictures, sprites;
    uint16_t angle_half;        /* half the angle a picture covers */
    uint16_t damage;
    uint16_t w, h;
    uint16_t box_x, box_y, box_w, box_h;    /* 0x10: x and y subtracted */
    uint32_t loop;              /* 0x18: the last picture (they start again); past it, it is spent */
    uint32_t loop_step;         /* from there to its end pictures */
    uint16_t every;             /* 0x20: frames per picture */
    uint32_t end;               /* 0x22 */
    uint16_t effect;            /* 0: a hit, 1: the sphere around the ship */
} shape_spec;

/* Polygons that fall over the screen. */
typedef struct {
    uint16_t live;
    uint32_t x, y;              /* the offsets of the projection */
    uint32_t cosine, sine;      /* 0x0a: its factors */
    uint16_t fall, fall_step;   /* 0x12: added to the points' y, and its step */
    uint16_t skip;              /* not drawn in frames with one of these bits */
    uint16_t kind;              /* 0x18 */
    uint8_t scrolls;            /* moves with the view */
    uint8_t blend;              /* under 8: filled, else 8 + the colour table */
} polygon_record;

typedef struct {
    uint16_t count;             /* polygons */
    uint16_t damage;
    uint32_t list;              /* each: the number of points, the points, the colour */
    uint32_t outline;           /* four points: what it hits with */
} polygon_spec;

#pragma pack(pop)

_Static_assert(sizeof(shot_record) == 0xc, "shot_record is 0xc bytes");
_Static_assert(sizeof(bomb_record) == 0x26, "bomb_record is 0x26 bytes");
_Static_assert(sizeof(ship1_record) == 0x18, "ship1_record is 0x18 bytes");
_Static_assert(sizeof(missile_record) == 0x10, "missile_record is 0x10 bytes");
_Static_assert(sizeof(beam_record) == 0xe, "beam_record is 0xe bytes");
_Static_assert(sizeof(charge_record) == 0x24, "charge_record is 0x24 bytes");
_Static_assert(sizeof(satellite_record) == 0x1a, "satellite_record is 0x1a bytes");
_Static_assert(sizeof(wave_record) == 0xe, "wave_record is 0xe bytes");
_Static_assert(sizeof(megabomb_record) == 0xc, "megabomb_record is 0xc bytes");
_Static_assert(sizeof(bullet_record) == 0xc, "bullet_record is 0xc bytes");
_Static_assert(sizeof(hazard_record) == 0x18, "hazard_record is 0x18 bytes");
_Static_assert(sizeof(shape_record) == 0x1e, "shape_record is 0x1e bytes");
_Static_assert(sizeof(polygon_record) == 0x1c, "polygon_record is 0x1c bytes");
_Static_assert(sizeof(bullet_spec) == 0x1e, "bullet_spec is 0x1e bytes");
_Static_assert(sizeof(hazard_spec) == 0x20, "hazard_spec is 0x20 bytes");
_Static_assert(sizeof(shape_spec) == 0x28, "shape_spec is 0x28 bytes");
_Static_assert(sizeof(polygon_spec) == 0xc, "polygon_spec is 0xc bytes");
LAYOUT_AT(bomb_record, level, 0x10);
LAYOUT_AT(bomb_record, pictures, 0x18);
LAYOUT_AT(bomb_record, frame, 0x1e);
LAYOUT_AT(charge_record, core_x, 0x0c);
LAYOUT_AT(charge_record, strength, 0x1c);
LAYOUT_AT(satellite_record, x, 0x0c);
LAYOUT_AT(satellite_record, turn, 0x14);
LAYOUT_AT(bullet_spec, mask, 0x0d);
LAYOUT_AT(bullet_spec, w, 0x12);
LAYOUT_AT(bullet_spec, box_x, 0x16);
LAYOUT_AT(hazard_record, turns, 0x10);
LAYOUT_AT(hazard_spec, centre_x, 0x0e);
LAYOUT_AT(hazard_spec, box_x, 0x18);
LAYOUT_AT(shape_record, speed, 0x10);
LAYOUT_AT(shape_record, kind, 0x16);
LAYOUT_AT(shape_record, picture, 0x1a);
LAYOUT_AT(shape_spec, box_x, 0x10);
LAYOUT_AT(shape_spec, loop, 0x18);
LAYOUT_AT(shape_spec, end, 0x22);
LAYOUT_AT(polygon_record, cosine, 0x0a);
LAYOUT_AT(polygon_record, fall, 0x12);
LAYOUT_AT(polygon_record, scrolls, 0x1a);

#define GUN_SHOTS           0x51db34u   /* @place shot_record 51db40 60: the main gun */
#define GUN_SHOTS_COUNT     0x4b08e4u
#define GUN_SHOTS_MAX       0x3c
#define BOMBS               0x51ddeau   /* @place bomb_record 51de10 16: the second weapon */
#define BOMBS_COUNT         0x4b093cu
#define BOMBS_MAX           0x10
#define SHIP1_SHOTS         0x51e058u   /* @place ship1_record 51e070 36 */
#define SHIP1_SHOTS_COUNT   0x4b0a10u
#define SHIP1_SHOTS_MAX     0x24
#define SHIP2_SHOTS         0x51e3c4u   /* @place shot_record 51e3d0 20 */
#define SHIP2_SHOTS_COUNT   0x4b0aa0u
#define SHIP2_SHOTS_MAX     0x14
#define MISSILES            0x51e4b0u   /* @place missile_record 51e4c0 36: ship 2 */
#define MISSILES_COUNT      0x4b0bb0u
#define MISSILES_MAX        0x24
#define SHIP3_SHOTS         0x51e6f4u   /* @place shot_record 51e700 140 */
#define SHIP3_SHOTS_COUNT   0x4b0c60u
#define SHIP3_SHOTS_MAX     0x8c
#define BEAMS               0x51ed82u   /* @place beam_record 51ed90 30: ship 5 */
#define BEAMS_COUNT         0x4b0c94u
#define BEAMS_MAX           0x1e
#define CHARGES             0x51ef10u   /* @place charge_record 51ef34 12: ship 6 */
#define CHARGES_COUNT       0x4b0ca8u
#define CHARGES_MAX         0xc
#define SATELLITES          0x51f0cau   /* @place satellite_record 51f0e4 24: ship 6 */
#define SATELLITES_COUNT    0x4b0d80u
#define SATELLITES_MAX      0x18
#define SHIP7_WAVES         0x51f346u   /* @place wave_record 51f354 6: ship 7 */
#define SHIP7_WAVES_COUNT   0x4b0dc8u
#define SHIP7_WAVES_MAX     0x6
#define MEGABOMBS           0x51f39cu   /* @place megabomb_record 51f3a8 2: ship 9 */
#define MEGABOMBS_COUNT     0x4b0e98u
#define MEGABOMBS_MAX       0x2
#define BULLETS             0x51f498u   /* @place bullet_record 51f4a4 150: the enemies' */
#define BULLETS_COUNT       0x4b1048u
#define HAZARDS             0x51fb94u   /* @place hazard_record 51fbac 20 */
#define HAZARDS_COUNT       0x4b135au
#define SHAPES              0x51fd6eu   /* @place shape_record 51fd8c 40 */
#define SHAPES_COUNT        0x4b16b6u
#define POLYGONS            0x520220u   /* @place polygon_record 52023c 80 */
#define POLYGONS_COUNT      0x4b1b28u

#define BULLET_KINDS        0x4b1050u   /* the tables of pointers to the kinds */
#define HAZARD_KINDS        0x4b1634u
#define SHAPE_KINDS         0x4b16b8u
#define POLYGON_KINDS       0x4b1b7cu

/* ---- the enemies ----------------------------------------------------------------
 * A list per class, as the shots'. The first field is the health; a record is
 * free when it is 0 (a hit that takes it there or below kills). Positions on
 * the playfield are in half pixels unless noted. What a class's records of
 * one type share is copied into each from a template (`kind`). */
#pragma pack(push, 1)

/* The template of a sprite enemy. */
typedef struct {
    uint32_t frames;            /* the table of its pictures (offsets; words in class 1, else dwords) */
    uint32_t sprites;           /* what they are offsets from, in the arena */
    uint16_t w, h;
    uint16_t box_x, box_y, box_w, box_h;    /* what can be hit, from its position */
    uint32_t points, death;     /* the score, the handler that explodes it */
    uint16_t gun_x, gun_y;      /* where its bullets start, from its position */
    uint16_t bullet;            /* their kind (an offset into BULLET_KINDS) */
} sprite_kind;

/* The template of a 3D model. */
typedef struct {
    uint32_t faces;             /* the face lists, by flash state */
    uint32_t vertices;
    uint16_t vertex_count, face_count;
    uint32_t corners[6];        /* two points (3D) around it, projected with it */
    uint16_t box_x, box_y, box_w, box_h;    /* x and y subtracted */
    uint32_t points, death;
    uint16_t gun_x, gun_y;      /* subtracted */
    uint16_t bullet;
} model_kind;

/* An angle and what is added to it every frame (Core_StepAngles: three). */
typedef struct { uint16_t angle, step; } turning;

/* A sound at a frame (0: none). */
typedef struct { uint32_t frame, sound, option; } sound_cue;

/* Class 1. */
typedef struct {
    uint16_t health;
    uint8_t state;              /* an offset into the class's handler table */
    uint8_t pad_03;
    uint16_t y, x;              /* x in 1/32 */
    uint16_t dy, dx;
    uint16_t flash;             /* the hit flash: frames left, times 2 */
    uint16_t fire_delay, fire_wait;
    uint16_t pad_12;
    uint16_t accel;
    sprite_kind kind;           /* 0x16 */
} enemy1_record;

/* Class 2: a 3D model in a formation. */
typedef struct {
    uint16_t health;
    uint16_t x, y;              /* on the screen, in pixels */
    uint16_t state;             /* 0 holds, 1 arrives, 2 leaves */
    uint16_t stay;              /* frames until it leaves */
    uint32_t pos[3];            /* 0x0a: the model's x, z, y; */
    uint32_t dest[3];           /* where it arrives; */
    uint32_t arrive[3], leave[3];   /* its steps (subtracted) */
    turning spin[3];            /* 0x3a */
    uint16_t fire_wait;         /* 0x46 */
    uint16_t fire_delay, fire_least;    /* the delay shortens to the least, */
    uint16_t fire_every;        /* a frame every so many */
    uint16_t left, top, right, bottom;  /* 0x4e: the template's corners on the screen */
    uint32_t flash;             /* 0x56 */
    model_kind kind;            /* 0x5a */
    uint16_t wait;              /* 0x94: frames before it appears */
    uint16_t shot_step, shot_pairs;     /* its fan: the angle between, pairs beyond the first */
} enemy2_record;

/* Class 3: a 3D model on a path. */
typedef struct {
    uint16_t health;
    uint16_t x, y;              /* on the playfield */
    uint16_t far;               /* 1: drawn with the far ones, cannot be hit */
    uint16_t time;              /* frames on the path (signed: not started below 0) */
    uint16_t swap1, swap2;      /* when it changes between near and far */
    uint32_t offset_x, offset_y, offset_z;  /* 0x0e: added to the path's points */
    uint32_t path;              /* 0x1a: in the arena: 0x12-byte points, 0x80000000 ends */
    uint32_t angles;            /* in the arena: three words per frame, 0x8000 ends */
    uint32_t flash;             /* 0x22 */
    uint16_t fire_wait, fire_delay;
    uint16_t left, top, right, bottom;  /* 0x2a */
    model_kind kind;            /* 0x32 */
    turning spin[3];            /* 0x6c: all 0: `angles` instead */
    uint16_t shot_step, shot_pairs;     /* 0x78 */
    uint32_t sound_time;        /* frames counted for the cues (0: none) */
    sound_cue cues[2];          /* 0x80 */
} enemy3_record;

/* Class 4: comes down, bobs along a list of steps and goes up again. */
typedef struct {
    uint16_t health;
    uint16_t x, y;              /* x in 1/32, y in pixels */
    uint16_t dx;
    uint16_t flash;
    uint16_t enter;             /* frames coming down at 2 a frame before the bob */
    uint16_t frame, frame_max;  /* 0x0c: times 2 */
    uint16_t grow_at;           /* the place in the bob where the frames start to grow, */
    uint16_t bob;               /* 0x12: and its place */
    uint16_t pad_14;
    uint16_t fire_wait, fire_delay;
    uint16_t wait;              /* 0x1a: frames before it appears */
    sprite_kind kind;           /* 0x1c */
    uint16_t pad_3e;
    uint16_t frame_every;       /* 0x40 */
} enemy4_record;

/* Class 5: files of ships in waves. */
typedef struct {
    uint16_t health;
    uint16_t x, y;
    uint16_t dy;
    uint8_t wave, wave_pos;     /* 0x08: the pattern of x steps (an offset into its table), the place in it */
    uint16_t fire_delay, fire_wait;
    uint16_t frame, frame_step; /* 0x0e: an offset into the pictures */
    uint16_t frame_every;
    uint16_t wait;              /* 0x14: frames before it appears */
    uint16_t type;              /* the script's */
    sprite_kind kind;           /* 0x18 */
    uint16_t frame_wrap;        /* 0x3a */
    uint16_t flash;
} enemy5_record;

#pragma pack(pop)

_Static_assert(sizeof(sprite_kind) == 0x22, "sprite_kind is 0x22 bytes");
_Static_assert(sizeof(model_kind) == 0x3a, "model_kind is 0x3a bytes");
_Static_assert(sizeof(enemy1_record) == 0x38, "enemy1_record is 0x38 bytes");
_Static_assert(sizeof(enemy2_record) == 0x9a, "enemy2_record is 0x9a bytes");
_Static_assert(sizeof(enemy3_record) == 0x98, "enemy3_record is 0x98 bytes");
_Static_assert(sizeof(enemy4_record) == 0x42, "enemy4_record is 0x42 bytes");
_Static_assert(sizeof(enemy5_record) == 0x3e, "enemy5_record is 0x3e bytes");
LAYOUT_AT(enemy1_record, accel, 0x14);
LAYOUT_AT(enemy1_record, kind, 0x16);
LAYOUT_AT(enemy1_record, kind.points, 0x2a);
LAYOUT_AT(enemy2_record, spin, 0x3a);
LAYOUT_AT(enemy2_record, left, 0x4e);
LAYOUT_AT(enemy2_record, flash, 0x56);
LAYOUT_AT(enemy2_record, kind, 0x5a);
LAYOUT_AT(enemy2_record, kind.points, 0x86);
LAYOUT_AT(enemy2_record, wait, 0x94);
LAYOUT_AT(enemy3_record, path, 0x1a);
LAYOUT_AT(enemy3_record, flash, 0x22);
LAYOUT_AT(enemy3_record, kind, 0x32);
LAYOUT_AT(enemy3_record, kind.points, 0x5e);
LAYOUT_AT(enemy3_record, spin, 0x6c);
LAYOUT_AT(enemy3_record, cues, 0x80);
LAYOUT_AT(enemy4_record, bob, 0x12);
LAYOUT_AT(enemy4_record, kind, 0x1c);
LAYOUT_AT(enemy4_record, frame_every, 0x40);
LAYOUT_AT(enemy5_record, frame, 0x0e);
LAYOUT_AT(enemy5_record, wait, 0x14);
LAYOUT_AT(enemy5_record, kind, 0x18);
LAYOUT_AT(enemy5_record, flash, 0x3c);

#define ENEMIES1            0x527530u   /* @place enemy1_record 527568 15 */
#define ENEMIES1_COUNT      0x4711e8u
#define ENEMIES2            0x527816u   /* @place enemy2_record 5278b0 8 */
#define ENEMIES2_COUNT      0x47125au
#define ENEMIES3            0x527d88u   /* @place enemy3_record 527e20 20 */
#define ENEMIES3_COUNT      0x479608u
#define ENEMIES4            0x5289beu   /* @place enemy4_record 528a00 20 */
#define ENEMIES4_COUNT      0x494010u
#define ENEMIES5            0x528fb2u   /* @place enemy5_record 528ff0 25 */
#define ENEMIES5_COUNT      0x494560u

/* ---- the enemy classes 6 to 10 -------------------------------------------------- */
#pragma pack(push, 1)

/* A gun of class 6's volley. */
typedef struct {
    uint16_t angle;             /* off the turret's */
    uint32_t reach_y, reach_x;  /* how far its end is from the turret's centre */
    uint32_t muzzle;            /* the effect: an offset into the list at 0x4953c8 */
    uint16_t pad_0e;
} turret_gun;

/* Class 6: a turret ship on a path. */
typedef struct {
    uint16_t health;
    uint16_t stage_health;      /* health per damage stage */
    uint32_t path;              /* the next 10-byte entry, copied to `path_wait` .. `y`; 0xffff ends */
    uint16_t path_wait;         /* 0x08: frames left on this entry */
    uint16_t hull_frame, body_frame;    /* offsets into the pictures */
    uint16_t x, y;              /* 0x0e: of the screen, half pixels */
    uint16_t flash;
    uint16_t angle;             /* 0x14: the turret's, 0..0xb3f */
    uint16_t burst;             /* shots in a burst */
    uint16_t fire_wait, fire_delay;     /* single volleys */
    uint16_t burst_wait, burst_delay;   /* 0x1c: bursts */
    uint16_t burst_left;
    uint16_t gap_wait, gap_delay;       /* 0x22: the volleys within one */
    uint16_t sweep_wait, sweep_delay;
    uint32_t sweep;             /* 0x2a: a list of angle steps, each with a volley flag, */
    uint16_t sweep_left;        /* and the place in it, counted down in bytes */
    uint16_t recoil, recoil_from;       /* 0x30: offsets into the turret's pictures */
    uint32_t turret_frames, turret_sprites;
    uint16_t turret_w, turret_h, turret_pitch;
    uint32_t hull_frames, hull_sprites; /* 0x42 */
    uint16_t hull_w, hull_h, hull_x, hull_y;
    uint32_t body_frames, body_sprites; /* 0x52: blended */
    uint16_t body_w, body_h, body_x, body_y;
    uint16_t box_x, box_y, box_w, box_h;        /* 0x62 */
    uint32_t points, death;     /* 0x6a */
    uint16_t polygons;          /* 0x72: it fires polygons, else shapes */
    uint16_t bullet;            /* their kind */
    uint16_t gun_count;
    turret_gun guns[3];         /* 0x78 */
    uint16_t shot_speed;        /* 0xa8 */
    uint16_t sweep_length;
    uint16_t recoil_time;
    uint16_t path_every;        /* 0xae: what path_wait starts from, when the entry has one */
    uint16_t shot_turn_max, shot_turn_less, shot_less_every, shot_accel, shot_speed_max;
    uint16_t path_x, path_y;    /* 0xba: added to the path's places */
} enemy6_record;

/* The state of the two guns of classes 7 and 8: one fires aimed shots, the
 * other salvos in the direction kept from the salvo's start, each shot a
 * step further round. */
typedef struct {
    uint16_t fire_wait, fire_delay;
    uint16_t shot_step, shot_pairs;
    uint16_t salvo_angle, salvo_step;   /* 0x08 */
    uint16_t salvo_shots;
    uint16_t salvo_wait, salvo_delay;   /* 0x0e */
    uint16_t left, angle;       /* 0x12: of this salvo */
    uint16_t gap_wait, gap_delay;       /* between its shots */
    uint32_t speed, dx, dy, dist;       /* 0x1a: the aim kept */
} two_guns;

/* When they fire (0 never, 1 from damage stage 2 on, 2 before it, else
 * always), what, and where from. */
typedef struct {
    uint16_t mode, bullet;
    uint16_t salvo_mode, salvo_bullet;
    uint16_t gun_x, gun_y;
} two_guns_kind;

/* Class 7: a cruiser on a path. */
typedef struct {
    uint16_t health, stage_health;
    uint32_t path;              /* the next 6-byte entry, copied to `frame` .. `y`; 0xffff ends */
    uint16_t frame;             /* 0x08 */
    uint16_t x, y;              /* half pixels */
    uint16_t flash;
    two_guns guns;              /* 0x10 */
    uint16_t offset_x;          /* 0x3a: in pixels */
    uint32_t frames, sprites;
    uint16_t w, h;              /* 0x44 */
    uint32_t exhaust_frames, exhaust_sprites;   /* (0: none) */
    uint16_t exhaust_x, exhaust_y, exhaust_w, exhaust_h;        /* 0x50 */
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, death;     /* 0x60 */
    two_guns_kind guns_kind;    /* 0x68 */
} enemy7_record;

/* Class 8: a bomber that launches craft. */
typedef struct {
    uint16_t health, stage_health;
    uint32_t steers;            /* it drifts towards the target */
    uint32_t path;              /* the next 8-byte entry, copied to `x` and `y`; 0x80000000 ends */
    uint32_t x, y;              /* 0x0c: 16.16; the drift is added to x */
    uint32_t flash;
    uint32_t drift_speed, drift;        /* 0x18 */
    uint32_t frame, frame_step; /* 0x20: an offset into the pictures */
    uint32_t wait;              /* frames before it appears */
    two_guns guns;              /* 0x2c */
    uint16_t bomb_spread;       /* 0x56 */
    uint32_t frames, sprites;
    uint16_t w, h;              /* 0x60 */
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, death;     /* 0x6c */
    two_guns_kind guns_kind;    /* 0x74 */
    uint32_t launch_from;       /* 0x80: below it the frames go round; from it on they are the launch, */
    uint32_t launch_at;         /* which starts from this one when the target is near, */
    uint32_t launch_end;        /* and ends here */
    uint32_t bomb_x, bomb_y;    /* 0x8c: 16.16, from its position */
    uint16_t bomb_kind;
    uint32_t bomb_angle;        /* 0x96 */
    uint32_t bomb_frame, craft_frame;   /* the frames that drop a polygon and launch the craft */
    uint32_t craft;             /* 0xa2: the craft's pictures, */
    uint16_t craft_x, craft_y, craft_w, craft_h;        /* place and size */
    uint32_t cue;               /* 0xae (0: none) */
    uint16_t frame_every, launch_every;
} enemy8_record;

/* Class 9: a diving fighter. */
typedef struct {
    uint16_t health;
    uint16_t state;             /* 0 waits, 1 dives along a path, 2 flies off */
    uint32_t x, y;              /* 17.15 */
    uint32_t path;              /* 0x0c: the next 10-byte entry, copied to `frame` .. `dy`; 0xffff ends */
    uint16_t frame;
    uint32_t dx, dy;            /* 0x12: per frame, times path_speed */
    uint32_t flash;
    uint16_t fire_wait, fire_delay;     /* 0x1e */
    uint16_t near_x, near_y;    /* it dives when the target is this near across, or, if near_y is set, up and down */
    uint32_t dives;             /* 0x26: its paths: an offset into the list at 0x495db8 */
    sprite_kind kind;           /* 0x2a */
    uint16_t path_speed;        /* 0x4c: entries per frame */
} enemy9_record;

/* Class 10: a ship on a fixed course. */
typedef struct {
    uint16_t health;
    uint16_t x, y;              /* where the course starts */
    uint32_t path;              /* the next 8-byte entry, copied to `no_fire` .. `frame`; 0xffff ends */
    uint16_t no_fire;           /* 0x0a */
    uint16_t course_x, course_y;        /* from the start */
    uint16_t frame;
    uint32_t flash;             /* 0x12 */
    uint32_t wait;              /* frames before it appears */
    uint16_t gun;               /* 0x1a: 0 bullets, 1 a fan of shapes */
    uint16_t fire_wait, fire_delay;
    uint16_t shot_step, fan_pairs;      /* 0x20: the angle between the shots, pairs beyond the first */
    uint16_t shot_turn_max;     /* the fan's; the bullets' pairs */
    uint16_t shot_turn_less, shot_less_every, shot_accel;
    uint16_t speed_max;         /* 0x2c */
    uint32_t frames, sprites;
    uint16_t w, h;              /* 0x36 */
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, death;     /* 0x42 */
    uint16_t bullet;
    uint16_t gun_x, gun_y;
    uint16_t speed_min;         /* 0x50 */
} enemy10_record;

#pragma pack(pop)

_Static_assert(sizeof(turret_gun) == 0x10, "turret_gun is 0x10 bytes");
_Static_assert(sizeof(two_guns) == 0x2a, "two_guns is 0x2a bytes");
_Static_assert(sizeof(two_guns_kind) == 0xc, "two_guns_kind is 0xc bytes");
_Static_assert(sizeof(enemy6_record) == 0xbe, "enemy6_record is 0xbe bytes");
_Static_assert(sizeof(enemy7_record) == 0x74, "enemy7_record is 0x74 bytes");
_Static_assert(sizeof(enemy8_record) == 0xb6, "enemy8_record is 0xb6 bytes");
_Static_assert(sizeof(enemy9_record) == 0x4e, "enemy9_record is 0x4e bytes");
_Static_assert(sizeof(enemy10_record) == 0x52, "enemy10_record is 0x52 bytes");
LAYOUT_AT(enemy6_record, path_wait, 0x08);
LAYOUT_AT(enemy6_record, x, 0x0e);
LAYOUT_AT(enemy6_record, angle, 0x14);
LAYOUT_AT(enemy6_record, burst_wait, 0x1c);
LAYOUT_AT(enemy6_record, gap_wait, 0x22);
LAYOUT_AT(enemy6_record, sweep, 0x2a);
LAYOUT_AT(enemy6_record, recoil, 0x30);
LAYOUT_AT(enemy6_record, hull_frames, 0x42);
LAYOUT_AT(enemy6_record, body_frames, 0x52);
LAYOUT_AT(enemy6_record, box_x, 0x62);
LAYOUT_AT(enemy6_record, points, 0x6a);
LAYOUT_AT(enemy6_record, polygons, 0x72);
LAYOUT_AT(enemy6_record, guns, 0x78);
LAYOUT_AT(enemy6_record, shot_speed, 0xa8);
LAYOUT_AT(enemy6_record, path_every, 0xae);
LAYOUT_AT(enemy6_record, path_x, 0xba);
LAYOUT_AT(enemy7_record, frame, 0x08);
LAYOUT_AT(enemy7_record, guns, 0x10);
LAYOUT_AT(enemy7_record, offset_x, 0x3a);
LAYOUT_AT(enemy7_record, w, 0x44);
LAYOUT_AT(enemy7_record, exhaust_x, 0x50);
LAYOUT_AT(enemy7_record, points, 0x60);
LAYOUT_AT(enemy7_record, guns_kind, 0x68);
LAYOUT_AT(enemy8_record, x, 0x0c);
LAYOUT_AT(enemy8_record, drift_speed, 0x18);
LAYOUT_AT(enemy8_record, frame, 0x20);
LAYOUT_AT(enemy8_record, guns, 0x2c);
LAYOUT_AT(enemy8_record, bomb_spread, 0x56);
LAYOUT_AT(enemy8_record, w, 0x60);
LAYOUT_AT(enemy8_record, points, 0x6c);
LAYOUT_AT(enemy8_record, guns_kind, 0x74);
LAYOUT_AT(enemy8_record, launch_from, 0x80);
LAYOUT_AT(enemy8_record, bomb_x, 0x8c);
LAYOUT_AT(enemy8_record, bomb_angle, 0x96);
LAYOUT_AT(enemy8_record, craft, 0xa2);
LAYOUT_AT(enemy8_record, cue, 0xae);
LAYOUT_AT(enemy9_record, path, 0x0c);
LAYOUT_AT(enemy9_record, dx, 0x12);
LAYOUT_AT(enemy9_record, fire_wait, 0x1e);
LAYOUT_AT(enemy9_record, dives, 0x26);
LAYOUT_AT(enemy9_record, kind, 0x2a);
LAYOUT_AT(enemy9_record, path_speed, 0x4c);
LAYOUT_AT(enemy10_record, no_fire, 0x0a);
LAYOUT_AT(enemy10_record, flash, 0x12);
LAYOUT_AT(enemy10_record, gun, 0x1a);
LAYOUT_AT(enemy10_record, shot_step, 0x20);
LAYOUT_AT(enemy10_record, speed_max, 0x2c);
LAYOUT_AT(enemy10_record, w, 0x36);
LAYOUT_AT(enemy10_record, points, 0x42);
LAYOUT_AT(enemy10_record, bullet, 0x4a);
LAYOUT_AT(enemy10_record, speed_min, 0x50);

#define ENEMIES6            0x529542u   /* @place enemy6_record 529600 4 */
#define ENEMIES6_COUNT      0x49512cu
#define ENEMIES7            0x529fa0u   /* @place enemy7_record 52a014 6 */
#define ENEMIES7_COUNT      0x495bb8u
#define ENEMIES8            0x529842u   /* @place enemy8_record 5298f8 10 */
#define ENEMIES8_COUNT      0x495588u
#define ENEMIES9            0x52a27eu   /* @place enemy9_record 52a2cc 15 */
#define ENEMIES9_COUNT      0x495db4u
#define ENEMIES10           0x52a70eu   /* @place enemy10_record 52a760 6 */
#define ENEMIES10_COUNT     0x496090u

/* ---- the big enemies and the bosses of levels 4 and 5 --------------------------- */
#pragma pack(push, 1)

/* A place on a big enemy's trail. */
typedef struct {
    uint16_t x, y;              /* half pixels of the screen */
    uint16_t angle;
} trail_point;

/* How a part of a big enemy flinches. */
typedef struct {
    uint16_t hits;              /* until they all do */
    uint16_t wait;              /* frames before it */
    uint32_t states;            /* the list of picture states, */
    uint16_t left;              /* and what is left of it, in bytes */
} part_flinch;

/* A big enemy: a snake of ten parts on the head's trail. Level 1's boss is
 * one, level 4 has two. */
typedef struct {
    uint16_t health, stage_health;
    uint16_t path_steps;        /* steps left on paths, */
    uint16_t follow_steps;      /* then after the player */
    uint32_t x, y;              /* 0x08: the head; 17.15, y in 320x240 rows */
    uint16_t angle, turn;       /* 0x10: 0..0xb3f; what it turns a step */
    uint16_t point_left;        /* steps left of the path's point, */
    uint32_t path;              /* 0x16: and the next (steps, turn) */
    uint16_t rays_left;         /* the rays' count-down */
    uint16_t faster_from;       /* the age at which its guns begin to speed up */
    uint16_t tail_frame, tail_end;      /* 0x1e: the animations: an offset and its limit */
    uint32_t tail_pictures, joint_pictures;
    uint16_t body_frame, body_end;      /* 0x2a */
    uint32_t body_pictures;
    uint16_t neck_frame, neck_end;      /* 0x32 */
    uint32_t neck_pictures;
    uint16_t head_frame, head_end;      /* 0x3a */
    uint32_t head_pictures;
    uint32_t places;            /* 0x42: ten words: the parts' offsets in the trail */
    uint16_t ray_every;
    part_flinch flinches[10];   /* 0x48: the tail, six joints, the body, the head, the neck */
    uint16_t flags;             /* 0xac: 1 faster, 2 fires rays */
    uint16_t age;
    trail_point trail[210];     /* 0xb0: the newest last */
    uint16_t neck_delay, neck_wait;     /* 0x59c: the guns: the delay, and what is left of it */
    uint16_t tail_delay, tail_wait;
} big_enemy_record;

/* The health stage and its blink: `on` frames of every `period`. */
typedef struct { uint16_t stage, period, on; } boss_stage;

/* A gun's delay: the level's, that less what the damage takes off, and what
 * is left of it. */
typedef struct { uint16_t level, delay, left; } gun_delay;

/* A segment of the boss of level 4. */
typedef struct {
    uint32_t place;             /* in the course (negative: not on it yet) */
    uint32_t x, y;              /* on the screen */
    uint32_t angle;
    uint16_t behind;            /* 0x10: behind the players: cannot be hit */
    uint16_t face_count;
    uint16_t pad_14;
    uint32_t vertex_count, vertices;    /* 0x16 */
    uint32_t half_w, half_h;    /* of what can be hit */
    uint16_t hits;              /* 0x26: until they all flash */
    uint16_t flash_wait;        /* frames before the flash, */
    uint32_t flash_states;      /* its list of states, */
    uint32_t flash;             /* and the place in it, down to 0 */
    uint32_t faces[3];          /* 0x32: the face lists by state */
    uint16_t times;             /* multiplies the damage it takes */
} boss4_segment;

/* The boss of level 4: a chain of nine segments on one course. */
typedef struct {
    uint16_t health, stage_health;      /* 0: not there */
    uint32_t age;
    uint32_t range;             /* divides the players' distance */
    uint32_t course;            /* an arena offset */
    uint32_t speed;             /* 0x10: bytes of the course per frame */
    boss_stage stage;
    uint16_t pad_1a;
    uint32_t point[3];          /* 0x1c: the segment being drawn */
    turning angles[3];
    uint32_t courses[16];       /* 0x34 */
    uint32_t gaps[9];           /* between the segments, from the head */
    uint32_t depths[9], order[9];       /* 0x98: the segments sorted for drawing */
    boss4_segment segments[9];  /* 0xe0: the tail first, the head last */
} boss4_state;

/* Its guns. */
typedef struct {
    uint16_t mode;              /* the head's place on the course says which fire */
    gun_delay head, tail, rays, star;
    uint16_t star_angle;        /* 0x1a */
    gun_delay any;
} boss4_guns;

typedef struct { turning spin[3]; } boss5_arm;

/* The boss of level 5: a body with four arms. */
typedef struct {
    uint16_t health, stage_health;      /* 0: not there */
    uint32_t age;
    uint32_t range;
    uint32_t course, place;     /* 0x0c: an arena offset, and the place in it */
    boss_stage stage;
    uint16_t behind;            /* 0x1a: behind the players */
    uint16_t mode;              /* which gun fires */
    uint16_t pad_1e;
    uint32_t x, y;              /* 0x20: on the screen */
    uint32_t flash;             /* 4 times the frames left, */
    uint32_t flash_states[4];   /* the state for each */
    uint32_t hums;              /* 0x3c: the arms' sound runs */
    uint32_t point[3];
    turning angles[3];          /* 0x4c */
    boss5_arm arms[4];
    gun_delay cross;            /* 0x88 */
    uint16_t cross_angle;
    gun_delay aimed, shapes;    /* 0x90 */
    uint32_t courses[16];       /* 0x9c */
    uint32_t faces[3];          /* the face lists by state */
} boss5_state;

#pragma pack(pop)

_Static_assert(sizeof(trail_point) == 0x6, "trail_point is 0x6 bytes");
_Static_assert(sizeof(part_flinch) == 0xa, "part_flinch is 0xa bytes");
_Static_assert(sizeof(big_enemy_record) == 0x5a4, "big_enemy_record is 0x5a4 bytes");
_Static_assert(sizeof(boss4_segment) == 0x40, "boss4_segment is 0x40 bytes");
_Static_assert(sizeof(boss4_state) == 0x320, "boss4_state is 0x320 bytes");
_Static_assert(sizeof(boss4_guns) == 0x22, "boss4_guns is 0x22 bytes");
_Static_assert(sizeof(boss5_state) == 0xe8, "boss5_state is 0xe8 bytes");
LAYOUT_AT(big_enemy_record, path, 0x16);
LAYOUT_AT(big_enemy_record, tail_frame, 0x1e);
LAYOUT_AT(big_enemy_record, head_frame, 0x3a);
LAYOUT_AT(big_enemy_record, places, 0x42);
LAYOUT_AT(big_enemy_record, flinches, 0x48);
LAYOUT_AT(big_enemy_record, flags, 0xac);
LAYOUT_AT(big_enemy_record, trail, 0xb0);
LAYOUT_AT(big_enemy_record, neck_delay, 0x59c);
LAYOUT_AT(boss4_segment, behind, 0x10);
LAYOUT_AT(boss4_segment, vertex_count, 0x16);
LAYOUT_AT(boss4_segment, hits, 0x26);
LAYOUT_AT(boss4_segment, faces, 0x32);
LAYOUT_AT(boss4_segment, times, 0x3e);
LAYOUT_AT(boss4_state, stage, 0x14);
LAYOUT_AT(boss4_state, point, 0x1c);
LAYOUT_AT(boss4_state, courses, 0x34);
LAYOUT_AT(boss4_state, gaps, 0x74);
LAYOUT_AT(boss4_state, depths, 0x98);
LAYOUT_AT(boss4_state, segments, 0xe0);
LAYOUT_AT(boss5_state, behind, 0x1a);
LAYOUT_AT(boss5_state, x, 0x20);
LAYOUT_AT(boss5_state, hums, 0x3c);
LAYOUT_AT(boss5_state, arms, 0x58);
LAYOUT_AT(boss5_state, cross, 0x88);
LAYOUT_AT(boss5_state, courses, 0x9c);
LAYOUT_AT(boss5_state, faces, 0xdc);

#define BIG_ENEMIES         0x52b2bcu   /* @place big_enemy_record 52b860 2 */
#define BIG_ENEMIES_COUNT   0x497908u
#define BIG_FLINCH(i)       offsetof(big_enemy_record, flinches[i])

#define BOSS4               0x498904u   /* @place boss4_state 498904 1 */
#define BOSS4_GUNS          0x49e1d0u   /* @place boss4_guns 49e1d0 1 */
#define BOSS5               0x49e250u   /* @place boss5_state 49e250 1 */
#define B4_TAIL 0                       /* of its segments */
#define B4_HEAD 8
#define B4_GET(f)           GET(boss4_state, BOSS4, f)
#define B4_SET(f, v)        SET(boss4_state, BOSS4, f, v)
#define B4_AT(f)            AT(boss4_state, BOSS4, f)
#define B4G_GET(f)          GET(boss4_guns, BOSS4_GUNS, f)
#define B4G_SET(f, v)       SET(boss4_guns, BOSS4_GUNS, f, v)
#define B4G_AT(f)           AT(boss4_guns, BOSS4_GUNS, f)
#define B5_GET(f)           GET(boss5_state, BOSS5, f)
#define B5_SET(f, v)        SET(boss5_state, BOSS5, f, v)
#define B5_AT(f)            AT(boss5_state, BOSS5, f)

/* ---- the bosses of levels 2 and 3 ------------------------------------------------ */
#pragma pack(push, 1)

/* Angles are in 16.16 degrees, places in 16.16 pixels of the 320x200 screen. */
typedef struct { uint32_t x, y; } spot;

/* A value that moves to its target. */
typedef struct { uint32_t value, target, step; } glide;

/* A path (an arena offset, 0: none) and the place in it, in bytes. */
typedef struct { uint32_t path, at; } path_place;

/* How a limb moves: along a path, whose angles count by its reach. To take
 * another path it draws in and reaches out again. */
typedef struct {
    path_place on;
    uint32_t reach;             /* 0x08: 16.16, up to `limit` */
    uint16_t draws_in, reaches_out;
    uint32_t next_path;         /* 0x10: the one taken at reach 0 */
    uint32_t step, limit;
} limb_motion;

/* A limb of two parts. */
typedef struct {
    uint16_t health, stage_health;      /* (boss 3's limbs have none) */
    uint32_t flash_states;      /* the hit flash: its list of states, */
    uint32_t flash;             /* and the place in it, down to 0 */
    spot shoulder, upper_mid, elbow, lower_mid, hand;   /* 0x0c: joints and the parts' middles */
    uint32_t side;              /* 0x34: 1, -1: which way a hit turns the body */
    uint16_t stagger;           /* what it takes until the body shakes */
    uint16_t blink_period, blink_on;
    uint32_t upper_fixed, upper_bend, upper_angle;      /* 0x3e: from the shoulder's, what the path adds, the sum */
    uint32_t lower_fixed, lower_bend, lower_angle;      /* 0x4a: the same from the upper part's */
    uint32_t gun_frame;         /* 0x56: 12 bytes a picture */
    limb_motion motion;
} limb_record;

/* The places of a falling limb. */
typedef struct { spot upper_mid, elbow, lower_mid; } falling_limb;

/* An arm of the boss of level 2, also when it is shot off and falls. */
typedef struct {
    limb_record limb;
    uint16_t falls;             /* 0x76 */
    uint32_t depth;             /* how far down: 0x4000 is the ground */
    uint32_t x, y;              /* the shoulder, x of the level */
    uint32_t angle, spin;       /* 0x84 */
    uint32_t lower, lower_spin, lower_angle;
    falling_limb places;        /* 0x98 */
} boss2_arm;

/* An arm that falls with the body. */
typedef struct {
    spot shoulder;
    uint32_t angle, lower, lower_angle;
    falling_limb places;
} boss2_wreck_arm;

/* A shake that pushes the boss, and one that twists it. */
typedef struct {
    uint16_t active;
    uint32_t angle, strength;
    uint32_t curve, step;       /* the place in the curve, and bytes of it a frame */
} shake_record;
typedef struct {
    uint16_t active;
    uint32_t strength;
    uint32_t curve, step;
} twist_record;

typedef struct { uint32_t level, wait, spread; } smoke_state;   /* (boss_smoke) */
typedef struct { uint32_t frames, dx, dy; } boss_drift;
typedef struct { uint32_t frames, mode; } boss_phase;
typedef struct { uint32_t angle, up, across; } outline_point;   /* from the body's middle */

/* Attacks: `left` counts the frames down; at `stop` the boss halts, at `from`
 * the shots start. */
typedef struct { uint16_t on, stop, from, left; } halt_attack;
typedef struct { uint16_t on, from, left, count; } shot_attack;
typedef struct { uint16_t delay, left; } gun_wait;
/* What an attack's shots are like (speed or size) and their delay, now and in
 * the three stages when it has taken too long. */
typedef struct {
    uint32_t value;
    uint16_t delay, pad_06;
    uint32_t later_values[3];
    uint16_t later_delays[3];
} gun_ramp;
typedef struct { uint16_t value, delay, later_values[3], later_delays[3]; } gun_ramp16;

/* The boss of level 2: a round body with four arms. */
typedef struct {
    uint16_t health, stage_health;      /* 0: not there */
    uint32_t age;
    uint32_t next_drift, drift_left;    /* 0x08: of the path's origin */
    uint32_t drift_dx, drift_dy;
    uint32_t origin_x, origin_y;        /* 0x18 */
    uint32_t x, y;
    uint32_t turned;            /* 0x28: its angle without the turn to the player, */
    uint32_t turn, turn_to, turn_step;  /* and that turn */
    uint32_t next_phase, phase_left;    /* 0x38 */
    uint16_t phase_start, pad_42;       /* frames left of the fast turn at its start */
    uint32_t mode;              /* 0x44: the phase's: 0, 4 or 8 */
    uint32_t aim_offsets[3];    /* by mode */
    uint32_t to_player;         /* 0x54: the angle to the player */
    uint16_t stagger, pad_5a;   /* what it takes until it shakes */
    uint32_t distance;          /* 0x5c: not only the boss's: what math.c measured last */
    uint32_t range;             /* divides the players' distance */
    boss_drift drifts[2];       /* 0x64 */
    boss_phase phases[15];
    outline_point outline_shape[6];     /* 0xf4 */
    position outline[6];        /* 0x13c: for the hit tests, on the screen */
    path_place on;              /* 0x154 */
    glide speed;
    uint16_t arms_level, arm3_level, arm4_level, body_level;    /* 0x168: the guns' delays without damage */
    gun_wait arms_wait, arm3_wait, arm4_wait, body_wait;
    gun_wait rings_wait;        /* 0x180 */
    uint16_t rings_on, rings_silent;    /* the rings: frames before the spin, */
    uint16_t rings_rest, rings_from, rings_spin;        /* before the arms rest, the shots' start, frames of it */
    uint16_t pad_18e;
    uint32_t spin_speed, spin_step, spin_most, spin;    /* 0x190 */
    uint16_t ring_count, ring_delay, ring_left, ring_angle;     /* 0x1a0 */
    gun_wait kick_wait;
    uint16_t kick;              /* 0x1ac: frames left of a kick */
    uint16_t shakes, twists;    /* entries in the lists */
    gun_delay volley_wait;
    halt_attack volley;         /* 0x1b8 */
    uint32_t volley_speed;      /* the boss's own, for after it */
    uint16_t volley_count, pad_1c6;
    gun_ramp volley_shots;      /* 0x1c8 */
    uint16_t volley_left;
    uint32_t volley_x, volley_y, volley_dist, volley_from;      /* 0x1e4: where the player was */
    uint16_t volley_angle;
    gun_delay waves_wait;       /* 0x1f6 */
    shot_attack waves;
    gun_ramp16 waves_shots;     /* 0x204 */
    uint16_t wave_left, wave_flash;     /* the flash comes at this frame */
    uint32_t wave_y, wave_x;    /* 0x218 */
    gun_wait mines_wait;
    shot_attack mines;          /* 0x224 */
    uint16_t mine_delay, mine_left;
    uint32_t mine1_y, mine1_x, mine2_y, mine2_x;        /* 0x230 */
    uint32_t rest_paths[4], ring_paths[4], volley_paths[4];     /* 0x240: the arms' */
    uint32_t phases_begun;      /* 0x270 */
    uint32_t hums;              /* its turning sound is on */
    boss2_arm arms[4];          /* 0x278 */
    uint16_t falls, pad_53a;    /* 0x538: the wreck */
    uint32_t depth, fall_spin;
    uint16_t arms_left[4];      /* 0x544 */
    smoke_state smoke;
    uint32_t smoke_pictures[8]; /* 0x558: boss 3 and the last boss use them too */
    boss2_wreck_arm wreck_arms[4];
    uint32_t frame;             /* 0x628: the body's picture: 12 bytes each */
    uint16_t frame_tick, pad_62e;       /* 0: it stays */
    uint32_t frames_left, frames;       /* a list from its end, and the list */
    uint32_t open_frames[4], shut_frames[4];    /* 0x638 */
    uint32_t flash_states, flash;       /* 0x658 */
    uint32_t hit_states[4];
    boss_stage stage;           /* 0x670 */
    uint16_t pad_676;
    uint32_t body_pictures[12]; /* 0x678: arena offsets, three states each */
    uint32_t upper_pictures[12];
    uint32_t stump_pictures[8]; /* 0x6d8: (two states) */
    uint32_t elbow_pictures[6];
    uint32_t lower_pictures[108];       /* 0x710: 18 frames of one kind, then of the other */
} boss2_state;

typedef struct {
    limb_record limb;
    uint16_t far_away;          /* 0x76: the last limb's only: the boss arrives, or it is a wreck */
} boss3_limb;

/* The boss of level 3: a flying robot with a head, a trunk, a tail and four
 * limbs. */
typedef struct {
    uint16_t health, stage_health;      /* 0: not there */
    uint32_t age;
    uint32_t origin_x, origin_y;        /* 0x08: of its path */
    uint32_t x, y;              /* the head */
    uint32_t turned;            /* 0x18: as boss 2's */
    uint32_t turn, turn_to, turn_step;
    uint32_t next_phase, phase_left;    /* 0x28 */
    uint16_t phase_start, pad_32;
    uint32_t mode;              /* 0x34: 0, or 4: it attacks */
    uint32_t to_player;
    uint16_t stagger, pad_3e;
    uint32_t range;             /* 0x40 */
    boss_phase phases[10];
    outline_point outline_shape[6];     /* 0x94 */
    position outline[6];        /* 0xdc */
    path_place on;              /* 0xf4 */
    glide speed, scale;         /* 0xfc: along the path, and the path's size */
    uint16_t limbs_level, head_level;   /* 0x114 */
    gun_wait limbs_wait, head_wait, kick_wait;
    uint16_t kick, shakes, twists;      /* 0x124 */
    gun_delay fans_wait;
    halt_attack fans;           /* 0x130 */
    uint32_t fans_speed;        /* the boss's own, for after it */
    uint16_t fans_count, pad_13e;
    gun_ramp fans_shots;        /* 0x140 */
    uint16_t fans_left;
    gun_delay salvos_wait;      /* 0x15c */
    halt_attack salvos;
    uint16_t pad_16a;
    uint32_t salvos_speed;      /* 0x16c */
    uint16_t salvos_count, pad_172;
    gun_ramp salvos_shots;      /* 0x174 */
    uint16_t salvos_left;
    gun_delay mines_wait;       /* 0x190 */
    halt_attack mines;
    uint16_t pad_19e;
    uint32_t mines_speed;       /* 0x1a0 */
    uint16_t mines_count, mines_delay, mines_left;
    gun_delay waves_wait;       /* 0x1aa */
    shot_attack waves;
    gun_ramp16 waves_shots;     /* 0x1b8 */
    uint16_t wave_left, wave_flash;
    uint32_t muzzle_y, muzzle_x;        /* 0x1cc: in front of the head */
    uint32_t rest_paths[5], fan_paths[5], salvo_paths[5], mine_paths[5];        /* 0x1d4: the limbs' and the trunk's */
    uint32_t far_paths[5], arrival_paths[5];    /* (the first five are unused: waves.c has them) */
    uint32_t flame_y, flame_x;  /* 0x24c */
    uint32_t trunk_bend, trunk_angle;
    limb_motion trunk;          /* 0x25c: it bends the trunk */
    uint32_t trunk_y, trunk_x;
    uint32_t tail_angle, tail_y, tail_x;        /* 0x280 */
    boss3_limb limbs[4];        /* 0x28c: two short ones at the head, two long ones at the trunk */
    uint32_t wreck_left;        /* 0x46c: the wreck's frames */
    uint32_t depth;             /* how far away */
    smoke_state smoke;          /* 0x474 */
    uint32_t unused_480[4];     /* the picture sequence that boss 2 has, */
    uint32_t unused_open_frames[4], unused_shut_frames[4];      /* 0x490 */
    uint32_t flash_states, flash;       /* 0x4b0 */
    uint32_t hit_states[4];
    boss_stage stage;           /* 0x4c8 */
    uint16_t pad_4ce;
    uint32_t head_pictures[3], trunk_pictures[3], tail_pictures[3];     /* 0x4d0: by state */
    uint32_t long_upper_pictures[3];    /* 0x4f4 */
    uint32_t lower4_pictures[3], lower3_pictures[3];    /* the limbs' parts */
    uint32_t upper1_pictures[3], lower1_pictures[3], upper2_pictures[3], lower2_pictures[3];
    uint32_t flame_frame;       /* 0x548: 0, 4 .. 0x14 */
    uint32_t flame_pictures[6];
} boss3_state;

#pragma pack(pop)

_Static_assert(sizeof(limb_motion) == 0x1c, "limb_motion is 0x1c bytes");
_Static_assert(sizeof(limb_record) == 0x76, "limb_record is 0x76 bytes");
_Static_assert(sizeof(boss2_arm) == 0xb0, "boss2_arm is 0xb0 bytes");
_Static_assert(sizeof(boss2_wreck_arm) == 0x2c, "boss2_wreck_arm is 0x2c bytes");
_Static_assert(sizeof(shake_record) == 0x12, "shake_record is 0x12 bytes");
_Static_assert(sizeof(twist_record) == 0xe, "twist_record is 0xe bytes");
_Static_assert(sizeof(gun_ramp) == 0x1a, "gun_ramp is 0x1a bytes");
_Static_assert(sizeof(gun_ramp16) == 0x10, "gun_ramp16 is 0x10 bytes");
_Static_assert(sizeof(boss2_state) == 0x8c0, "boss2_state is 0x8c0 bytes");
_Static_assert(sizeof(boss3_limb) == 0x78, "boss3_limb is 0x78 bytes");
_Static_assert(sizeof(boss3_state) == 0x564, "boss3_state is 0x564 bytes");
LAYOUT_AT(limb_motion, next_path, 0x10);
LAYOUT_AT(limb_record, shoulder, 0xc);
LAYOUT_AT(limb_record, hand, 0x2c);
LAYOUT_AT(limb_record, side, 0x34);
LAYOUT_AT(limb_record, stagger, 0x38);
LAYOUT_AT(limb_record, upper_fixed, 0x3e);
LAYOUT_AT(limb_record, lower_fixed, 0x4a);
LAYOUT_AT(limb_record, gun_frame, 0x56);
LAYOUT_AT(limb_record, motion, 0x5a);
LAYOUT_AT(boss2_arm, falls, 0x76);
LAYOUT_AT(boss2_arm, depth, 0x78);
LAYOUT_AT(boss2_arm, angle, 0x84);
LAYOUT_AT(boss2_arm, places, 0x98);
LAYOUT_AT(boss2_state, origin_x, 0x18);
LAYOUT_AT(boss2_state, turned, 0x28);
LAYOUT_AT(boss2_state, next_phase, 0x38);
LAYOUT_AT(boss2_state, mode, 0x44);
LAYOUT_AT(boss2_state, to_player, 0x54);
LAYOUT_AT(boss2_state, drifts, 0x64);
LAYOUT_AT(boss2_state, phases, 0x7c);
LAYOUT_AT(boss2_state, outline_shape, 0xf4);
LAYOUT_AT(boss2_state, outline, 0x13c);
LAYOUT_AT(boss2_state, on, 0x154);
LAYOUT_AT(boss2_state, speed, 0x15c);
LAYOUT_AT(boss2_state, arms_level, 0x168);
LAYOUT_AT(boss2_state, rings_wait, 0x180);
LAYOUT_AT(boss2_state, rings_on, 0x184);
LAYOUT_AT(boss2_state, spin_speed, 0x190);
LAYOUT_AT(boss2_state, ring_count, 0x1a0);
LAYOUT_AT(boss2_state, kick, 0x1ac);
LAYOUT_AT(boss2_state, volley, 0x1b8);
LAYOUT_AT(boss2_state, volley_shots, 0x1c8);
LAYOUT_AT(boss2_state, volley_x, 0x1e4);
LAYOUT_AT(boss2_state, waves_wait, 0x1f6);
LAYOUT_AT(boss2_state, waves_shots, 0x204);
LAYOUT_AT(boss2_state, wave_y, 0x218);
LAYOUT_AT(boss2_state, mines, 0x224);
LAYOUT_AT(boss2_state, mine1_y, 0x230);
LAYOUT_AT(boss2_state, rest_paths, 0x240);
LAYOUT_AT(boss2_state, phases_begun, 0x270);
LAYOUT_AT(boss2_state, arms, 0x278);
LAYOUT_AT(boss2_state, falls, 0x538);
LAYOUT_AT(boss2_state, arms_left, 0x544);
LAYOUT_AT(boss2_state, smoke_pictures, 0x558);
LAYOUT_AT(boss2_state, wreck_arms, 0x578);
LAYOUT_AT(boss2_state, frame, 0x628);
LAYOUT_AT(boss2_state, open_frames, 0x638);
LAYOUT_AT(boss2_state, flash_states, 0x658);
LAYOUT_AT(boss2_state, stage, 0x670);
LAYOUT_AT(boss2_state, body_pictures, 0x678);
LAYOUT_AT(boss2_state, stump_pictures, 0x6d8);
LAYOUT_AT(boss2_state, lower_pictures, 0x710);
LAYOUT_AT(boss3_state, turned, 0x18);
LAYOUT_AT(boss3_state, next_phase, 0x28);
LAYOUT_AT(boss3_state, mode, 0x34);
LAYOUT_AT(boss3_state, range, 0x40);
LAYOUT_AT(boss3_state, outline_shape, 0x94);
LAYOUT_AT(boss3_state, outline, 0xdc);
LAYOUT_AT(boss3_state, on, 0xf4);
LAYOUT_AT(boss3_state, speed, 0xfc);
LAYOUT_AT(boss3_state, limbs_level, 0x114);
LAYOUT_AT(boss3_state, kick, 0x124);
LAYOUT_AT(boss3_state, fans, 0x130);
LAYOUT_AT(boss3_state, fans_shots, 0x140);
LAYOUT_AT(boss3_state, salvos_wait, 0x15c);
LAYOUT_AT(boss3_state, salvos_speed, 0x16c);
LAYOUT_AT(boss3_state, salvos_shots, 0x174);
LAYOUT_AT(boss3_state, mines_wait, 0x190);
LAYOUT_AT(boss3_state, mines_speed, 0x1a0);
LAYOUT_AT(boss3_state, waves_wait, 0x1aa);
LAYOUT_AT(boss3_state, waves_shots, 0x1b8);
LAYOUT_AT(boss3_state, muzzle_y, 0x1cc);
LAYOUT_AT(boss3_state, rest_paths, 0x1d4);
LAYOUT_AT(boss3_state, arrival_paths, 0x238);
LAYOUT_AT(boss3_state, flame_y, 0x24c);
LAYOUT_AT(boss3_state, trunk, 0x25c);
LAYOUT_AT(boss3_state, tail_angle, 0x280);
LAYOUT_AT(boss3_state, limbs, 0x28c);
LAYOUT_AT(boss3_state, wreck_left, 0x46c);
LAYOUT_AT(boss3_state, smoke, 0x474);
LAYOUT_AT(boss3_state, flash_states, 0x4b0);
LAYOUT_AT(boss3_state, stage, 0x4c8);
LAYOUT_AT(boss3_state, head_pictures, 0x4d0);
LAYOUT_AT(boss3_state, long_upper_pictures, 0x4f4);
LAYOUT_AT(boss3_state, flame_frame, 0x548);

#define BOSS2               0x497ae0u   /* @place boss2_state 497ae0 1 */
#define BOSS2_SHAKES        0x52c396u   /* @place shake_record 52c3a8 50 */
#define BOSS2_TWISTS        0x52c71eu   /* @place twist_record 52c72c 50 */
#define BOSS3               0x4983a0u   /* @place boss3_state 4983a0 1 */
#define BOSS3_SHAKES        0x52c9d6u   /* @place shake_record 52c9e8 50 */
#define BOSS3_TWISTS        0x52cd5eu   /* @place twist_record 52cd6c 50 */
#define BOSS2_ARMS          4
#define BOSS3_LIMBS         4
#define B3_FAR_AWAY         limbs[3].far_away
#define B2_GET(f)           GET(boss2_state, BOSS2, f)
#define B2_SET(f, v)        SET(boss2_state, BOSS2, f, v)
#define B2_AT(f)            AT(boss2_state, BOSS2, f)
#define B3_GET(f)           GET(boss3_state, BOSS3, f)
#define B3_SET(f, v)        SET(boss3_state, BOSS3, f, v)
#define B3_AT(f)            AT(boss3_state, BOSS3, f)

/* ---- the last boss --------------------------------------------------------------- */
#pragma pack(push, 1)

/* What the hull and the core begin with. */
typedef struct {
    uint32_t health, stage_health;      /* health 0: destroyed */
    uint32_t age;               /* frames here (0: not there) */
    uint16_t x, y;              /* half pixels of the level, and 1/30 of them from above the screen */
} final_part;

typedef struct { uint32_t lost, wait; } final_smoke;    /* of 1000; frames x 2 to the next clouds */

/* The frames between an attack's shots, those to the next one, and how many
 * of them are left when the muzzle flash shows. */
typedef struct { uint16_t delay, left, flash; } shot_wait;

/* An attack that turns as it fires. */
typedef struct {
    shot_attack volley;
    shot_wait wait;
    uint16_t angles[2];
} turning_attack;

/* The hull: it opens and closes; open, it makes one of four attacks. */
typedef struct {
    final_part part;
    uint32_t open;              /* 0x10: 0 shut .. 0x24 open */
    uint32_t turn_left;         /* frames until it opens or shuts */
    uint32_t direction;         /* 1 opens, -1 shuts */
    uint32_t attack;            /* 0..3: rings, fans1, fans2, fans3 */
    boss_stage stage;           /* 0x20 */
    uint16_t pad_26;
    final_smoke smoke;
    uint32_t flash, flash_states;       /* 0x30 */
    uint32_t hull_pictures[3], inner_pictures[3];       /* by state */
    turning_attack rings, fans1, fans3, fans2;          /* 0x50 */
} final_outer;

/* A gun that turns to the player: a turret, or the dome's. */
typedef struct {
    uint32_t health;            /* (the dome's: its stage's worth) */
    uint32_t age;               /* frames here (0: not there) */
    uint16_t x, y;
    uint16_t direction, to, way;        /* 0x0c: 1/72 or 1/120 turns; way: 1, -1 */
    boss_stage stage;
    uint32_t flash, flash_states;       /* 0x18 */
    gun_wait volley_wait;
    shot_attack volley;         /* 0x24 */
    uint16_t speed;
    shot_wait wait;             /* 0x2e */
} final_gun;

/* The dome. */
typedef struct {
    uint32_t health;
    final_gun gun;
    uint32_t pictures[121];     /* 0x38: by direction, then the wreck */
} final_dome;

/* The core: its attacks take turns. */
typedef struct {
    final_part part;
    boss_stage stage;           /* 0x10 */
    uint16_t pad_16;
    final_smoke smoke;
    uint32_t flash, flash_states;       /* 0x20 */
    uint32_t hit_states[11];    /* every part's hit flash */
    uint32_t pictures[3];       /* 0x54: by state */
    gun_wait ring_wait;         /* 0x60: before each attack, the frames to it */
    turning_attack ring;
    gun_wait spiral_wait;       /* 0x76 */
    turning_attack spiral;
    gun_wait star_wait;         /* 0x8c */
    shot_attack star;
    shot_wait star_shots;
    uint16_t star_angle;
    gun_wait burst_wait;        /* 0xa0 */
    shot_attack burst;
    uint16_t burst_speed, burst_most;   /* now, and at most */
    shot_wait burst_shots;
    uint16_t burst_angle;
    gun_wait spray_wait;        /* 0xb8 */
    shot_attack spray;
    shot_wait spray_shots;
    uint16_t pad_ca;
    gun_wait cross_wait;        /* 0xcc */
    shot_attack cross;
    shot_wait cross_shots;
    uint16_t pad_de;
    uint16_t cross_angles[8];   /* 0xe0: in pairs */
} final_core;

/* The boss of the last level: the parts come one after the other. */
typedef struct {
    final_outer outer;
    uint16_t turrets, pad_9a;   /* 0x98: how many there are */
    uint32_t turret_pictures[73];       /* by direction, then the wreck */
    final_dome dome;            /* 0x1c0 */
    final_core core;            /* 0x3dc */
} final_state;

#pragma pack(pop)

_Static_assert(sizeof(final_part) == 0x10, "final_part is 0x10 bytes");
_Static_assert(sizeof(turning_attack) == 0x12, "turning_attack is 0x12 bytes");
_Static_assert(sizeof(final_outer) == 0x98, "final_outer is 0x98 bytes");
_Static_assert(sizeof(final_gun) == 0x34, "final_gun is 0x34 bytes");
_Static_assert(sizeof(final_dome) == 0x21c, "final_dome is 0x21c bytes");
_Static_assert(sizeof(final_core) == 0xf0, "final_core is 0xf0 bytes");
_Static_assert(sizeof(final_state) == 0x4cc, "final_state is 0x4cc bytes");
LAYOUT_AT(final_outer, stage, 0x20);
LAYOUT_AT(final_outer, flash, 0x30);
LAYOUT_AT(final_outer, rings, 0x50);
LAYOUT_AT(final_gun, direction, 0x0c);
LAYOUT_AT(final_gun, flash, 0x18);
LAYOUT_AT(final_gun, volley, 0x24);
LAYOUT_AT(final_gun, wait, 0x2e);
LAYOUT_AT(final_core, flash, 0x20);
LAYOUT_AT(final_core, pictures, 0x54);
LAYOUT_AT(final_core, spiral_wait, 0x76);
LAYOUT_AT(final_core, star_wait, 0x8c);
LAYOUT_AT(final_core, burst_wait, 0xa0);
LAYOUT_AT(final_core, spray_wait, 0xb8);
LAYOUT_AT(final_core, cross_wait, 0xcc);
LAYOUT_AT(final_core, cross_angles, 0xe0);
LAYOUT_AT(final_state, dome, 0x1c0);
LAYOUT_AT(final_state, core, 0x3dc);

#define FINAL               0x4a95b4u   /* @place final_state 4a95b4 1 */
#define FINAL_TURRETS       0x52d114u   /* @place final_gun 52d148 2 */
#define FB_GET(f)           GET(final_state, FINAL, f)
#define FB_SET(f, v)        SET(final_state, FINAL, f, v)
#define FB_AT(f)            AT(final_state, FINAL, f)

/* ---- the capsules and the ship part ---------------------------------------------- */
#pragma pack(push, 1)

/* A capsule, then the pickup it lets out. */
typedef struct {
    uint16_t state;             /* 0 free, 1 closed, 2.. opening, 0x10 open */
    uint16_t x, y;              /* half pixels of the level, 1/30 of them */
    uint16_t contents;          /* a ship part (high byte) or a pickup (low); 0x8000: nothing */
} capsule_record;

/* The ship part that floats on the screen, and what the ship window shows of
 * the one collected last. */
typedef struct {
    uint8_t which, pad_01[3];   /* 1 to 27; 0: none */
    uint32_t collected;         /* the last one, from 0 */
    uint16_t x, y;
    uint16_t spark_y, spark_x;  /* 0x0c */
    uint16_t h;
    uint32_t picture;           /* its data */
    uint16_t hold;              /* 0x16: frames it sparkles and follows the fast landscape */
    uint32_t place;             /* in the ship window */
    uint16_t time[2];           /* 0x1c: by player, it blinks in the window */
    uint16_t list_places[27];   /* by part */
    uint16_t pad_56;
} ship_part_state;

typedef struct {
    uint16_t up, h;             /* from the capsule's y */
    uint16_t spark_y, spark_x;
    uint32_t picture, place;    /* offsets */
} ship_part_kind;

/* ---- the level script's objects -------------------------------------------------- */

/* A carrier: it follows a list of steps, or falls, shot down. */
typedef struct {
    uint16_t state;             /* 0 free, 1 whole, 2 falling */
    uint16_t x, y;              /* y in 1/30 half pixels */
    uint16_t dx, dy;            /* falling: the frames (from below 0), the body's picture */
    uint16_t frames;            /* of the step; 0: for good */
    uint32_t steps;             /* x and y step and their frames, 6 bytes each */
    uint16_t light;             /* 0x10: its picture */
    uint16_t fire_left;
} carrier_record;

/* The part of objects 1 their templates hold. */
typedef struct {
    uint32_t pictures, sprites;
    uint16_t w, h;
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, handler;   /* 0x14 */
    uint16_t gun_x, gun_y, shot_type;
    uint16_t fires, last, first;        /* 0x22: pictures: the one that fires, the last, the first */
    uint16_t every;             /* frames per picture */
} object1_kind;

typedef struct {
    uint16_t state;             /* 0 free */
    uint32_t moves;             /* the list: 10 bytes each, copied to no_fire .. dy; -1 ends it */
    uint16_t no_fire, picture, frames;
    uint16_t dx, dy;            /* 0x0c */
    uint16_t x, y;              /* 1/30 half pixels */
    uint16_t fire_left, fire_delay;
    object1_kind kind;          /* 0x18 */
    uint16_t clock;             /* frames of the picture */
} object1_record;

/* What objects 2 and 3 begin with. */
typedef struct {
    uint16_t state;             /* 0 free, 1 whole, 2 shot down */
    uint32_t pairs;             /* the list of (no_fire, frames) */
    uint16_t no_fire, frames;
    uint16_t x, y;              /* 0x0a: y in 1/30 half pixels */
    uint16_t picture;
    uint16_t clock;             /* frames of the picture (shot down: from below 0) */
    uint16_t fire_left, fire_delay;
    uint16_t angle, step, shots;        /* 0x16: the fan's or ring's */
    uint16_t mode;              /* low byte: 0 bullets, 1 a fan, 2 a hazard, 3 a ring of them;
                                 * bit 15: fire_left goes down one a frame */
    uint32_t pictures, end_pictures, sprites;   /* 0x1e: from here on by template */
    uint16_t w, h;              /* 0x2a */
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, handler;   /* 0x36 */
    uint16_t gun_x, gun_y, shot_type;
} gun_object;

typedef struct {
    gun_object o;
    uint16_t rest, fires, starts;       /* 0x44: pictures: at rest, the one that fires, the first */
    uint16_t end_picture;
    uint16_t every, end_every;  /* frames per picture */
    uint16_t shot_max;          /* the shots' fastest speed */
} object2_record;

typedef struct {
    gun_object o;
    uint16_t end_picture, end_every;    /* 0x44 */
    uint16_t radius;            /* of the gun from the centre */
    uint16_t centre_y;          /* 1/30 half pixels below y */
    uint16_t shot_max;
    uint16_t to, way, direction;        /* 0x4e: 1/72 turns */
} object3_record;

/* Animated sprites that scroll with the level (the last one's). */
typedef struct {
    uint16_t used, x, y;
    uint32_t wait;              /* frames before it appears */
    uint32_t at, start;         /* in its list of sprites (-1 starts again) */
    uint32_t list, sprites;     /* 0x12 */
    uint16_t w, h;
    uint16_t blend;             /* 8 + the colour table's offset; less: solid */
} object4_record;

/* The armoured objects. */
typedef struct {
    uint16_t flags;             /* 0 free; bits: 1 can be hit, 2 follows its steps, 3 has a plate */
    uint16_t x, y;              /* 1/32 and 1/30 half pixels */
    uint16_t flash, flash_from; /* counts down by 2, choosing the picture */
    uint32_t flash_pictures, pictures, sprites;         /* 0x0a */
    uint16_t w, h;
    uint16_t health;            /* 0x1a */
    uint16_t box_x, box_y, box_w, box_h;
    uint32_t points, handlers[2];       /* 0x24 */
    uint16_t plate_least, per_plate;    /* 0x30: a new plate: this and health / per_plate */
    uint16_t per_puff;          /* health lost for each smoke particle */
    uint16_t smoke_x, smoke_y, smoke_flags;
    uint16_t plate, full_health;        /* 0x3c */
    uint16_t dx, dy, frames;    /* 0x40 */
    uint32_t steps;             /* x and y step and their frames, 6 bytes each */
    uint16_t blend;             /* as object4_record's */
} armoured_record;

/* The moving objects of movers.c. */
typedef struct {
    uint32_t age;               /* frames lived; 0 free */
    uint32_t x, y;              /* 1/0x8000 and 1/0x10000 pixels */
    uint32_t dx, dy;
    uint32_t frame, last;       /* 0x14: byte offsets */
    uint32_t sprites, frames;   /* 0x1c: their data, and its offsets by frame */
    uint16_t box_x, box_y, box_w, box_h;        /* boxed; else two dwords: the outlines' offsets by frame, their data */
    uint32_t every;             /* 0x2c: frames per picture */
    uint32_t frame_step;
    uint32_t w, h;
    uint32_t target_x, target_y;        /* 0x3c */
    uint16_t boxed;
} mover_record;

#pragma pack(pop)

_Static_assert(sizeof(capsule_record) == 8, "capsule_record is 8 bytes");
_Static_assert(sizeof(ship_part_state) == 0x58, "ship_part_state is 0x58 bytes");
_Static_assert(sizeof(ship_part_kind) == 0x10, "ship_part_kind is 0x10 bytes");
_Static_assert(sizeof(carrier_record) == 0x14, "carrier_record is 0x14 bytes");
_Static_assert(sizeof(object1_kind) == 0x2a, "object1_kind is 0x2a bytes");
_Static_assert(sizeof(object1_record) == 0x44, "object1_record is 0x44 bytes");
_Static_assert(sizeof(gun_object) == 0x44, "gun_object is 0x44 bytes");
_Static_assert(sizeof(object2_record) == 0x52, "object2_record is 0x52 bytes");
_Static_assert(sizeof(object3_record) == 0x54, "object3_record is 0x54 bytes");
_Static_assert(sizeof(object4_record) == 0x20, "object4_record is 0x20 bytes");
_Static_assert(sizeof(armoured_record) == 0x4c, "armoured_record is 0x4c bytes");
_Static_assert(sizeof(mover_record) == 0x46, "mover_record is 0x46 bytes");
LAYOUT_AT(ship_part_state, hold, 0x16);
LAYOUT_AT(ship_part_state, time, 0x1c);
LAYOUT_AT(ship_part_state, list_places, 0x20);
LAYOUT_AT(object1_record, dx, 0x0c);
LAYOUT_AT(object1_record, kind, 0x18);
LAYOUT_AT(object1_record, kind.points, 0x2c);
LAYOUT_AT(object1_record, kind.fires, 0x3a);
LAYOUT_AT(gun_object, x, 0x0a);
LAYOUT_AT(gun_object, angle, 0x16);
LAYOUT_AT(gun_object, pictures, 0x1e);
LAYOUT_AT(gun_object, w, 0x2a);
LAYOUT_AT(gun_object, points, 0x36);
LAYOUT_AT(object3_record, to, 0x4e);
LAYOUT_AT(object4_record, list, 0x12);
LAYOUT_AT(armoured_record, flash_pictures, 0x0a);
LAYOUT_AT(armoured_record, health, 0x1a);
LAYOUT_AT(armoured_record, points, 0x24);
LAYOUT_AT(armoured_record, plate, 0x3c);
LAYOUT_AT(mover_record, frame, 0x14);
LAYOUT_AT(mover_record, box_x, 0x24);
LAYOUT_AT(mover_record, every, 0x2c);
LAYOUT_AT(mover_record, target_x, 0x3c);

#define CAPSULES            0x51f3b8u   /* @place capsule_record 51f3c0 16 */
#define CAPSULES_CLOSED     0x471006u   /* words: how many are closed, */
#define CAPSULES_OPENED     0x471008u   /* how many are not, */
#define PICKUPS_COUNT       0x47100au   /* and the pickups not taken yet */
#define SHIP_PART           0x4b0620u   /* @place ship_part_state 4b0620 1 */
#define SHIP_PART_KINDS     0x4b0678u   /* @place ship_part_kind 4b0678 27: (the first, by part) */
#define SP_GET(f)           GET(ship_part_state, SHIP_PART, f)
#define SP_SET(f, v)        SET(ship_part_state, SHIP_PART, f, v)
#define SP_AT(f)            AT(ship_part_state, SHIP_PART, f)

#define CARRIERS            0x528f14u   /* @place carrier_record 528f28 10 */
#define CARRIERS_COUNT      0x4711b6u   /* the whole ones */
#define CARRIERS_FALLING    0x4711b8u
#define OBJECTS1            0x52a908u   /* @place object1_record 52a94c 10 */
#define OBJECTS1_COUNT      0x496334u
#define OBJECTS2            0x52aba2u   /* @place object2_record 52abf4 10 */
#define OBJECTS2_COUNT      0x496650u
#define OBJECTS3            0x52aed4u   /* @place object3_record 52af28 10 */
#define OBJECTS3_COUNT      0x4967fcu
#define OBJECTS4            0x52d0a8u   /* @place object4_record 52d0c8 4 */
#define OBJECTS4_COUNT      0x4a9528u
#define ARMOURED            0x52b224u   /* @place armoured_record 52b270 20 */
#define ARMOURED_COUNT      0x496eb8u
#define MOVERS              0x51bfa2u   /* @place mover_record 51bfe8 100 */
#define MOVERS_COUNT        0x4aa27cu

/* ---- the effects (effects.c makes them, effectsdraw.c draws them) ---------------- */
#pragma pack(push, 1)

/* Common to them: x in half pixels of the level, y in 1/30 of them; layers 0
 * (its x halved, not scrolled), 1 and 2. `blend`: 8 + the colour table to
 * draw through, or less: solid. A `mask`: shown when the frame & this is 0. */

/* An animated piece. */
typedef struct {
    uint32_t frame;             /* in its frame list; 0 free */
    uint16_t wait;              /* frames before it starts */
    uint16_t x, y, w;
    uint8_t shown;              /* 0x0c: frames so far */
    uint8_t every;              /* frames per picture */
    uint8_t blink_every, blink_on;      /* it shows in the first blink_on of every blink_every frames */
    uint8_t layer, blend;
    uint16_t h;
} piece_record;

/* A flash: placed alone, or following an object. */
typedef struct {
    uint32_t frame;             /* 0 free */
    uint16_t age;               /* from below 0: it waits */
    uint16_t x, y;              /* following: what the object's words are divided by */
    uint32_t at_x, at_y;        /* 0x0a: the addresses of those; 0: alone */
    uint16_t dx, dy;            /* added then (on the screen) */
    uint16_t w, h;
    uint16_t every, mask;       /* 0x1a */
    uint8_t layer, blend;
} flash_record;

/* A 3D model with its trail, placed as a flash is. */
typedef struct {
    uint32_t life;              /* 0 free */
    uint16_t age, x, y;
    uint32_t at_x, at_y;
    uint16_t dx, dy;
    uint16_t layer;             /* 0x16 */
    uint16_t vertices, faces, last;     /* how many; the last model's offset */
    uint32_t points, models;    /* 0x1e: the vertices; the face lists, by offset */
    uint32_t pos[3], speed[3];  /* 0x26: its place in 3D: x, z, y */
    turning spin[3];            /* 0x3e */
    uint16_t copies;            /* 0x4a: drawn each frame, the trail */
    uint16_t trail_steps[3];    /* what the angles turn by from copy to copy */
    uint32_t model, model_step; /* 0x52: the offset */
    uint32_t distance;
} flying_model;

/* A growing disc. */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint16_t x, y;
    uint16_t size, growth;      /* x 256 */
    uint16_t radius;            /* per size */
    uint16_t mask;
    uint8_t grow_every, colour_every;   /* frames */
    uint32_t colours;           /* 0x10 */
    uint8_t layer, blend;
} disc_record;

/* A disc following an object. */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint32_t at_x, at_y;        /* the addresses of the object's words, */
    uint16_t div_x, div_y;      /* what they are divided by, */
    uint16_t dx, dy;            /* and what is added (on the screen) */
    uint16_t size, growth, radius, mask;        /* 0x12: as the discs' */
    uint8_t grow_every, colour_every;
    uint32_t colours;           /* 0x1c */
    uint8_t layer, blend;
} glow_record;

/* Debris: rings of circles, each between two sizes. */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint16_t x, y;
    uint32_t outer, growth, factor;     /* 0x06: the outer size (22.10); each frame (it + growth) x factor */
    uint32_t spread, closing;   /* 0x12: from the first circle to the last, and how fast it closes */
    uint32_t radius;            /* per size */
    uint16_t mask, colour_every, circles;       /* 0x1e */
    uint32_t colours;
    uint16_t layer, wait;       /* 0x28 */
} debris_record;

/* A puff of smoke: particles, each a picture (low 6 bits; 0x2c: gone) and a
 * shade (bits 6, 7). */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint16_t x, y;
    uint32_t places;            /* the particles' (word pairs) this frame */
    uint16_t n;                 /* 0x0a: of them */
    uint8_t layer, wait;
    uint8_t speed;              /* frames the places move on */
    uint8_t age_mask;           /* they age when left & this is 0 */
    uint8_t particles[200];     /* 0x10 */
} puff_record;

typedef struct { uint8_t frame, set; } ring_particle;   /* frame 0x58: gone */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint16_t x, y;
    uint32_t places;
    uint16_t n;                 /* 0x0a */
    uint16_t layer, wait;
    ring_particle particles[200];       /* 0x10 */
} ring_record;

/* A turning textured quad. */
typedef struct {
    uint16_t used;
    uint32_t x, y, dx, dy;      /* 17.15 and 16.16 */
    uint16_t half_w, half_h, size;      /* 0x12 */
    uint16_t angle, turn;
    uint16_t wait, scrolls;     /* 0x1c */
    uint32_t texture;
    uint32_t factor;            /* the speeds' (16.16) */
} texture_record;

/* The bonus shown where a pickup was taken. */
typedef struct {
    uint16_t left;              /* frames; 0 free */
    uint16_t picture, half;     /* byte offsets; half: 0 or 4 */
    uint16_t x, y;              /* on the screen */
} bonus_record;

#pragma pack(pop)

_Static_assert(sizeof(piece_record) == 0x14, "piece_record is 0x14 bytes");
_Static_assert(sizeof(flash_record) == 0x20, "flash_record is 0x20 bytes");
_Static_assert(sizeof(flying_model) == 0x5e, "flying_model is 0x5e bytes");
_Static_assert(sizeof(disc_record) == 0x16, "disc_record is 0x16 bytes");
_Static_assert(sizeof(glow_record) == 0x22, "glow_record is 0x22 bytes");
_Static_assert(sizeof(debris_record) == 0x2c, "debris_record is 0x2c bytes");
_Static_assert(sizeof(puff_record) == 0xd8, "puff_record is 0xd8 bytes");
_Static_assert(sizeof(ring_record) == 0x1a0, "ring_record is 0x1a0 bytes");
_Static_assert(sizeof(texture_record) == 0x28, "texture_record is 0x28 bytes");
_Static_assert(sizeof(bonus_record) == 0x0a, "bonus_record is 0x0a bytes");
LAYOUT_AT(piece_record, shown, 0x0c);
LAYOUT_AT(piece_record, layer, 0x10);
LAYOUT_AT(flash_record, at_x, 0x0a);
LAYOUT_AT(flash_record, every, 0x1a);
LAYOUT_AT(flying_model, layer, 0x16);
LAYOUT_AT(flying_model, points, 0x1e);
LAYOUT_AT(flying_model, pos, 0x26);
LAYOUT_AT(flying_model, spin, 0x3e);
LAYOUT_AT(flying_model, copies, 0x4a);
LAYOUT_AT(flying_model, model, 0x52);
LAYOUT_AT(disc_record, colours, 0x10);
LAYOUT_AT(glow_record, size, 0x12);
LAYOUT_AT(glow_record, colours, 0x1c);
LAYOUT_AT(debris_record, spread, 0x12);
LAYOUT_AT(debris_record, mask, 0x1e);
LAYOUT_AT(debris_record, layer, 0x28);
LAYOUT_AT(puff_record, n, 0x0a);
LAYOUT_AT(puff_record, particles, 0x10);
LAYOUT_AT(ring_record, particles, 0x10);
LAYOUT_AT(texture_record, half_w, 0x12);
LAYOUT_AT(texture_record, wait, 0x1c);

/* The counts: _COUNT, or by layer, _COUNT1 (0 and 1) and _COUNT2. */
#define PIECES              0x520ae8u   /* @place piece_record 520afc 200 */
#define PIECES_COUNT1       0x4accceu
#define PIECES_COUNT2       0x4accd0u
#define FLASHES             0x521a7cu   /* @place flash_record 521a9c 100 */
#define FLASHES_COUNT       0x4b04c8u
#define MODELS              0x5226beu   /* @place flying_model 52271c 50 */
#define MODELS_COUNT        0x4abba8u
#define DISCS               0x523962u   /* @place disc_record 523978 25 */
#define DISCS_COUNT1        0x4ab674u
#define DISCS_COUNT2        0x4ab676u
#define GLOWS               0x523b7eu   /* @place glow_record 523ba0 25 */
#define GLOWS_COUNT         0x4ab450u
#define DEBRIS              0x523ec8u   /* @place debris_record 523ef4 25 */
#define DEBRIS_COUNT1       0x4ab678u
#define DEBRIS_COUNT2       0x4ab67au
#define PUFFS               0x524268u   /* @place puff_record 524340 30 */
#define PUFFS_COUNT1        0x4acab0u
#define PUFFS_COUNT2        0x4acab2u
#define RINGS               0x525af0u   /* @place ring_record 525c90 10 */
#define RINGS_COUNT1        0x4acb64u
#define RINGS_COUNT2        0x4acb66u
#define TEXTURES            0x526ca8u   /* @place texture_record 526cd0 50 */
#define TEXTURES_COUNT      0x4accccu
#define BONUSES             0x51f436u   /* @place bonus_record 51f440 10 */
#define BONUSES_COUNT       0x4b203cu
