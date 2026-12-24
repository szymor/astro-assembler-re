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
    uint16_t flame_row;         /* the distance between rows, by `vertical` */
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
