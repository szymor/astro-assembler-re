/*
 * astro-bot's goals (bot_goals.c): what a playthrough is for. The search in
 * bot.c is the same for every goal; a goal adds its share to the fitness of
 * a rollout that survived, says when the "assemble" action is offered, and
 * reports its progress.
 */
#ifndef ASTRO_BOT_H
#define ASTRO_BOT_H

#include <stddef.h>

#include "../astro.h"

/* Player 1's state (see re/symbols.tsv and docs/modules.md). */
#define VA_LIVES   0x47004fu
#define VA_INGAME  0x46ffe4u
#define VA_SCORE   0x470050u
#define VA_BOSS    0x4a9774u   /* final boss health (level 6 dome; only RAIDEN's mega bomb hurts it) */
#define VA_BOSS_SHIELD 0x4b1f94u
#define VA_PARTS   0x47008cu   /* special-ship parts, 3 bits per ship (ship n: bits 3(n-1)..3(n-1)+2) */
#define VA_COMPLETE 0x470090u  /* sets completed (kept after assembling) */
#define VA_ENERGY  0x47004eu
#define VA_SHIP    0x4700f2u   /* 0 main ship, 1-9 ALPHA..RAIDEN */
#define VA_WINDOW  0x470089u   /* ship window open */
#define VA_RESPAWN 0x4700a4u   /* respawn invulnerability: fire 2 is ignored */
#define PLAYER2    0x158u      /* player 2's fields: player 1's plus this */

/* ASTRO_BOT_PLAYERS: 1, or 2 for a two-player game. ASTRO_BOT_PILOT: the
 * player whose parts and ships the goal is about (0 player 1, 1 player 2);
 * the other one only plays along. PILOT(va): that player's copy of a player
 * 1 field. */
extern int g_players, g_pilot;
#define PILOT(va) ((va) + (uint32_t)g_pilot * PLAYER2)

typedef struct {
    const char *name;
    /* The goal's share of a surviving rollout's fitness, added to the level
     * (1e12 each), the lives (1e9 each), the score and the hits. A ship is
     * worth 1e9, so a goal's terms stay below that to never trade a life. */
    double (*value)(void);
    /* Offer the "assemble" action (fire 2 twice) in this decision. */
    bool (*assemble_ready)(void);
    /* The goal's part of the progress line. */
    void (*describe)(char *buf, size_t size);
    /* Called every frame, in the main line and in rollouts (NULL: none). */
    void (*frame)(void);
    /* The goal is reached: end the run (NULL: play to the target level). */
    bool (*done)(void);
} bot_goal;

/* ASTRO_BOT_GOAL: "full" (the default), "ships", "ships:<n>[,<n>...]" or
 * "pickups:<kind>[p1|p2][,...]" (g_players must be set). NULL if unknown. */
const bot_goal *bot_goal_select(const char *spec);

#endif
