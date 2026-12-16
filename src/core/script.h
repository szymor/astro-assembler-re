/* The level script's two halves (script.c: the commands; waves.c: what its
 * stops bring in). */
#pragma once
#include <stdint.h>

/* The groups of a script stop (from 0x41f747): `at` is the word with their
 * number. Returns the address of the word after them. */
uint32_t spawn_groups(uint32_t at);
