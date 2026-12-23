/*
 * The core functions the port calls by name: with the generated reference
 * (ASTRO_REFERENCE, differential and profile builds) its declarations of every
 * function; otherwise the hand-written ones of the list (replaced.h), which are
 * all the default build has.
 */
#pragma once
#ifdef ASTRO_GENERATED
#include "gen_funcs.h"
#else
#define HAND(addr, name) void f_##addr(void);
#define HAND_UNCHECKED(addr, name) HAND(addr, name)
#define HAND_STATE(addr, name) HAND(addr, name)
#include "replaced.h"
#undef HAND
#undef HAND_UNCHECKED
#undef HAND_STATE
#endif
