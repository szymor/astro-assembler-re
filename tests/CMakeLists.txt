# Regression tests: astro-headless runs whose final frame and audio hashes must
# not change. Recordings (replays/*.rec, see src/replay.c) hold only inputs, no
# game data; the tests need the packaged assets (tools/package_assets.py) and
# are skipped without them. The expected hashes (expected/*.txt) are the port's
# own earlier output, not the original game's: a changed hash means the output
# changed and must be explained. ASTRO_BLESS=1 ctest rewrites them.
#
#   ctest --test-dir build/cmake --output-on-failure
set(ASTRO_TEST_ASSETS "${CMAKE_SOURCE_DIR}/assets" CACHE PATH "Packaged assets for the regression tests")

set(_dir "${CMAKE_CURRENT_SOURCE_DIR}")

# The handheld options change the sound (ASTRO_NO_FLOAT) and the 320x240
# pictures (ASTRO_RGB565), so the "handheld" preset has its own results; its
# 640x480 pictures are the usual ones. "compact" must give the usual results.
set(_expected "${_dir}/expected")
if(ASTRO_RGB565 AND ASTRO_NO_FLOAT AND ASTRO_MIX_RATE EQUAL 22050)
    set(_expected "${_dir}/expected/handheld")
elseif(ASTRO_RGB565 OR ASTRO_NO_FLOAT)
    message(STATUS "No expected results for this combination of handheld options: no tests")
    return()
endif()

# astro_regression(<name> [REPLAY <file>] [ENV VAR=value...])
function(astro_regression name)
    cmake_parse_arguments(A "" "REPLAY" "ENV" ${ARGN})
    set(args -DEXE=$<TARGET_FILE:astro-headless> -DASSETS=${ASTRO_TEST_ASSETS}
             -DEXPECTED=${_expected}/${name}.txt)
    if(A_REPLAY)
        list(APPEND args -DREPLAY=${_dir}/replays/${A_REPLAY})
    endif()
    if(A_ENV)
        string(REPLACE ";" "\\;" env "${A_ENV}")
        list(APPEND args "-DENV=${env}")
    endif()
    add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} ${args} -P ${_dir}/run_headless.cmake)
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 LABELS regression)
endfunction()

# The scripted-input path (ASTRO_KEYS) and the same session as a recording.
astro_regression(keys-level1 ENV ASTRO_FRAMES=3000 "ASTRO_KEYS=800:39,1100:1c,1700:39:600,1700:19:120")
astro_regression(replay-level1 REPLAY level1-keys.rec)
astro_regression(replay-level1-320x240 REPLAY level1-keys.rec ENV ASTRO_RESOLUTION=320x240)
astro_regression(replay-level1-320x240-16x10 REPLAY level1-keys.rec ENV ASTRO_RESOLUTION=320x240 ASTRO_GAMEPLAY_ASPECT=16:10)
if(ASTRO_RGB565)      # the same through the 32-bit pictures
    astro_regression(replay-level1-320x240-32bit REPLAY level1-keys.rec ENV ASTRO_RESOLUTION=320x240 ASTRO_COLOR_DEPTH=32)
endif()

# Recorded with the SDL3 frontend and a (virtual) gamepad: joystick polls.
astro_regression(replay-level1-gamepad REPLAY level1-gamepad-sdl3.rec)

# Game over with a hall of fame entry (crafted starting table), and a
# two-player game set up through the options menu.
astro_regression(replay-hall-of-fame REPLAY hall-of-fame.rec)
astro_regression(replay-two-players REPLAY two-players.rec)

# Every options screen (both players' control schemes, a key redefinition,
# display, sound, difficulty), the title's attract cycle, then a short
# two-player game on the changed controls, abandoned, and quitting.
astro_regression(replay-menus REPLAY menus.rec)

# The display modes' list, scrolled: the original's twelve modes instead of the
# port's one (the list shows ten).
astro_regression(replay-mode-list REPLAY mode-list.rec ENV ASTRO_MODE_LIST=original)

# The joystick schemes, chosen in Options > Controls with two joysticks
# (scripted with ASTRO_JOY): a two-player game with player 1 on joystick 2 and
# player 2 on joystick 1, then one with player 1 on keyboard 1 and player 2 on
# joystick 2.
astro_regression(replay-joysticks REPLAY joysticks.rec)

# Ship 1 assembled, then given up for the main ship while it still has energy;
# the ship window opened while a part is being shown.
astro_regression(replay-ship-dismissed REPLAY ship-dismissed.rec)

# Each later level started directly (ASTRO_LEVEL in the recording), and the ending.
foreach(n 2 3 4 5 6)
    astro_regression(replay-level${n}-start REPLAY level${n}-start.rec)
endforeach()
astro_regression(replay-ending REPLAY ending.rec)

# Paths no recording reaches (empty lists, full tables, null pointers), on
# random inputs: compared with the generated versions in the differential build.
add_test(NAME fuzz-core COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:astro-headless>
         -DASSETS=${ASTRO_TEST_ASSETS} -P ${_dir}/run_fuzz.cmake)
set_tests_properties(fuzz-core PROPERTIES SKIP_RETURN_CODE 77 LABELS regression)

# Every *.rec dropped into replays/full/ (e.g. whole playthroughs recorded with
# ASTRO_RECORD, or astro-bot runs) becomes a test of its own, labelled "long"
# (minutes each; `ctest -LE long` skips them); bless it once to record its
# hashes. bot-full-game: astro-bot's playthrough of the whole game (RAIDEN's
# mega bomb for the final boss), the ending, a hall of fame entry ("BOT") and
# quitting (136 779 frames). bot-ships-13456 and bot-ships-278: astro-bot's
# special-ship goals (ASTRO_BOT_GOAL=ships, and ships:2 for level 1
# continued with ships:7,8), levels 1-5, which between them assemble and fly
# all eight ships 1-8 (114 663 and 111 419 frames). bot-two-players:
# astro-bot's two-player game (ASTRO_BOT_PLAYERS=2) through the ending, both
# players' hall of fame entries ("TWO", "BOT") and quitting (123 028 frames).
# bot-two-players-ships: the same with player 2 as the pilot of the ships
# goal (ASTRO_BOT_PILOT=2), levels 1-5, then ships:8 in level 6: player 2
# flies ships 1-8 (120 000 frames). bot-two-players-raiden: the full goal
# with player 2 as the pilot: player 2 assembles RAIDEN at the dome; the
# ending, both hall of fame entries and quitting (128 828 frames).
# bot-two-players-pickups: the pickups goal, two players: capsule items no other
# recording takes (player 1: kinds 7, 21, 27; player 2: 8, 10, 20; either: 4, 5,
# 29), levels 1-5 and half of 6, then Escape and quitting (102 528 frames).
# bot-full-game-medium, bot-full-game-difficult: as bot-full-game, with the
# difficulty set in the options first (154 146 and 156 119 frames).
file(GLOB _full RELATIVE "${_dir}/replays" CONFIGURE_DEPENDS "${_dir}/replays/full/*.rec")
foreach(r IN LISTS _full)
    get_filename_component(n "${r}" NAME_WE)
    astro_regression(replay-full-${n} REPLAY ${r})
    set_tests_properties(replay-full-${n} PROPERTIES LABELS "regression;long")
endforeach()
