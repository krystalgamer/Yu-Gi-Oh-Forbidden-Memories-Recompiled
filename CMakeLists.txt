cmake_minimum_required(VERSION 3.21)
project(memories_pc LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(WIN32)
    add_library(memories_pc_fs STATIC src/pc/compat/fs.c)
    target_include_directories(memories_pc_fs PUBLIC src)
    target_link_libraries(memories_pc_fs PUBLIC shell32)
endif()
include(CTest)
option(MEMORIES_SANITIZERS "Enable host address/undefined behavior checks" OFF)
if(APPLE)
    include(tools/pc/cmake/macos.cmake)
    return()
endif()

set(MEMORIES_PSYZ_ROOT "" CACHE PATH "Optional pinned PSY-Z checkout (repository root)")
# The Psy-Q headers declare their C under LANGUAGE_C, which the game build
# defines for every unit, the port's included (build_game32.py's CFLAGS and
# NATIVE_CFLAGS): the port's headers reach them through the game's.
add_compile_definitions(_LANGUAGE_C LANGUAGE_C)
# A strict test of port code that includes the game's headers (its K&R Psy-Q
# prototypes, csin and ccos by their SDK types) keeps the rest of -Werror.
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    set(MEMORIES_GAME_HEADER_WARNINGS -Wno-strict-prototypes -Wno-incompatible-library-redeclaration
        -Wno-gnu-folding-constant -Wno-dollar-in-identifier-extension)
else()
    set(MEMORIES_GAME_HEADER_WARNINGS -Wno-strict-prototypes -Wno-builtin-declaration-mismatch)
endif()

# Game functions cut out of the grouped unit that holds them (upstream folds
# small units into large ones, which a 64-bit host cannot compile whole), into
# <build>/game_functions/<name>.c after the given prologue: the unit's own text
# from `first` (a literal line start; with IFDEF, from the `#ifdef MEMORIES_PC`
# that opens it) through the body of the function whose definition starts with
# the literal `last`, and the `#endif` right after it when there is one. Read
# again whenever the unit changes.
function(memories_game_text source name first last prologue out)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    file(READ "${path}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    string(FIND "${text}" "${first}" start)
    if(start LESS 0)
        message(FATAL_ERROR "${source} has no `${first}`")
    endif()
    if(ARGV6 STREQUAL "IFDEF")
        string(SUBSTRING "${text}" 0 ${start} before)
        string(FIND "${before}" "#ifdef MEMORIES_PC" start REVERSE)
    endif()
    string(SUBSTRING "${text}" ${start} -1 text)
    string(FIND "${text}" "${last}" at)
    if(at LESS 0)
        message(FATAL_ERROR "${source} has no `${last}` after `${first}`")
    endif()
    string(SUBSTRING "${text}" ${at} -1 rest)
    string(FIND "${rest}" "{" open)
    string(LENGTH "${rest}" size)
    set(depth 0)
    set(i ${open})
    while(i LESS size)
        string(SUBSTRING "${rest}" ${i} 1 c)
        if(c STREQUAL "{")
            math(EXPR depth "${depth} + 1")
        elseif(c STREQUAL "}")
            math(EXPR depth "${depth} - 1")
            if(depth EQUAL 0)
                break()
            endif()
        endif()
        math(EXPR i "${i} + 1")
    endwhile()
    math(EXPR stop "${at} + ${i} + 1")
    string(SUBSTRING "${text}" 0 ${stop} body)
    string(SUBSTRING "${text}" ${stop} -1 after)
    if(after MATCHES "^[ \t\n]*#endif")
        string(APPEND body "\n#endif")
    endif()
    set(file "${CMAKE_CURRENT_BINARY_DIR}/game_functions/${name}.c")
    file(CONFIGURE OUTPUT "${file}" CONTENT "/* From ${source} (CMakeLists.txt, memories_game_text). */\n${prologue}${body}\n" @ONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    set(${out} "${file}" PARENT_SCOPE)
endfunction()
# A 32-bit test of game functions in a grouped unit links the unit as it is,
# with the game build's flags, one section per function: the linker keeps
# only what the test reaches, a name only dropped code wanted stays
# unresolved, and a test's own stand-in for a function of the unit is the
# one kept (its objects come first). -O0: a call inside the unit is not
# inlined, so it reaches the stand-in too.
set(MEMORIES_GAME_UNIT_OPTIONS -std=gnu11 -O0 -w -fno-strict-aliasing -fwrapv -fcommon -Wno-incompatible-pointer-types
    -D_LANGUAGE_C -DLANGUAGE_C -ffunction-sections -fdata-sections
    -include ${CMAKE_CURRENT_SOURCE_DIR}/src/pc/compat/pgxp_game.h)
if(WIN32)
    set(MEMORIES_GAME_UNIT_LINK -Wl,--gc-sections -Wl,-Xlink=-force:unresolved -Wl,--allow-multiple-definition)
else()
    set(MEMORIES_GAME_UNIT_LINK -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all -Wl,--allow-multiple-definition)
endif()
# A test's stand-in and the unit's own variable of the same name are two on purpose: AddressSanitizer does not look at
# the unit's globals (it stops at the pair).
if(MEMORIES_SANITIZERS AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    list(APPEND MEMORIES_GAME_UNIT_OPTIONS "--param=asan-globals=0")
elseif(MEMORIES_SANITIZERS)
    list(APPEND MEMORIES_GAME_UNIT_OPTIONS "SHELL:-mllvm -asan-globals=0")
endif()
function(memories_link_game_units target)
    target_sources(${target} PRIVATE ${ARGN})
    set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "${MEMORIES_GAME_UNIT_OPTIONS}")
    target_link_options(${target} PRIVATE ${MEMORIES_GAME_UNIT_LINK})
endfunction()
memories_game_text(src/game/util.c rand_get_interval "s32 Rand_GetInterval(" "s32 Rand_GetInterval("
    "#include \"types.h\"\n#include \"psyq/rand.h\"\n" MEMORIES_RAND_GET_INTERVAL)
memories_game_text(src/game/duel_scene.c util_compare_s16 "int Util_CompareS16(" "int Util_CompareS16("
    "#include \"types.h\"\n" MEMORIES_UTIL_COMPARE_S16)
# The equip and fusion checks with the port's rules around them (duel_scene.c),
# over the two tables' declarations as duel_scene.h gives them.
memories_game_text(src/game/duel_scene.c duel_card_checks "/* The equip and fusion tables are the disc's"
    "s32 Duel_CheckFusion(s32 a, s32 b)"
    "#include \"types.h\"\n#include \"game/card_constants.h\"\n#include \"pc/mods/mods.h\"\n#include \"pc/cards/cards.h\"\n#include \"pc/cards/tables.h\"\n#include \"pc/cards/rules.h\"\n#include \"pc/tower/tower.h\"\nextern u16 gDuel_awEquipTable[];\ntypedef union {\n    u16 offsets[CARD_ID_END];\n    u8 bytes[32 * 0x800];\n} DuelFusionTable;\nextern DuelFusionTable gDuel_aFusionTable;\ns32 Duel_CheckEquip(s32 equipment, s32 monster);\ns32 Duel_CheckFusion(s32 card_a, s32 card_b);\n"
    MEMORIES_DUEL_CARD_CHECKS IFDEF)
memories_game_text(src/game/duel_card_stat_rules.c duel_calc_guardian_star_matchup
    "#define DUEL_GUARDIAN_STAR_BONUS 500" "s32 Duel_CalcGuardianStarMatchup("
    "#include \"types.h\"\n#include \"pc/cards/stars.h\"\n" MEMORIES_GUARDIAN_STAR_MATCHUP)

add_library(memories_pc_core STATIC
    src/pc/compat/gte.c
    src/pc/compat/pgxp.c
    src/pc/compat/pgxp_edges.c
    src/pc/compat/libgs_ot.c
    src/pc/memory.c
    src/pc/mod_packets.c
    src/pc/render/packets.c
    src/pc/render/whole_quad.c
    src/pc/render/soft_gpu.c
    src/pc/render/gpu_model.c
    src/pc/render/texture_dump.c
    src/pc/rng.c
    ${MEMORIES_RAND_GET_INTERVAL}
    ${MEMORIES_UTIL_COMPARE_S16})
target_include_directories(memories_pc_core PUBLIC src)
# Only the game unit sees these aliases; host libc and the SDK keep their names.
set_source_files_properties(${MEMORIES_RAND_GET_INTERVAL} PROPERTIES
    COMPILE_DEFINITIONS "rand=Memories_Rand;srand=Memories_Srand")
if(MSVC)
    target_compile_options(memories_pc_core PRIVATE /W4 /WX)
else()
    target_compile_options(memories_pc_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
if(MEMORIES_SANITIZERS)
    if(MSVC)
        message(FATAL_ERROR "Use GCC or Clang for MEMORIES_SANITIZERS")
    endif()
    target_compile_options(memories_pc_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(memories_pc_core PUBLIC -fsanitize=address,undefined)
endif()

if(BUILD_TESTING)
    # A test over a mod's script as it ships (tests/pc/shipped_script.h): Lua and the port's own script runtime. Its test
    # runs in the source tree, where mods/ is.
    function(memories_link_shipped_script target)
        file(GLOB lua src/pc/third_party/lua/*.c)
        set_source_files_properties(${lua} PROPERTIES COMPILE_OPTIONS "-w")
        target_sources(${target} PRIVATE ${lua} src/pc/mods/lua_runtime.c src/pc/mods/lua_sandbox.c src/pc/mods/lua_library.c
            src/pc/mods/lua_yfm.c src/pc/mods/lua_game.c src/pc/mods/lua_model.c src/pc/mods/json.c src/pc/platform/paths.c)
        target_include_directories(${target} PRIVATE src)
        if(WIN32)
            target_link_libraries(${target} PRIVATE memories_pc_fs)
        else()
            target_link_libraries(${target} PRIVATE m)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endfunction()
    add_executable(memories_game_files_test tests/pc/game_files_test.c src/pc/platform/game_files.c)
    target_include_directories(memories_game_files_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_game_files_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_game_files_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_game_files_test PRIVATE -fsanitize=address,undefined)
    endif()
    foreach(case select cancel retry remembered moved headless override picker-failure malformed write-failure)
        add_test(NAME pc_game_files_${case} COMMAND memories_game_files_test ${case})
    endforeach()
    add_executable(memories_disc_region_test tests/pc/disc_region_test.c src/pc/platform/game_files.c)
    target_include_directories(memories_disc_region_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_disc_region_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_disc_region_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_disc_region_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_disc_region COMMAND memories_disc_region_test)
    if(NOT MSVC)
        add_executable(memories_yamyi_mods_test tests/pc/yamyi_mods_test.c)
        memories_link_shipped_script(memories_yamyi_mods_test)
        target_compile_definitions(memories_yamyi_mods_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_yamyi_mods_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_yamyi_mods_test PRIVATE -m32 -g)
        target_link_options(memories_yamyi_mods_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_yamyi_mods_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_yamyi_mods COMMAND memories_yamyi_mods_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        add_executable(memories_trap_effects_test tests/pc/trap_effects_test.c)
        memories_link_game_units(memories_trap_effects_test src/game/duel_scene.c)
        target_include_directories(memories_trap_effects_test PRIVATE src)
        target_compile_definitions(memories_trap_effects_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_trap_effects_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_trap_effects_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_trap_effects_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_trap_effects COMMAND memories_trap_effects_test)
        # The duel's seams with no mod: each gives the answer that leaves the game as it was.
        add_executable(memories_duel_seams_test tests/pc/duel_seams_test.c src/pc/duel_view/duel_seams.c)
        target_include_directories(memories_duel_seams_test PRIVATE src)
        target_compile_definitions(memories_duel_seams_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        target_compile_options(memories_duel_seams_test PRIVATE -m32 -UNDEBUG)
        target_link_options(memories_duel_seams_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_duel_seams_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_duel_seams COMMAND memories_duel_seams_test)
        # API 19 monster effect conditions, battle immunity and piercing on a
        # stand-in duel (monster_effects_duel.c against mocked game globals).
        add_executable(memories_monster_attacked_conditions_test tests/pc/monster_attacked_conditions_test.c
                       src/pc/cards/monster_effects_duel.c)
        target_include_directories(memories_monster_attacked_conditions_test PRIVATE src)
        target_compile_definitions(memories_monster_attacked_conditions_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_monster_attacked_conditions_test PRIVATE -m32)
        target_link_options(memories_monster_attacked_conditions_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_monster_attacked_conditions_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_monster_attacked_conditions COMMAND memories_monster_attacked_conditions_test)
        add_executable(memories_monster_effects_ai_test tests/pc/monster_effects_ai_test.c)
        memories_link_game_units(memories_monster_effects_ai_test src/game/duel_scene.c src/game/ai_script.c)
        target_include_directories(memories_monster_effects_ai_test PRIVATE src)
        target_compile_definitions(memories_monster_effects_ai_test PRIVATE MEMORIES_PC)
        # func_80027DF8.c's deck view is an asm label, which -std=c11 has no word for.
        set_target_properties(memories_monster_effects_ai_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_monster_effects_ai_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_monster_effects_ai_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_monster_effects_ai_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_monster_effects_ai COMMAND memories_monster_effects_ai_test)
        # Not "dispatch": Windows takes an unmanifested exe whose name has
        # "patch" in it for an installer and asks to elevate it.
        add_executable(memories_card_effects_start_test tests/pc/card_effects_start_test.c)
        memories_link_game_units(memories_card_effects_start_test src/game/duel_scene.c)
        target_include_directories(memories_card_effects_start_test PRIVATE src)
        target_compile_definitions(memories_card_effects_start_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_card_effects_start_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_card_effects_start_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_card_effects_start_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_card_effects_start COMMAND memories_card_effects_start_test)
        # The unlock cheat's flags: cheats.c as it is, only what the test reaches.
        add_executable(memories_cheats_unlock_test tests/pc/cheats_unlock_test.c)
        memories_link_game_units(memories_cheats_unlock_test src/pc/debug/cheats.c)
        target_include_directories(memories_cheats_unlock_test PRIVATE src)
        target_compile_definitions(memories_cheats_unlock_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        target_compile_options(memories_cheats_unlock_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_cheats_unlock_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_cheats_unlock_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_cheats_unlock_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_cheats_unlock_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_cheats_unlock COMMAND memories_cheats_unlock_test)
        # A card of one side's deck on the other side: every function of
        # duel_scene.c that sets a card up again.
        add_executable(memories_rivals_side_card_test tests/pc/rivals_side_card_test.c)
        memories_link_game_units(memories_rivals_side_card_test src/game/duel_scene.c src/game/duel_field_layout.c)
        target_include_directories(memories_rivals_side_card_test PRIVATE src)
        target_compile_definitions(memories_rivals_side_card_test PRIVATE MEMORIES_PC)
        set_target_properties(memories_rivals_side_card_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_rivals_side_card_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_rivals_side_card_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_rivals_side_card_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_rivals_side_card_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_rivals_side_card_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_rivals_side_card COMMAND memories_rivals_side_card_test)
        # A turn that starts with a full hand draws nothing: the real
        # DuelScene_UpdateDrawResolution, its externals stubbed.
        add_executable(memories_draw_full_hand_test tests/pc/draw_full_hand_test.c)
        memories_link_game_units(memories_draw_full_hand_test src/game/duel_scene.c)
        target_include_directories(memories_draw_full_hand_test PRIVATE src)
        target_compile_definitions(memories_draw_full_hand_test PRIVATE MEMORIES_PC)
        # The unit defines DUEL_CARD_STAGING_DECK_VIEW, and duel_card_staging.h
        # then labels the deck view with `asm`, a GNU keyword.
        set_target_properties(memories_draw_full_hand_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_draw_full_hand_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_draw_full_hand_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_draw_full_hand_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_draw_full_hand_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_draw_full_hand_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_draw_full_hand COMMAND memories_draw_full_hand_test)
        # The card views run the port's part from the game's own functions.
        add_executable(memories_card_view_hooks_test tests/pc/card_view_hooks_test.c)
        memories_link_game_units(memories_card_view_hooks_test src/game/duel_effect_states.c src/game/main_mode_runners.c)
        target_include_directories(memories_card_view_hooks_test PRIVATE src)
        target_compile_definitions(memories_card_view_hooks_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        target_compile_options(memories_card_view_hooks_test PRIVATE -m32 -ffunction-sections -fdata-sections)
        target_link_options(memories_card_view_hooks_test PRIVATE -m32 -Wl,--gc-sections)
        if(WIN32)
            target_compile_options(memories_card_view_hooks_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_card_view_hooks_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_card_view_hooks_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_card_view_hooks COMMAND memories_card_view_hooks_test)
        # A card's text longer than its view (card_text.c).
        add_executable(memories_card_text_test tests/pc/card_text_test.c src/pc/cards/card_text.c)
        target_include_directories(memories_card_text_test PRIVATE src)
        target_compile_definitions(memories_card_text_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_card_text_test PRIVATE -m32 -Wall -Wextra ${MEMORIES_GAME_HEADER_WARNINGS})
        target_link_options(memories_card_text_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_card_text_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_card_text_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_card_text_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_card_text COMMAND memories_card_text_test)
        # A text box that is typing, in a save state (text_state.c).
        add_executable(memories_text_state_test tests/pc/text_state_test.c src/pc/text/text_state.c)
        target_include_directories(memories_text_state_test PRIVATE src)
        target_compile_definitions(memories_text_state_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_text_state_test PRIVATE -m32 -Wall -Wextra ${MEMORIES_GAME_HEADER_WARNINGS})
        target_link_options(memories_text_state_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_text_state_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_text_state_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_text_state_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_text_state COMMAND memories_text_state_test)
    endif()
    add_executable(memories_deck_draft_test tests/pc/deck_draft_test.c)
    target_include_directories(memories_deck_draft_test PRIVATE src)
    target_compile_definitions(memories_deck_draft_test PRIVATE MEMORIES_PC)
    if(NOT WIN32)
        target_compile_options(memories_deck_draft_test PRIVATE -m32)
        target_link_options(memories_deck_draft_test PRIVATE -m32)
    else()
        target_compile_options(memories_deck_draft_test PRIVATE -mno-ms-bitfields)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_deck_draft_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_deck_draft_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_deck_draft COMMAND memories_deck_draft_test)
    if(NOT MSVC)
        # View > Duel rank's sum against the game's own Duel_CalcRankScore:
        # the game unit is linked as it is, with the game build's flags.
        add_executable(memories_rank_test tests/pc/rank_test.c tests/pc/rank_test_stubs.c
            src/pc/cards/rank.c)
        memories_link_game_units(memories_rank_test src/game/duel_scene.c)
        target_include_directories(memories_rank_test PRIVATE src)
        target_compile_definitions(memories_rank_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        if(NOT WIN32)
            target_compile_options(memories_rank_test PRIVATE -m32)
            target_link_options(memories_rank_test PRIVATE -m32)
        else()
            target_compile_options(memories_rank_test PRIVATE -mno-ms-bitfields)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_rank_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_rank_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_rank COMMAND memories_rank_test)
    endif()
    # View > Duel rank's pictures off the real WA_MRG.MRG (skipped without it).
    add_executable(memories_rank_art_test tests/pc/rank_art_test.c src/pc/cards/rank_art.c src/pc/cards/disc_art.c)
    target_include_directories(memories_rank_art_test PRIVATE src)
    target_compile_definitions(memories_rank_art_test PRIVATE MEMORIES_PC
        MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_rank_art_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_rank_art_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_rank_art_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_rank_art COMMAND memories_rank_art_test)
    set_tests_properties(pc_rank_art PROPERTIES SKIP_RETURN_CODE 77)
    # Which MODEL.MRG control modules are a mod's MIPS, against the disc
    # (MEMORIES_DISC; skipped without one).
    add_executable(memories_model_module_class_test tests/pc/model_module_class_test.c
        src/pc/overlays/model_module_class.c src/pc/guest/sha256.c)
    target_include_directories(memories_model_module_class_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_module_class_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_model_module_class COMMAND memories_model_module_class_test)
    set_tests_properties(pc_model_module_class PROPERTIES SKIP_RETURN_CODE 77)
    # The control-module rows code mods register (mod API 29, src/pc/mods/model_rows.c).
    add_executable(memories_model_rows_test tests/pc/model_rows_test.c src/pc/mods/model_rows.c src/pc/guest/sha256.c)
    target_include_directories(memories_model_rows_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_rows_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_model_rows COMMAND memories_model_rows_test)
    # Who runs an update of a control module (src/pc/overlays/model_claim.h).
    add_executable(memories_model_claim_test tests/pc/model_claim_test.c)
    target_include_directories(memories_model_claim_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_claim_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_model_claim COMMAND memories_model_claim_test)
    # What a bigger mod model's banked polygons carry (src/pc/cards/battle_models.c,
    # stamp). It takes the game's headers, whose layout checks and the packets'
    # 32-bit guest addresses are 32-bit ones, so it is a 32-bit target only.
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        add_executable(memories_battle_models_stamp_test tests/pc/battle_models_stamp_test.c src/pc/render/packets.c)
        target_include_directories(memories_battle_models_stamp_test PRIVATE src)
        target_compile_definitions(memories_battle_models_stamp_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        if(NOT MSVC)
            # The game headers it takes in (psyq, game/model.h) are not warning-clean.
            target_compile_options(memories_battle_models_stamp_test PRIVATE -Wall -Wextra -Werror
                -Wno-incompatible-library-redeclaration -Wno-gnu-folding-constant -Wno-strict-prototypes)
        endif()
        if(WIN32)
            # The game's layouts are GCC's (build_game32.py): ModelTintRequest's bitfields among them.
            target_compile_options(memories_battle_models_stamp_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_battle_models_stamp COMMAND memories_battle_models_stamp_test)
    endif()
    add_executable(memories_deck_shop_test tests/pc/deck_shop_test.c src/pc/saves/deck_shop.c)
    add_executable(memories_entry_layout_test tests/pc/entry_layout_test.c src/pc/text/entry_layout.c)
    add_executable(memories_state_remap_test tests/pc/state_remap_test.c src/pc/guest/state_remap.c)
    add_executable(memories_state_io_test tests/pc/state_io_test.c src/pc/guest/state_io.c)
    add_executable(memories_state_pages_test tests/pc/state_pages_test.c src/pc/guest/state_pages.c)
    # A replay's checkpoints in play: the budget, the thinning and the way out of a store that runs out of memory.
    # (clock_gettime is in winpthreads under MinGW.)
    find_package(Threads REQUIRED)
    add_executable(memories_replay_seek_test tests/pc/replay_seek_test.c src/pc/debug/replay_seek.c src/pc/debug/replay_folders.c
        src/pc/guest/state_pages.c)
    target_link_libraries(memories_replay_seek_test PRIVATE Threads::Threads)
    if(WIN32)
        target_link_libraries(memories_replay_seek_test PRIVATE memories_pc_fs)   # the start state's path is UTF-8
    endif()
    # The replay remote's pure parts (replay_remote.h): its presses, MEMORIES_REPLAY_REMOTE_AT, the play's clock, the
    # strip's layout.
    add_executable(memories_replay_remote_test tests/pc/replay_remote_test.c src/pc/debug/replay_remote.c
        src/pc/debug/replay_strip.c)
    target_compile_definitions(memories_replay_remote_test PRIVATE MEMORIES_REPLAY_REMOTE_PURE)
    add_executable(memories_translated_state_symbols_test tests/pc/translated_state_symbols_test.c
                   src/pc/guest/translated_state_symbols.c)
    add_executable(memories_control_protocol_test tests/pc/control_protocol_test.c src/pc/debug/control_protocol.c)
    add_executable(memories_control_net_test tests/pc/control_net_test.c src/pc/debug/control_net.c)
    add_executable(memories_link_test tests/pc/link_test.c src/pc/mods/link.c)
    target_include_directories(memories_link_test PRIVATE src)
    add_executable(memories_symbols_test tests/pc/symbols_test.c src/pc/debug/symbols.c src/pc/compat/fs.c)
    add_executable(memories_dead_stack_test tests/pc/dead_stack_test.c)
    if(WIN32)
        target_link_libraries(memories_control_net_test PRIVATE ws2_32)
        target_link_libraries(memories_link_test PRIVATE ws2_32)
    else()
        # Symbols_Module's dladdr: in libc since glibc 2.34, in libdl before.
        target_link_libraries(memories_symbols_test PRIVATE ${CMAKE_DL_LIBS})
    endif()
    foreach(target memories_deck_shop_test memories_entry_layout_test memories_state_remap_test
            memories_state_io_test memories_state_pages_test memories_replay_seek_test memories_replay_remote_test memories_control_protocol_test memories_control_net_test memories_symbols_test
            memories_translated_state_symbols_test memories_dead_stack_test)
        target_include_directories(${target} PRIVATE src)
        if(NOT MSVC)
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endforeach()
    add_test(NAME pc_deck_shop COMMAND memories_deck_shop_test)
    add_test(NAME pc_entry_layout COMMAND memories_entry_layout_test)
    add_test(NAME pc_state_remap COMMAND memories_state_remap_test)
    add_test(NAME pc_state_io COMMAND memories_state_io_test)
    add_test(NAME pc_state_pages COMMAND memories_state_pages_test)
    add_test(NAME pc_replay_seek_unit COMMAND memories_replay_seek_test)
    add_test(NAME pc_replay_remote_unit COMMAND memories_replay_remote_test)
    # Save states across translated builds: carried right or refused.
    add_test(NAME pc_translated_state_symbols COMMAND memories_translated_state_symbols_test)
    add_test(NAME pc_control_protocol COMMAND memories_control_protocol_test)
    add_test(NAME pc_control_net COMMAND memories_control_net_test)
    # The mods' link between two copies of the game (src/pc/mods/link.c), over loopback.
    add_test(NAME pc_mod_link COMMAND memories_link_test)
    set_tests_properties(pc_mod_link PROPERTIES TIMEOUT 15)
    add_test(NAME pc_symbols COMMAND memories_symbols_test)
    # What a host call leaves below a game call's frame is cleared (platform.h).
    add_test(NAME pc_dead_stack COMMAND memories_dead_stack_test)
    set_tests_properties(pc_control_net PROPERTIES TIMEOUT 15)
    add_executable(memories_fusion_test tests/pc/fusion_test.c src/pc/cards/fusion.c)
    target_include_directories(memories_fusion_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_fusion_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_fusion_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_fusion_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_fusion COMMAND memories_fusion_test)
    add_executable(memories_fusion_rules_test tests/pc/fusion_rules_test.c ${MEMORIES_DUEL_CARD_CHECKS})
    target_include_directories(memories_fusion_rules_test PRIVATE src)
    target_compile_definitions(memories_fusion_rules_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_fusion_rules_test PRIVATE -Wall -Wextra -Wpedantic -Werror ${MEMORIES_GAME_HEADER_WARNINGS})
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_fusion_rules_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_fusion_rules_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_fusion_rules COMMAND memories_fusion_rules_test)
    add_executable(memories_duelists_test tests/pc/duelists_test.c src/pc/platform/loading.c src/pc/free_duel/duelists.c src/pc/mods/json.c)
    target_include_directories(memories_duelists_test PRIVATE src)
    target_compile_definitions(memories_duelists_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_duelists_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_duelists_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_duelists_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_duelists COMMAND memories_duelists_test)
    # The campaign's duel song by opponent (src/pc/free_duel/campaign_music.c).
    add_executable(memories_campaign_music_test tests/pc/campaign_music_test.c
        src/pc/free_duel/campaign_music.c)
    target_include_directories(memories_campaign_music_test PRIVATE src)
    target_compile_definitions(memories_campaign_music_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_campaign_music_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_campaign_music_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_campaign_music_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_campaign_music COMMAND memories_campaign_music_test)
    if(NOT MSVC)
        add_executable(memories_ai_hard_mode_adapter_test
            tests/pc/ai_hard_mode_adapter_test.c)
        memories_link_shipped_script(memories_ai_hard_mode_adapter_test)
        target_compile_definitions(memories_ai_hard_mode_adapter_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_ai_hard_mode_adapter_test PRIVATE -m32)
        target_link_options(memories_ai_hard_mode_adapter_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_ai_hard_mode_adapter_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_ai_hard_mode_adapter COMMAND memories_ai_hard_mode_adapter_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        add_executable(memories_combat_immunity_piercing_test
            tests/pc/combat_immunity_piercing_runtime.c src/pc/cards/monster_effects_duel.c)
        memories_link_shipped_script(memories_combat_immunity_piercing_test)
        target_compile_definitions(memories_combat_immunity_piercing_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_combat_immunity_piercing_test PRIVATE -m32)
        target_link_options(memories_combat_immunity_piercing_test PRIVATE -m32)
        if(WIN32)
            target_compile_options(memories_combat_immunity_piercing_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_combat_immunity_piercing COMMAND memories_combat_immunity_piercing_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    endif()
    add_executable(memories_fs_test tests/pc/fs_test.c src/pc/platform/paths.c src/pc/saves/save_slots.c)
    target_include_directories(memories_fs_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_fs_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_fs COMMAND memories_fs_test)
    # The Android crash report offer's reports folder (report_folder.h).
    add_executable(memories_report_folder_test tests/pc/report_folder_test.c src/pc/platform/report_folder.c)
    target_include_directories(memories_report_folder_test PRIVATE src tests/pc)
    target_compile_definitions(memories_report_folder_test PRIVATE MEMORIES_REPORT_FOLDER_TEST)
    if(NOT MSVC)
        target_compile_options(memories_report_folder_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_report_folder COMMAND memories_report_folder_test)
    add_executable(memories_pc_core_test tests/pc/core_test.c)
    target_link_libraries(memories_pc_core_test PRIVATE memories_pc_core)
    add_test(NAME pc_core COMMAND memories_pc_core_test)
    add_executable(memories_packet_test tests/pc/packet_test.c)
    target_link_libraries(memories_packet_test PRIVATE memories_pc_core)
    add_test(NAME pc_packets COMMAND memories_packet_test)
    # Where a script's polygons go: the mods' packet area, or the game's own buffers without one.
    add_executable(memories_script_packets_test tests/pc/script_packets_test.c src/pc/sdk/script_packets.c src/pc/mod_packets.c)
    target_include_directories(memories_script_packets_test PRIVATE src)
    target_compile_definitions(memories_script_packets_test PRIVATE MEMORIES_PC)
    if(WIN32)
        target_link_libraries(memories_script_packets_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_script_packets_test PRIVATE -w) # the game's headers on a host
    endif()
    add_test(NAME pc_script_packets COMMAND memories_script_packets_test)
    add_test(NAME pc_script_packets_none COMMAND memories_script_packets_test none)
    add_executable(memories_libgs_ot_test tests/pc/libgs_ot_test.c)
    target_link_libraries(memories_libgs_ot_test PRIVATE memories_pc_core)
    add_test(NAME pc_libgs_ot COMMAND memories_libgs_ot_test)
    add_executable(memories_texture_dump_clear_test tests/pc/texture_dump_clear_test.c
        src/pc/render/texture_dump.c)
    target_include_directories(memories_texture_dump_clear_test PRIVATE src)
    if(WIN32)
        target_link_libraries(memories_texture_dump_clear_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_texture_dump_clear_test PRIVATE
            -Wall -Wextra -Wpedantic -Werror -Wno-strict-prototypes)
    endif()
    add_test(NAME pc_texture_dump_clear COMMAND memories_texture_dump_clear_test)
    # The translated runtime models a 64-bit host; 32-bit native targets
    # retain their existing direct-memory contracts and test inventory.
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_executable(memories_texture_dump_guest_pointer_test tests/pc/texture_dump_guest_pointer_test.c
            src/pc/render/texture_dump.c)
        target_include_directories(memories_texture_dump_guest_pointer_test PRIVATE src)
        target_compile_definitions(memories_texture_dump_guest_pointer_test PRIVATE MEMORIES_TRANSLATED)
        if(WIN32)
            target_link_libraries(memories_texture_dump_guest_pointer_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_texture_dump_guest_pointer_test PRIVATE
                -Wall -Wextra -Wpedantic -Werror -Wno-strict-prototypes)
        endif()
        add_test(NAME pc_texture_dump_guest_pointer COMMAND memories_texture_dump_guest_pointer_test)
    endif()

    add_executable(memories_pgxp_test tests/pc/pgxp_test.c)
    target_link_libraries(memories_pgxp_test PRIVATE memories_pc_core)
    add_test(NAME pc_pgxp COMMAND memories_pgxp_test)
    add_executable(memories_gte_test tests/pc/gte_test.c)
    target_link_libraries(memories_gte_test PRIVATE memories_pc_core)
    add_test(NAME pc_gte COMMAND memories_gte_test)
    # Pgxp_MaybeVertexWord is `static inline` in the header itself (pure,
    # no dependency on libgpu.c or anything it pulls in), so this test needs
    # no library, just the include path.
    add_executable(memories_libgpu_test tests/pc/libgpu_test.c)
    target_include_directories(memories_libgpu_test PRIVATE src)
    add_test(NAME pc_libgpu COMMAND memories_libgpu_test)
    # Clang's per-file fp-contract pragma in libpress must preserve its
    # reference pixels even when the caller enables FMA contraction.
    if(CMAKE_C_COMPILER_ID MATCHES "Clang")
        foreach(contract fast off)
            add_executable(memories_libpress_${contract}_test tests/pc/libpress_test.c src/pc/sdk/libpress.c)
            target_include_directories(memories_libpress_${contract}_test PRIVATE src)
            target_compile_options(memories_libpress_${contract}_test PRIVATE
                -O2 -Wall -Wextra -Wpedantic -Werror -Wno-strict-prototypes -ffp-contract=${contract})
            if(UNIX)
                target_link_libraries(memories_libpress_${contract}_test PRIVATE m)
            endif()
            add_test(NAME pc_libpress_contract_${contract} COMMAND memories_libpress_${contract}_test)
        endforeach()
    endif()
    add_executable(memories_soft_gpu_test tests/pc/soft_gpu_test.c)
    target_link_libraries(memories_soft_gpu_test PRIVATE memories_pc_core)
    add_test(NAME pc_soft_gpu COMMAND memories_soft_gpu_test)
    # What the OpenGL picture compares of a texture bank, against the words
    # the shader reads.
    add_executable(memories_bank_marks_test tests/pc/bank_marks_test.c)
    target_include_directories(memories_bank_marks_test PRIVATE src include)
    add_test(NAME pc_bank_marks COMMAND memories_bank_marks_test)
    # Each reader inside the software GPU settles what it reads
    # (notes/pc-build.md, "Settling VRAM before it is read").
    add_executable(memories_soft_gpu_settle_test tests/pc/soft_gpu_settle_test.c)
    target_link_libraries(memories_soft_gpu_settle_test PRIVATE memories_pc_core)
    if(WIN32)
        target_link_libraries(memories_soft_gpu_settle_test PRIVATE memories_pc_fs) # setenv, for the texture dump
    endif()
    add_test(NAME pc_soft_gpu_settle COMMAND memories_soft_gpu_settle_test)
    # Kept back or rastered as it comes, the same VRAM, stores, states, tags
    # (notes/pc-build.md, "The deferred raster").
    add_executable(memories_soft_gpu_deferred_test tests/pc/soft_gpu_deferred_test.c)
    target_link_libraries(memories_soft_gpu_deferred_test PRIVATE memories_pc_core)
    if(NOT MSVC AND NOT APPLE)
        # The test counts what is allocated from its stand-in for the clock's
        # tick, where nothing may be (a patch is made without allocating).
        target_link_options(memories_soft_gpu_deferred_test PRIVATE
            -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
        target_compile_definitions(memories_soft_gpu_deferred_test PRIVATE SOFT_GPU_TEST_WRAP_ALLOC=1)
    endif()
    add_test(NAME pc_soft_gpu_deferred COMMAND memories_soft_gpu_deferred_test)
    add_executable(memories_settings_test tests/pc/settings_test.c src/pc/platform/settings.c
        src/pc/platform/paths.c)
    target_include_directories(memories_settings_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_settings_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_settings COMMAND memories_settings_test)
    add_executable(memories_first_start_test tests/pc/first_start_test.c src/pc/platform/settings.c
        src/pc/platform/paths.c src/pc/platform/picture_guard.c)
    target_include_directories(memories_first_start_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_first_start_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_first_start COMMAND memories_first_start_test)
    add_executable(memories_picture_guard_test tests/pc/picture_guard_test.c src/pc/platform/picture_guard.c)
    target_include_directories(memories_picture_guard_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_picture_guard_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_picture_guard COMMAND memories_picture_guard_test)
    add_executable(memories_save_slots_test tests/pc/save_slots_test.c src/pc/saves/save_slots.c
        src/pc/platform/paths.c)
    target_include_directories(memories_save_slots_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_save_slots_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_save_slots COMMAND memories_save_slots_test)
    add_executable(memories_user_dir_test tests/pc/user_dir_test.c src/pc/platform/paths.c)
    target_include_directories(memories_user_dir_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_user_dir_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_user_dir COMMAND memories_user_dir_test)
    add_executable(memories_save_menu_test tests/pc/save_menu_test.c src/pc/saves/save_menu.c
        src/pc/saves/save_slots.c src/pc/platform/paths.c)
    target_include_directories(memories_save_menu_test PRIVATE src tests/pc)
    if(NOT MSVC)
        target_compile_options(memories_save_menu_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        foreach(target memories_save_slots_test memories_save_menu_test)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endforeach()
    endif()
    add_test(NAME pc_save_menu COMMAND memories_save_menu_test)
    add_executable(memories_save_transfer_test tests/pc/save_transfer_test.c src/pc/saves/save_transfer.c src/pc/saves/save_slots.c
        src/pc/platform/paths.c src/pc/mods/import.c src/pc/mods/json.c src/pc/guest/sha256.c src/pc/compat/fs.c)
    target_include_directories(memories_save_transfer_test PRIVATE src tests/pc)
    target_compile_definitions(memories_save_transfer_test PRIVATE SAVE_TRANSFER_TEST_HOOKS)
    if(NOT MSVC)
        target_compile_options(memories_save_transfer_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    target_link_libraries(memories_save_transfer_test PRIVATE ZLIB::ZLIB)
    add_test(NAME pc_save_transfer COMMAND memories_save_transfer_test)
    add_executable(memories_title_jump_test tests/pc/title_jump_test.c src/pc/platform/title_jump.c)
    target_include_directories(memories_title_jump_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_title_jump_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_title_jump_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_title_jump_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_title_jump COMMAND memories_title_jump_test)
    add_executable(memories_quit_prompt_test tests/pc/quit_prompt_test.c src/pc/platform/quit_prompt.c)
    target_include_directories(memories_quit_prompt_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_quit_prompt_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_quit_prompt COMMAND memories_quit_prompt_test)
    add_executable(memories_loading_test tests/pc/loading_test.c src/pc/platform/loading.c)
    target_include_directories(memories_loading_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_loading_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_loading COMMAND memories_loading_test)
    add_executable(memories_host_actions_test tests/pc/host_actions_test.c src/pc/platform/host_actions.c
        src/pc/platform/controls.c src/pc/platform/quit_prompt.c)
    target_include_directories(memories_host_actions_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_host_actions_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_host_actions COMMAND memories_host_actions_test)
    add_executable(memories_button_layout_test tests/pc/button_layout_test.c)
    target_include_directories(memories_button_layout_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_button_layout_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_button_layout COMMAND memories_button_layout_test)
    add_executable(memories_model_gate_command_test tests/pc/model_gate_command_test.c)
    target_include_directories(memories_model_gate_command_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_gate_command_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_model_gate_command COMMAND memories_model_gate_command_test)
    add_executable(memories_text_drag_test tests/pc/text_drag_test.c src/pc/platform/text_drag.c)
    target_include_directories(memories_text_drag_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_text_drag_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_text_drag COMMAND memories_text_drag_test)
    add_executable(memories_touch_pad_test tests/pc/touch_pad_test.c src/pc/platform/touch_pad.c)
    target_include_directories(memories_touch_pad_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_touch_pad_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(memories_touch_pad_test PRIVATE m)
    endif()
    add_test(NAME pc_touch_pad COMMAND memories_touch_pad_test)
    add_executable(memories_touch_art_test tests/pc/touch_art_test.c src/pc/platform/touch_pad_art.c
        src/pc/platform/touch_pad_large_art.c src/pc/cards/disc_art.c)
    target_include_directories(memories_touch_art_test PRIVATE src)
    target_compile_definitions(memories_touch_art_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_touch_art_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(memories_touch_art_test PRIVATE m)
    endif()
    add_test(NAME pc_touch_art COMMAND memories_touch_art_test)
    add_executable(memories_json_test tests/pc/json_test.c src/pc/mods/json.c)
    target_include_directories(memories_json_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_json_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_json COMMAND memories_json_test)
    add_executable(memories_json_oom_test tests/pc/json_oom_test.c)
    target_include_directories(memories_json_oom_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_json_oom_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_json_oom COMMAND memories_json_oom_test)
    add_executable(memories_deck_slots_test tests/pc/deck_slots_test.c src/pc/saves/deck_slots.c
        src/pc/platform/paths.c)
    target_include_directories(memories_deck_slots_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_deck_slots_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_deck_slots COMMAND memories_deck_slots_test)
    # The indirect-branch thunks every game unit calls through, which send a
    # call to a guest address to its native function without DEP: 32-bit x86.
    if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
        add_executable(memories_branch_thunks_test tests/pc/branch_thunks_test.c src/pc/guest/branch_thunks.c)
        target_include_directories(memories_branch_thunks_test PRIVATE src)
        if(CMAKE_C_COMPILER_ID MATCHES "Clang")
            target_compile_options(memories_branch_thunks_test PRIVATE -mretpoline-external-thunk)
        else()
            target_compile_options(memories_branch_thunks_test PRIVATE -mindirect-branch=thunk-extern
                -mindirect-branch-register)
        endif()
        target_compile_options(memories_branch_thunks_test PRIVATE -Wall -Wextra -Werror)
        # A fixed base, as the game has: a randomized one can put the test's
        # own code where the thunks' one-test fast path takes it for guest
        # memory (below 2 MiB on a CI runner).
        if(WIN32)
            target_link_options(memories_branch_thunks_test PRIVATE -Wl,--disable-dynamicbase)
        endif()
        add_test(NAME pc_branch_thunks COMMAND memories_branch_thunks_test)
    endif()
    # The MIPS interpreter's call into a native function whose argument list
    # outruns the words it forwards (Model_QueueTintRequestForParts' parts).
    # Guest addresses are 32-bit words: a 32-bit build only.
    if(NOT MSVC AND (CMAKE_SIZEOF_VOID_P EQUAL 4 OR NOT WIN32))
        add_executable(memories_mips_varargs_test tests/pc/mips_varargs_test.c src/pc/guest/mips.c
            src/pc/guest/state_io.c)
        memories_link_game_units(memories_mips_varargs_test src/game/model.c)
        target_include_directories(memories_mips_varargs_test PRIVATE src)
        target_compile_definitions(memories_mips_varargs_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        target_compile_options(memories_mips_varargs_test PRIVATE -Wall)
        # clock_gettime (mips.c's trace): winpthread's on MinGW
        target_link_libraries(memories_mips_varargs_test PRIVATE Threads::Threads)
        if(NOT WIN32)
            target_compile_options(memories_mips_varargs_test PRIVATE -m32)
            target_link_options(memories_mips_varargs_test PRIVATE -m32)
        else()
            target_compile_options(memories_mips_varargs_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_mips_varargs COMMAND memories_mips_varargs_test)
        # The interpreter's stack as save states carry it (chunk "mips-stack").
        add_executable(memories_mips_stack_test tests/pc/mips_stack_test.c src/pc/guest/mips.c
            src/pc/guest/state_io.c)
        target_include_directories(memories_mips_stack_test PRIVATE src)
        target_compile_definitions(memories_mips_stack_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        target_compile_options(memories_mips_stack_test PRIVATE -Wall)
        target_link_libraries(memories_mips_stack_test PRIVATE Threads::Threads)
        if(NOT WIN32)
            target_compile_options(memories_mips_stack_test PRIVATE -m32)
            target_link_options(memories_mips_stack_test PRIVATE -m32)
        else()
            target_compile_options(memories_mips_stack_test PRIVATE -mno-ms-bitfields)
        endif()
        add_test(NAME pc_mips_stack COMMAND memories_mips_stack_test)
    endif()
    # Lua and the port's side of it (build_config.py, LUA_SOURCES), which mods.c runs script mods with.
    file(GLOB MEMORIES_LUA_LIBRARY src/pc/third_party/lua/*.c)
    set_source_files_properties(${MEMORIES_LUA_LIBRARY} PROPERTIES COMPILE_OPTIONS "-w") # its warnings are not ours
    add_library(memories_lua OBJECT ${MEMORIES_LUA_LIBRARY} src/pc/mods/lua_runtime.c src/pc/mods/lua_sandbox.c src/pc/mods/lua_library.c
        src/pc/mods/lua_yfm.c src/pc/mods/lua_game.c src/pc/mods/lua_model.c)
    target_include_directories(memories_lua PRIVATE src)
    # mod_libc.c lends mods the indirect-branch thunks (src/pc/guest/branch_thunks.c).
    if(WIN32)
        link_libraries(ws2_32)  # src/pc/mods/link.c (API 36) uses winsock
    endif()
    add_executable(memories_mods_test tests/pc/mods_test.c $<TARGET_OBJECTS:memories_lua> src/pc/platform/loading.c src/pc/mods/mods.c src/pc/mods/link.c src/pc/mods/mod_budget.c src/pc/mods/events.c src/pc/mods/hooks.c src/pc/mods/manager.c src/pc/mods/overlap.c src/pc/mods/mod_libc.c
        src/pc/mods/object_loader.c src/pc/mods/json.c src/pc/guest/branch_thunks.c src/pc/mod_packets.c
        src/pc/mods/model_rows.c src/pc/guest/sha256.c src/pc/platform/paths.c src/pc/platform/settings.c)
    target_include_directories(memories_mods_test PRIVATE src)
    # The mod C library hands mods the maths functions and reads the monotonic
    # clock, which on Windows (clock_gettime) comes from the threads library;
    # libpng reads a mod's pictures (host->load_image).
    find_package(Threads REQUIRED)
    find_package(PNG REQUIRED)
    target_link_libraries(memories_mods_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_mods_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_mods COMMAND memories_mods_test)
    set(MOD_TEST_SOURCES $<TARGET_OBJECTS:memories_lua> src/pc/platform/loading.c src/pc/mods/mods.c src/pc/mods/link.c src/pc/mods/mod_budget.c src/pc/mods/manager.c src/pc/mods/overlap.c src/pc/mods/events.c src/pc/mods/hooks.c
        src/pc/mods/mod_libc.c src/pc/mods/object_loader.c src/pc/mods/json.c src/pc/guest/branch_thunks.c src/pc/mod_packets.c
        src/pc/mods/model_rows.c src/pc/guest/sha256.c src/pc/platform/paths.c src/pc/platform/settings.c)
    add_executable(memories_mods_signature_test tests/pc/mods_signature_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_signature_test PRIVATE src)
    target_link_libraries(memories_mods_signature_test PRIVATE m Threads::Threads PNG::PNG)
    add_test(NAME pc_mods_signature COMMAND memories_mods_signature_test)
    # The campaign map's patches of a Save in the in-game editor, against a fresh start.
    add_executable(memories_mods_map_live_test tests/pc/mods_map_live_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_map_live_test PRIVATE src)
    target_link_libraries(memories_mods_map_live_test PRIVATE m Threads::Threads PNG::PNG)
    add_test(NAME pc_mods_map_live COMMAND memories_mods_map_live_test)
    # A replay's mod set (mods.h, Mods_ReplayBegin): from boot and from a start state.
    add_executable(memories_mods_replay_test tests/pc/mods_replay_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_replay_test PRIVATE src)
    target_link_libraries(memories_mods_replay_test PRIVATE m Threads::Threads PNG::PNG)
    add_test(NAME pc_mods_replay COMMAND memories_mods_replay_test)
    add_test(NAME pc_mods_replay_here COMMAND memories_mods_replay_test here)
    # A mod that is on for the ones with a key it reads ("on_for"), and yfm.manifests.
    add_executable(memories_mods_on_for_test tests/pc/mods_on_for_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_on_for_test PRIVATE src)
    target_link_libraries(memories_mods_on_for_test PRIVATE m Threads::Threads PNG::PNG)
    if(WIN32)
        target_link_libraries(memories_mods_on_for_test PRIVATE memories_pc_fs)
    endif()
    foreach(case asked nobody off own variable replay file live pack pack_locked pack_bare pack_again)
        add_test(NAME pc_mods_on_for_${case} COMMAND memories_mods_on_for_test ${case})
    endforeach()
    # A script mod's sandbox, budgets, files and random sequence (src/pc/mods/lua_runtime.c), against a stand-in host.
    add_executable(memories_lua_runtime_test tests/pc/lua_runtime_test.c $<TARGET_OBJECTS:memories_lua> src/pc/mods/json.c src/pc/platform/paths.c)
    target_include_directories(memories_lua_runtime_test PRIVATE src tests/pc)
    target_link_libraries(memories_lua_runtime_test PRIVATE m)
    if(WIN32)
        target_link_libraries(memories_lua_runtime_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_lua_runtime_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_lua_runtime COMMAND memories_lua_runtime_test)
    # The in-game editor (notes/in-game-editor.md): its plain Lua parts, and how it writes a mod's mod.json.
    add_executable(memories_lua_script_test tests/pc/lua_script_test.c ${MEMORIES_LUA_LIBRARY})
    target_include_directories(memories_lua_script_test PRIVATE src)
    target_link_libraries(memories_lua_script_test PRIVATE m)
    add_test(NAME pc_editor_widgets COMMAND memories_lua_script_test tests/pc/editor_widgets_test.lua
        editor/widgets.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME pc_editor_project COMMAND memories_lua_script_test tests/pc/editor_project_test.lua
        editor/project.lua editor/names.lua editor/pools.lua editor/fusions.lua editor/equips.lua
        tests/pc/editor_random_test.lua tests/pc/editor_ritual_random_test.lua tests/pc/editor_duelist_random_test.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME pc_editor_monster_effects COMMAND memories_lua_script_test tests/pc/editor_monster_effects_test.lua
        editor/monster_effects.lua editor/names.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME pc_editor_screens COMMAND memories_lua_script_test tests/pc/editor_screens_test.lua editor/
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME pc_editor_pools COMMAND memories_lua_script_test tests/pc/editor_pools_test.lua editor/pools.lua
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME pc_editor_added COMMAND memories_lua_script_test tests/pc/editor_added_test.lua
        editor/added_cards.lua editor/names.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    # 3D Monsters (mods/3d-monsters), a script, over a stand-in of the game: its fights, its budget, its errors.
    add_test(NAME pc_lua_3d_monsters COMMAND memories_lua_script_test tests/pc/lua_3d_monsters_test.lua
        mods/3d-monsters/main.lua src/pc/mods/script_functions.inc WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    # AI Hard Mode's strength for each duelist, and the spells and traps whose effect a mod replaced.
    add_test(NAME pc_ai_hard_levels COMMAND memories_lua_script_test tests/pc/ai_hard_levels_test.lua
        mods/ai-hard-mode/main.lua mods/ai-hard-mode/mod.json WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    # The editor's Save end to end: its Lua project through the real C writer (editor_data.c, mod_project.c).
    add_executable(memories_editor_save_test tests/pc/editor_save_test.c src/pc/platform/editor_data.c
        src/pc/mods/mod_project.c src/pc/mods/json_write.c src/pc/mods/json.c src/pc/platform/paths.c
        src/pc/cards/disc_fusions.c src/pc/cards/disc_equips.c src/pc/cards/disc_rituals.c src/pc/cards/disc_map.c
        ${MEMORIES_LUA_LIBRARY})
    target_include_directories(memories_editor_save_test PRIVATE src)
    target_compile_definitions(memories_editor_save_test PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(memories_editor_save_test PRIVATE m)
    if(WIN32)
        target_link_libraries(memories_editor_save_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        # The game's own units are built with -w (MEMORIES_GAME_UNIT_OPTIONS): this test has them as they are.
        set_source_files_properties(src/pc/platform/editor_data.c PROPERTIES COMPILE_OPTIONS "-w")
        target_compile_options(memories_editor_save_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_editor_save COMMAND memories_editor_save_test editor/ WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(pc_editor_save PROPERTIES
        ENVIRONMENT "MEMORIES_USER_DIR=${CMAKE_BINARY_DIR}/editor-save-user")
    # yfm.ui (editor_ui.c) on a canvas of its own: the menu, the disc and the card art stubbed.
    add_executable(memories_editor_ui_test tests/pc/editor_ui_test.c src/pc/platform/editor_ui.c
        src/pc/cards/card_picture.c src/pc/platform/paths.c ${MEMORIES_LUA_LIBRARY})
    target_include_directories(memories_editor_ui_test PRIVATE src)
    target_compile_definitions(memories_editor_ui_test PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(memories_editor_ui_test PRIVATE m)
    if(WIN32)
        target_link_libraries(memories_editor_ui_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_editor_ui_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_editor_ui COMMAND memories_editor_ui_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(pc_editor_ui PROPERTIES ENVIRONMENT "MEMORIES_USER_DIR=${CMAKE_BINARY_DIR}/editor-ui-user")
    # The Drops and Decks tabs of stock opponents, end to end: a random script (300 seeded mod.json files,
    # edited, saved through the real writer, read back) on the same stand-in game.
    add_executable(memories_editor_pools_save_test tests/pc/editor_pools_save_test.c src/pc/platform/editor_data.c
        src/pc/mods/mod_project.c src/pc/mods/json_write.c src/pc/mods/json.c src/pc/platform/paths.c
        src/pc/cards/disc_fusions.c src/pc/cards/disc_equips.c src/pc/cards/disc_rituals.c src/pc/cards/disc_map.c
        ${MEMORIES_LUA_LIBRARY})
    target_include_directories(memories_editor_pools_save_test PRIVATE src)
    target_compile_definitions(memories_editor_pools_save_test PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(memories_editor_pools_save_test PRIVATE m)
    if(WIN32)
        target_link_libraries(memories_editor_pools_save_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        set_source_files_properties(src/pc/platform/editor_data.c PROPERTIES COMPILE_OPTIONS "-w")
        target_compile_options(memories_editor_pools_save_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_editor_pools_save
        COMMAND memories_editor_pools_save_test editor/ tests/pc/editor_pools_save_test.lua
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(pc_editor_pools_save PROPERTIES
        ENVIRONMENT "MEMORIES_USER_DIR=${CMAKE_BINARY_DIR}/editor-pools-save-user")
    add_executable(memories_json_write_test tests/pc/json_write_test.c src/pc/mods/json_write.c src/pc/mods/json.c)
    add_executable(memories_mod_project_test tests/pc/mod_project_test.c src/pc/mods/mod_project.c
        src/pc/mods/json_write.c src/pc/mods/json.c)
    foreach(test json_write mod_project)
        target_include_directories(memories_${test}_test PRIVATE src)
        if(WIN32)
            target_link_libraries(memories_${test}_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_${test}_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        add_test(NAME pc_${test} COMMAND memories_${test}_test)
    endforeach()
    # A script mod in the mod system (mods.c), over the mods test's fixtures.
    # AI Hard Mode's planner (mods/ai-hard-mode/main.lua): what it is to decide, and that it decides as it did.
    add_executable(memories_ai_hard_mode_test tests/pc/ai_hard_mode_test.c)
    memories_link_shipped_script(memories_ai_hard_mode_test)
    add_test(NAME pc_ai_hard_mode COMMAND memories_ai_hard_mode_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_executable(memories_ai_hard_lua_test tests/pc/ai_hard_lua_test.c)
    memories_link_shipped_script(memories_ai_hard_lua_test)
    add_test(NAME pc_ai_hard_lua COMMAND memories_ai_hard_lua_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_executable(memories_lua_mods_test tests/pc/lua_mods_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_lua_mods_test PRIVATE src)
    target_link_libraries(memories_lua_mods_test PRIVATE m Threads::Threads PNG::PNG)
    if(WIN32)
        target_link_libraries(memories_lua_mods_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_lua_mods_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_lua_mods COMMAND memories_lua_mods_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}) # it reads examples/mods/lua-rules and mods/reward-pool-selector
    # yfm.model there, over a stand-in of the model service that keeps who holds what as the real one does.
    add_executable(memories_lua_model_test tests/pc/lua_model_test.c src/pc/models/model_handles.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_lua_model_test PRIVATE src)
    target_link_libraries(memories_lua_model_test PRIVATE m Threads::Threads PNG::PNG)
    if(WIN32)
        target_link_libraries(memories_lua_model_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_lua_model_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_lua_model COMMAND memories_lua_model_test)
    # What looks a mod's model over before the game parses it (src/pc/models/model_check.c).
    add_executable(memories_model_check_test tests/pc/model_check_test.c src/pc/models/model_check.c)
    target_include_directories(memories_model_check_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_check_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(memories_model_check_test PRIVATE m)
    endif()
    add_test(NAME pc_model_check COMMAND memories_model_check_test)
    # A mod's .glb file (src/pc/models/glb.c): what is made of it, what is refused, and files changed at random.
    add_executable(memories_glb_test tests/pc/glb_test.c src/pc/models/glb.c)
    target_include_directories(memories_glb_test PRIVATE src)
    target_link_libraries(memories_glb_test PRIVATE PNG::PNG)
    if(NOT MSVC)
        target_link_libraries(memories_glb_test PRIVATE m)
        target_compile_options(memories_glb_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_glb COMMAND memories_glb_test)
    # The game's side of it (src/pc/models/lua_models.c), over stand-ins of the service and the cards: its structures are the
    # console's, so a 32-bit program, on Linux.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(memories_lua_models_test tests/pc/lua_models_test.c)
        target_include_directories(memories_lua_models_test PRIVATE src)
        target_compile_definitions(memories_lua_models_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_lua_models_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_lua_models_test PRIVATE -m32 -g -w)
        target_link_options(memories_lua_models_test PRIVATE -m32)
        add_test(NAME pc_lua_models COMMAND memories_lua_models_test)
    endif()
    add_executable(memories_mods_refused_test tests/pc/mods_refused_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_refused_test PRIVATE src)
    target_compile_definitions(memories_mods_refused_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_mods_refused_test PRIVATE m Threads::Threads PNG::PNG)
    foreach(case budget replay-budget restart replay unwritable)
        add_test(NAME pc_mods_refused_${case} COMMAND memories_mods_refused_test ${case})
    endforeach()
    add_executable(memories_mods_manager_test tests/pc/mods_manager_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_manager_test PRIVATE src)
    target_link_libraries(memories_mods_manager_test PRIVATE m Threads::Threads PNG::PNG)
    add_test(NAME pc_mods_manager COMMAND memories_mods_manager_test)
    # The mods folder the player chose (src/pc/mods/mods.c, Mods_Folder): each case
    # is a process of its own, as Mods_Load scans once.
    find_package(ZLIB REQUIRED)
    add_executable(memories_mods_folder_test tests/pc/mods_folder_test.c src/pc/mods/import.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_mods_folder_test PRIVATE src)
    target_link_libraries(memories_mods_folder_test PRIVATE m Threads::Threads ZLIB::ZLIB PNG::PNG)
    foreach(mods_folder_case file precedence missing notfolder owned owned-up owned-user env envempty exclusive code)
        add_test(NAME pc_mods_folder_${mods_folder_case} COMMAND memories_mods_folder_test ${mods_folder_case})
    endforeach()
    # Modpacks across launches: the test runs itself once per launch, on one user directory.
    add_executable(memories_modpack_test tests/pc/modpack_test.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_modpack_test PRIVATE src)
    target_link_libraries(memories_modpack_test PRIVATE m Threads::Threads PNG::PNG)
    add_test(NAME pc_modpack COMMAND memories_modpack_test)
    # envempty has nothing to test on Windows, which removes a variable set to nothing: it exits 77 there.
    set_tests_properties(pc_mods_folder_envempty PROPERTIES SKIP_RETURN_CODE 77)
    # What enabled mods change in common (src/pc/mods/overlap.c): the mods in
    # tests/pc/mod_overlaps, whose lines the FM Editor's check must find too.
    add_executable(memories_mods_overlap_test tests/pc/mods_overlap_test.c src/pc/mods/overlap.c src/pc/mods/json.c
                   src/pc/platform/paths.c)
    target_include_directories(memories_mods_overlap_test PRIVATE src)
    target_compile_definitions(memories_mods_overlap_test PRIVATE MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_mods_overlap_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_mods_overlap COMMAND memories_mods_overlap_test)
    add_executable(memories_starchip_award_test tests/pc/starchip_award_test.c src/pc/mods/events.c)
    target_include_directories(memories_starchip_award_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_starchip_award_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_starchip_award COMMAND memories_starchip_award_test)
    add_executable(memories_disc_test tests/pc/disc_test.c src/pc/sdk/libds.c ${MOD_TEST_SOURCES})
    target_include_directories(memories_disc_test PRIVATE src)
    # The bigger models' arenas where a test process (32 bits without
    # --large-address-aware, or under ASan) can map them.
    target_compile_definitions(memories_disc_test PRIVATE MEMORIES_PC _POSIX_C_SOURCE=200809L
                               MODEL_ARENA_BASE=0x50000000u)
    target_link_libraries(memories_disc_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_disc_test PRIVATE -Wall -Wextra -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_disc_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_disc_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_disc COMMAND memories_disc_test)
    add_test(NAME pc_disc_capacity COMMAND memories_disc_test capacity)
    add_test(NAME pc_disc_failed_code COMMAND memories_disc_test failed-code)
    add_test(NAME pc_disc_models COMMAND memories_disc_test models)
    add_test(NAME pc_disc_bigger_models COMMAND memories_disc_test bigger-models)
    add_test(NAME pc_disc_skin_models COMMAND memories_disc_test skin-models)
    # The disc's fusion table (src/pc/cards/disc_fusions.c), read from fixture bytes.
    add_executable(memories_disc_fusions_test tests/pc/disc_fusions_test.c src/pc/cards/disc_fusions.c)
    target_include_directories(memories_disc_fusions_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_fusions_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_fusions COMMAND memories_disc_fusions_test)
    # The disc's equip table (src/pc/cards/disc_equips.c), read from fixture bytes.
    add_executable(memories_disc_equips_test tests/pc/disc_equips_test.c src/pc/cards/disc_equips.c)
    target_include_directories(memories_disc_equips_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_equips_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_equips COMMAND memories_disc_equips_test)
    # The AI guard's ends and counts (src/pc/cards/ai_guard.c), with the game's
    # fallback AI and a save state stood in for. --gc-sections drops what the
    # test does not reach, with its references. fs.c is the shared env helper
    # on Windows (getenv in ai_guard.c), as the other tests that compile it
    # do: the PE linker resolves all its symbols before GC, so the ones the
    # test never reaches must be there too, and they are the same file's.
    add_executable(memories_ai_guard_test tests/pc/ai_guard_test.c src/pc/cards/ai_guard.c
        src/pc/guest/sha256.c src/pc/compat/fs.c)
    target_include_directories(memories_ai_guard_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_ai_guard_test PRIVATE -ffunction-sections -fdata-sections
            -Wall -Wextra -Wpedantic -Werror)
        target_link_options(memories_ai_guard_test PRIVATE -Wl,--gc-sections)
    endif()
    add_test(NAME pc_ai_guard COMMAND memories_ai_guard_test)
    # The pools of the disc's opponents (src/pc/cards/disc_pools.c), as played and as the disc has them.
    add_executable(memories_disc_pools_test tests/pc/disc_pools_test.c src/pc/cards/disc_pools.c)
    target_include_directories(memories_disc_pools_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_pools_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_pools COMMAND memories_disc_pools_test)
    # The disc's campaign map (src/pc/cards/disc_map.c), read from fixture bytes.
    add_executable(memories_disc_map_test tests/pc/disc_map_test.c src/pc/cards/disc_map.c)
    target_include_directories(memories_disc_map_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_map_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_map COMMAND memories_disc_map_test)
    # A card's own art record on the disc (src/pc/cards/disc_card.c), read from fixture bytes.
    add_executable(memories_disc_card_test tests/pc/disc_card_test.c src/pc/cards/disc_card.c)
    target_include_directories(memories_disc_card_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_card_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_card COMMAND memories_disc_card_test)
    # A card's art record as pixels (src/pc/cards/card_picture.c), from a record made in the test.
    add_executable(memories_card_picture_test tests/pc/card_picture_test.c src/pc/cards/card_picture.c)
    target_include_directories(memories_card_picture_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_card_picture_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_card_picture COMMAND memories_card_picture_test)
    # The disc's ritual table (src/pc/cards/disc_rituals.c), read from fixture bytes.
    add_executable(memories_disc_rituals_test tests/pc/disc_rituals_test.c src/pc/cards/disc_rituals.c)
    target_include_directories(memories_disc_rituals_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_disc_rituals_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_disc_rituals COMMAND memories_disc_rituals_test)
    # The test includes cards.c and relies on --gc-sections to drop the parts
    # that need the game and renderer. ELF linkers resolve symbols after GC;
    # the PE linker reports them before it, so this test is ELF-only.
    if(NOT WIN32 AND NOT MSVC)
        add_executable(memories_cards_identity_test tests/pc/cards_identity_test.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c src/pc/platform/paths.c
                       src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
        target_link_libraries(memories_cards_identity_test PRIVATE Threads::Threads)
        target_include_directories(memories_cards_identity_test PRIVATE src)
        target_compile_definitions(memories_cards_identity_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_cards_identity_test PRIVATE -ffunction-sections -fdata-sections)
        target_link_options(memories_cards_identity_test PRIVATE -Wl,--gc-sections)
        add_test(NAME pc_cards_identity COMMAND memories_cards_identity_test)
        add_executable(memories_card_notes_test tests/pc/card_notes_test.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c src/pc/cards/card_notes.c
                       src/pc/mods/json.c src/pc/platform/paths.c)
        target_link_libraries(memories_card_notes_test PRIVATE Threads::Threads)
        target_include_directories(memories_card_notes_test PRIVATE src)
        target_compile_definitions(memories_card_notes_test PRIVATE MEMORIES_PC)
        target_compile_options(memories_card_notes_test PRIVATE -ffunction-sections -fdata-sections)
        target_link_options(memories_card_notes_test PRIVATE -Wl,--gc-sections)
        add_test(NAME pc_card_notes COMMAND memories_card_notes_test)
    endif()
    add_executable(memories_password_data_test tests/pc/password_data_test.c src/game/card_password.c)
    target_include_directories(memories_password_data_test PRIVATE src)
    target_compile_definitions(memories_password_data_test PRIVATE MEMORIES_PC)
    add_test(NAME pc_password_data COMMAND memories_password_data_test)
    add_executable(memories_tables_test tests/pc/tables_test.c src/pc/platform/loading.c src/pc/cards/fusion_table.c tests/pc/duelists_stubs.c tests/pc/fields_texture_pack_stub.c src/pc/cards/fields.c src/pc/mods/json.c)
    target_include_directories(memories_tables_test PRIVATE src)
    target_compile_definitions(memories_tables_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_tables_test PRIVATE -Wall -Wextra -Wpedantic -Werror ${MEMORIES_GAME_HEADER_WARNINGS})
    endif()
    add_test(NAME pc_tables COMMAND memories_tables_test WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # The battle damage's number past 32767 (damage_number.h).
    add_executable(memories_damage_number_test tests/pc/damage_number_test.c)
    target_include_directories(memories_damage_number_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_damage_number_test PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME pc_damage_number COMMAND memories_damage_number_test)
    add_executable(memories_fields_test tests/pc/fields_test.c src/pc/mods/json.c)
    target_include_directories(memories_fields_test PRIVATE src)
    target_compile_definitions(memories_fields_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_fields_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_fields COMMAND memories_fields_test)
    # Guardian Stars: the matchup table a mod's "guardian_stars" gives, pair by
    # pair against tests/pc/guardian_stars/*.expected, which the FM Editor's
    # test checks its own arithmetic against too.
    add_executable(memories_stars_test tests/pc/stars_test.c src/pc/mods/json.c
                   ${MEMORIES_GUARDIAN_STAR_MATCHUP})
    target_include_directories(memories_stars_test PRIVATE src)
    target_compile_definitions(memories_stars_test PRIVATE MEMORIES_PC
        MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_stars_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_stars COMMAND memories_stars_test)
    add_executable(memories_attributes_test tests/pc/attributes_test.c src/pc/mods/json.c)
    target_include_directories(memories_attributes_test PRIVATE src)
    target_compile_definitions(memories_attributes_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_attributes_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_attributes COMMAND memories_attributes_test)
    # A card's "stars" through cards.c's own add_entry, on a stand-in for the
    # disc's tables (notes/modding.md, "No star").
    add_executable(memories_cards_stars_test tests/pc/cards_stars_test.c src/pc/guest/state_io.c src/pc/platform/loading.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c tests/pc/attribute_icons_stub.c tests/pc/fields_texture_pack_stub.c src/pc/cards/stars.c src/pc/cards/attributes.c src/pc/cards/fields.c
                   src/pc/mods/json.c src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
    target_include_directories(memories_cards_stars_test PRIVATE src)
    target_link_libraries(memories_cards_stars_test PRIVATE Threads::Threads)
    target_compile_definitions(memories_cards_stars_test PRIVATE MEMORIES_PC)
    if(WIN32)
        target_link_libraries(memories_cards_stars_test PRIVATE memories_pc_fs)
    endif()
    if(NOT MSVC)
        target_compile_options(memories_cards_stars_test PRIVATE -Wall -Wextra)
    endif()
    # Under the sanitizers a value kept into a freed "cards" document is an error.
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_cards_stars_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_cards_stars_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_cards_stars COMMAND memories_cards_stars_test)
    if(MEMORIES_SANITIZERS)
        # What it builds lives until exit, as in the game: use after free, not leaks.
        set_tests_properties(pc_cards_stars PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    endif()
    # Two mods' "cards" in the load order the settings give, through the real
    # mod loader and cards.c's Cards_Build: once as the folders sort, once
    # with the second moved first (notes/more-cards.md).
    add_executable(memories_cards_order_test tests/pc/cards_order_test.c src/pc/guest/state_io.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c tests/pc/battle_models_stub.c tests/pc/attribute_icons_stub.c tests/pc/fields_texture_pack_stub.c src/pc/cards/stars.c src/pc/cards/attributes.c src/pc/cards/fields.c ${MOD_TEST_SOURCES}
                   src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
    target_link_libraries(memories_cards_order_test PRIVATE Threads::Threads)
    target_include_directories(memories_cards_order_test PRIVATE src)
    target_compile_definitions(memories_cards_order_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_cards_order_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_cards_order_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_cards_order_found COMMAND memories_cards_order_test found)
    add_test(NAME pc_cards_order_moved COMMAND memories_cards_order_test b-first)
    add_test(NAME pc_cards_order_gone COMMAND memories_cards_order_test gone)
    # An editor Save's re-read of a mod's card numbers (Mods_RereadCards and
    # Cards_Refresh): random cases in separate processes, where a refresh must
    # leave the tables exactly as a fresh start with the new mod.json does, and
    # a change to anything but a card's numbers must be refused.
    add_executable(memories_cards_refresh_test tests/pc/cards_refresh_test.c src/pc/guest/state_io.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c tests/pc/battle_models_stub.c tests/pc/attribute_icons_stub.c tests/pc/fields_texture_pack_stub.c src/pc/cards/stars.c src/pc/cards/attributes.c src/pc/cards/fields.c ${MOD_TEST_SOURCES}
                   src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
    target_link_libraries(memories_cards_refresh_test PRIVATE Threads::Threads)
    target_include_directories(memories_cards_refresh_test PRIVATE src)
    target_compile_definitions(memories_cards_refresh_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_cards_refresh_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_cards_refresh_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_cards_refresh COMMAND memories_cards_refresh_test)
    # A card's variants (cards.c, notes/more-cards.md): the family index, the
    # roll by each variant's own chance, the deck limit's family count, and the
    # Build Deck row's scroll through a save state's chunk (state_io.c).
    add_executable(memories_card_variants_test tests/pc/card_variants_test.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c src/pc/guest/state_io.c tests/pc/battle_models_stub.c tests/pc/attribute_icons_stub.c tests/pc/fields_texture_pack_stub.c src/pc/cards/stars.c src/pc/cards/attributes.c src/pc/cards/fields.c ${MOD_TEST_SOURCES}
                   src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
    target_include_directories(memories_card_variants_test PRIVATE src)
    target_compile_definitions(memories_card_variants_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_card_variants_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_card_variants_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_card_variants COMMAND memories_card_variants_test)
    # The Build Deck's chest with a card and its variants as one row
    # (build_deck_fold.c): the picks, the steps, the row's flag.
    add_executable(memories_build_deck_fold_test tests/pc/build_deck_fold_test.c src/pc/cards/build_deck_fold.c)
    target_include_directories(memories_build_deck_fold_test PRIVATE src)
    target_compile_definitions(memories_build_deck_fold_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_build_deck_fold_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_build_deck_fold COMMAND memories_build_deck_fold_test)
    # A card's foil finish (card_foil.c): the quads it draws over a card.
    add_executable(memories_card_foil_test tests/pc/card_foil_test.c src/pc/cards/card_foil.c)
    target_include_directories(memories_card_foil_test PRIVATE src)
    target_compile_definitions(memories_card_foil_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_card_foil_test PRIVATE m)
    if(NOT MSVC)
        target_compile_options(memories_card_foil_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_card_foil COMMAND memories_card_foil_test)
    # Custom monster types (API 15, cards.c's "card_types"):
    # a retail type renamed, the whole 24-255 bank, a retail card converted
    # to and from a custom monster type, a name collision, two mods
    # redefining one id, and a name the game has no letters for.
    add_executable(memories_card_types_test tests/pc/card_types_test.c src/pc/guest/state_io.c src/pc/cards/fusion_table.c src/pc/cards/card_art_cache.c tests/pc/battle_models_stub.c tests/pc/attribute_icons_stub.c tests/pc/fields_texture_pack_stub.c src/pc/cards/stars.c src/pc/cards/attributes.c src/pc/cards/fields.c ${MOD_TEST_SOURCES}
                   src/pc/cards/monster_effects.c tests/pc/effect_groups_stub.c)
    target_link_libraries(memories_card_types_test PRIVATE Threads::Threads)
    target_include_directories(memories_card_types_test PRIVATE src)
    target_compile_definitions(memories_card_types_test PRIVATE MEMORIES_PC)
    target_link_libraries(memories_card_types_test PRIVATE m Threads::Threads PNG::PNG)
    if(NOT MSVC)
        target_compile_options(memories_card_types_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pc_card_types_rename COMMAND memories_card_types_test rename)
    add_test(NAME pc_card_types_range COMMAND memories_card_types_test range)
    add_test(NAME pc_card_types_magic_to_monster COMMAND memories_card_types_test magic-to-monster)
    add_test(NAME pc_card_types_monster_to_trap COMMAND memories_card_types_test monster-to-trap)
    add_test(NAME pc_card_types_collision COMMAND memories_card_types_test collision)
    add_test(NAME pc_card_types_multi_mod COMMAND memories_card_types_test multi-mod)
    add_test(NAME pc_card_types_bad_glyphs COMMAND memories_card_types_test bad-glyphs)
    # Custom monster type icons (type_icons.c): a successful load's slot
    # math, a missing/corrupt PNG's throttled retry, a lost HD
    # registration's diagnostic, and the mark/cell round trip the duel's and
    # the card view's drawing use to find a type's icon.
    add_executable(memories_type_icons_test tests/pc/type_icons_test.c)
    target_include_directories(memories_type_icons_test PRIVATE src)
    target_compile_definitions(memories_type_icons_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_type_icons_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_type_icons COMMAND memories_type_icons_test)
    add_executable(memories_free_duel_progress_test tests/pc/free_duel_progress_test.c src/pc/platform/loading.c src/pc/cards/fusion_table.c tests/pc/duelists_stubs.c tests/pc/fields_texture_pack_stub.c src/pc/cards/fields.c src/pc/mods/json.c src/pc/cards/disc_pools.c)
    target_include_directories(memories_free_duel_progress_test PRIVATE src)
    target_compile_definitions(memories_free_duel_progress_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_free_duel_progress_test PRIVATE -Wall -Wextra -Wpedantic -Werror ${MEMORIES_GAME_HEADER_WARNINGS})
    endif()
    add_test(NAME pc_free_duel_progress COMMAND memories_free_duel_progress_test)
    # View > Free Duel progress's font off the real WA_MRG.MRG (skipped without it).
    add_executable(memories_font_art_test tests/pc/font_art_test.c src/pc/cards/font_art.c src/pc/cards/disc_art.c)
    target_include_directories(memories_font_art_test PRIVATE src)
    target_compile_definitions(memories_font_art_test PRIVATE MEMORIES_PC
        MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_font_art_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_font_art COMMAND memories_font_art_test)
    set_tests_properties(pc_font_art PROPERTIES SKIP_RETURN_CODE 77)
    # The replay strip's art, the campaign's text box, off the real WA_MRG.MRG and SLUS_014.11 (skipped without them;
    # MEMORIES_BOX_ART_GAME_DIR names another folder than game/).
    add_executable(memories_box_art_test tests/pc/box_art_test.c src/pc/cards/box_art.c src/pc/cards/disc_art.c)
    target_include_directories(memories_box_art_test PRIVATE src)
    target_compile_definitions(memories_box_art_test PRIVATE MEMORIES_PC
        MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_box_art_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_box_art COMMAND memories_box_art_test)
    set_tests_properties(pc_box_art PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(memories_card_drops_test tests/pc/card_drops_test.c src/pc/platform/loading.c src/pc/cards/tables.c src/pc/cards/fusion_table.c tests/pc/duelists_stubs.c tests/pc/fields_texture_pack_stub.c src/pc/cards/fields.c src/pc/mods/json.c)
    target_include_directories(memories_card_drops_test PRIVATE src)
    target_compile_definitions(memories_card_drops_test PRIVATE MEMORIES_PC)
    # The game's headers (drops.c's save and reward layouts) are 32-bit.
    if(NOT WIN32)
        target_compile_options(memories_card_drops_test PRIVATE -m32)
        target_link_options(memories_card_drops_test PRIVATE -m32)
    else()
        target_compile_options(memories_card_drops_test PRIVATE -mno-ms-bitfields)
    endif()
    add_test(NAME pc_card_drops COMMAND memories_card_drops_test)
    # A win's starchips past the results row's eight (src/pc/cards/starchip_prize.c):
    # the results record's layout is 32-bit.
    add_executable(memories_starchip_prize_test tests/pc/starchip_prize_test.c)
    target_include_directories(memories_starchip_prize_test PRIVATE src)
    target_compile_definitions(memories_starchip_prize_test PRIVATE MEMORIES_PC)
    if(NOT WIN32)
        target_compile_options(memories_starchip_prize_test PRIVATE -m32)
        target_link_options(memories_starchip_prize_test PRIVATE -m32)
    else()
        target_compile_options(memories_starchip_prize_test PRIVATE -mno-ms-bitfields)
    endif()
    add_test(NAME pc_starchip_prize COMMAND memories_starchip_prize_test)
    # The decks a mod offers a new game (src/pc/cards/starter.c). It reads
    # manifests and its own records only, with none of the game's 32-bit
    # layouts, so this one builds at the host's own width.
    add_executable(memories_starter_deck_test tests/pc/starter_deck_test.c src/pc/mods/json.c)
    target_include_directories(memories_starter_deck_test PRIVATE src)
    target_compile_definitions(memories_starter_deck_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_starter_deck_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_starter_deck COMMAND memories_starter_deck_test)
    # The mods' "title" key as read (src/pc/platform/title_config.c): manifests
    # only, none of the game's layouts, so at the host's own width too.
    add_executable(memories_title_config_test tests/pc/title_config_test.c src/pc/mods/json.c)
    target_include_directories(memories_title_config_test PRIVATE src)
    target_compile_definitions(memories_title_config_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_title_config_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_title_config COMMAND memories_title_config_test)
    # A duelist's bust (src/pc/free_duel/busts.c): "bust" as read, and the
    # records it is made into read back as the game reads a character's
    # parts bank, on the test's own pictures.
    add_executable(memories_busts_test tests/pc/busts_test.c src/pc/platform/loading.c src/pc/mods/json.c)
    target_include_directories(memories_busts_test PRIVATE src)
    target_compile_definitions(memories_busts_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_busts_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_busts_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_busts_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_busts COMMAND memories_busts_test)
    # The mods' "tower" key and a save's progress in it
    # (src/pc/tower/tower_config.c): manifests and numbers only.
    add_executable(memories_tower_test tests/pc/tower_test.c src/pc/mods/json.c)
    target_include_directories(memories_tower_test PRIVATE src)
    target_compile_definitions(memories_tower_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_tower_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_tower_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_tower_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_tower COMMAND memories_tower_test)
    # What the game asks of the tower (src/pc/tower/tower.c): its unlock,
    # the floor's rules only in its own duel, the duelists' conditions, and
    # the progress beside the save, with the game's bytes as variables.
    add_executable(memories_tower_game_test tests/pc/tower_game_test.c src/pc/tower/tower.c
        src/pc/tower/tower_config.c src/pc/mods/json.c)
    target_include_directories(memories_tower_game_test PRIVATE src)
    target_compile_definitions(memories_tower_game_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_tower_game_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_tower_game_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_tower_game_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_tower_game COMMAND memories_tower_game_test)
    # The mods' "ui" key as read (src/pc/platform/ui_config.c): manifests only,
    # so at the host's own width too.
    add_executable(memories_ui_config_test tests/pc/ui_config_test.c src/pc/mods/json.c)
    target_include_directories(memories_ui_config_test PRIVATE src)
    target_compile_definitions(memories_ui_config_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_ui_config_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_ui_config COMMAND memories_ui_config_test)
    # The mods' "card_layout" key as read (src/pc/cards/card_layout.c):
    # manifests only, none of the game's own rendering.
    add_executable(memories_card_layout_test tests/pc/card_layout_test.c src/pc/mods/json.c)
    target_include_directories(memories_card_layout_test PRIVATE src)
    target_compile_definitions(memories_card_layout_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_card_layout_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_card_layout COMMAND memories_card_layout_test)
    # The mods' "palette_ramps" key (src/pc/mods/palette_ramps.c), VRAM
    # uploads caught.
    add_executable(memories_palette_ramps_test tests/pc/palette_ramps_test.c src/pc/mods/json.c)
    target_include_directories(memories_palette_ramps_test PRIVATE src)
    target_compile_definitions(memories_palette_ramps_test PRIVATE MEMORIES_PC)
    if(NOT MSVC)
        target_compile_options(memories_palette_ramps_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_palette_ramps COMMAND memories_palette_ramps_test)
    # Card packs (src/pc/cards/packs.c): the reader, the dealer and the
    # golden deals the FM Editor's Simulate is held to (packs_golden.txt).
    add_executable(memories_packs_test tests/pc/packs_test.c src/pc/mods/json.c)
    target_include_directories(memories_packs_test PRIVATE src)
    target_compile_definitions(memories_packs_test PRIVATE MEMORIES_PC PACKS_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/pc")
    if(NOT MSVC)
        target_compile_options(memories_packs_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_packs COMMAND memories_packs_test)
    add_executable(memories_text_listing_test tests/pc/text_listing_test.c src/pc/text/listing.c src/pc/text/utf8.c)
    target_include_directories(memories_text_listing_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_text_listing_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_text_listing COMMAND memories_text_listing_test)
    # The duel results screens' names (View > Opponent's name for COM) when a
    # translation has result strings of its own: translation.c is included,
    # with the rest stubbed.
    add_executable(memories_results_names_test tests/pc/results_names_test.c src/pc/text/listing.c
                   src/pc/text/utf8.c)
    target_include_directories(memories_results_names_test PRIVATE src)
    target_compile_definitions(memories_results_names_test PRIVATE MEMORIES_PC)
    if(NOT WIN32)
        target_compile_options(memories_results_names_test PRIVATE -m32)
        target_link_options(memories_results_names_test PRIVATE -m32)
    else()
        target_compile_options(memories_results_names_test PRIVATE -mno-ms-bitfields)
    endif()
    if(MEMORIES_SANITIZERS)
        target_compile_options(memories_results_names_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(memories_results_names_test PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME pc_results_names COMMAND memories_results_names_test)
    add_executable(memories_menu_cut_test tests/pc/menu_cut_test.c src/pc/text/menu_cut.c)
    target_include_directories(memories_menu_cut_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_menu_cut_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_menu_cut COMMAND memories_menu_cut_test)
    add_executable(memories_number_width_test tests/pc/number_width_test.c src/pc/text/number_width.c)
    target_include_directories(memories_number_width_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_number_width_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_number_width COMMAND memories_number_width_test)
    add_executable(memories_pal_text_test tests/pc/pal_text_test.c src/pc/text/pal_text.c)
    target_include_directories(memories_pal_text_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_pal_text_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_pal_text COMMAND memories_pal_text_test)
    # The European narrow letters' serifs; also on the US font's own i and l
    # when game/DATA/WA_MRG.MRG is there.
    add_executable(memories_serif_test tests/pc/serif_test.c src/pc/text/serif.c)
    target_include_directories(memories_serif_test PRIVATE src)
    target_compile_definitions(memories_serif_test PRIVATE MEMORIES_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(memories_serif_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_serif COMMAND memories_serif_test)
    # Import mod... (src/pc/mods/import.c) inflates with zlib.
    find_package(ZLIB REQUIRED)
    add_executable(memories_mods_window_test tests/pc/mods_window_test.c src/pc/platform/mods_window.c
        src/pc/mods/import.c src/pc/mods/hd_pack.c src/pc/mods/import_job.c src/pc/platform/update.c ${MOD_TEST_SOURCES})
    target_link_libraries(memories_mods_window_test PRIVATE m Threads::Threads ZLIB::ZLIB PNG::PNG)
    target_include_directories(memories_mods_window_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_mods_window_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_mods_window COMMAND memories_mods_window_test)
    # Mods folder...: the run where MEMORIES_MODS_DIR is not set.
    add_test(NAME pc_mods_window_folder COMMAND memories_mods_window_test folder)
    # The same with no code mod loader (MEMORIES_NO_CODE_MODS, which no game
    # build sets now): what an import says about a code mod there.
    add_executable(memories_mods_window_no_code_test tests/pc/mods_window_test.c src/pc/platform/mods_window.c
        src/pc/mods/import.c src/pc/mods/hd_pack.c src/pc/mods/import_job.c src/pc/platform/update.c ${MOD_TEST_SOURCES})
    target_compile_definitions(memories_mods_window_no_code_test PRIVATE MEMORIES_NO_CODE_MODS)
    target_link_libraries(memories_mods_window_no_code_test PRIVATE m Threads::Threads ZLIB::ZLIB PNG::PNG)
    target_include_directories(memories_mods_window_no_code_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_mods_window_no_code_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_mods_window_no_code COMMAND memories_mods_window_no_code_test)
    # The Modpack form's text fields (src/pc/platform/text_edit.h): UTF-8
    # cursor moves, paste, selection and wrapped hit testing.
    add_executable(memories_text_edit_test tests/pc/text_edit_test.c)
    target_include_directories(memories_text_edit_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_text_edit_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_text_edit COMMAND memories_text_edit_test)
    # Audio replacement: WAV/Ogg decoding, resampling, the "audio" manifest
    # object and the mixer side. stb_vorbis is upstream's file, built as is.
    add_executable(memories_audio_replace_test tests/pc/audio_replace_test.c src/pc/audio/replace.c
        src/pc/audio/vorbis.c src/pc/mods/json.c src/pc/platform/paths.c)
    target_include_directories(memories_audio_replace_test PRIVATE src)
    target_compile_definitions(memories_audio_replace_test PRIVATE
        AUDIO_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/pc/audio_fixtures")
    target_link_libraries(memories_audio_replace_test PRIVATE m)
    if(NOT MSVC)
        target_compile_options(memories_audio_replace_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_audio_replace COMMAND memories_audio_replace_test)
    # The mixer against a golden stream, with a save state's round trip
    # (tests/pc/spu_mix_test.c). The digests are the same on every compiler
    # and width, so Linux also runs it as an i386 program (the 32-bit game's).
    # spu.c naps in Spu_Hold (nanosleep: POSIX, and winpthreads on Windows).
    # -fwrapv as every game build compiles it (build_game32.py, guest_build.py):
    # the master volume's product wraps there when two dozen loud voices
    # overflow it, and the digests hold that.
    set(memories_spu_mix_tests memories_spu_mix_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND memories_spu_mix_tests memories_spu_mix_m32_test)
    endif()
    foreach(target IN LISTS memories_spu_mix_tests)
        add_executable(${target} tests/pc/spu_mix_test.c src/pc/audio/spu.c src/pc/audio/spu_reverb.c)
        target_include_directories(${target} PRIVATE src)
        target_compile_definitions(${target} PRIVATE _POSIX_C_SOURCE=200809L)
        if(NOT MSVC)
            target_compile_options(${target} PRIVATE -O2 -fwrapv -Wall -Wextra -Wpedantic -Werror)
        endif()
        if(target STREQUAL "memories_spu_mix_m32_test")
            target_compile_options(${target} PRIVATE -m32)
            target_link_options(${target} PRIVATE -m32)
        else()
            find_package(Threads REQUIRED)
            target_link_libraries(${target} PRIVATE Threads::Threads)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endforeach()
    add_test(NAME pc_spu_mix COMMAND memories_spu_mix_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME pc_spu_mix_m32 COMMAND memories_spu_mix_m32_test)
    endif()
    # The stepped mixer's FIFO to a device (src/pc/audio/fifo.h): the game's
    # side of the sound is the same however the device drains it.
    add_executable(memories_audio_fifo_test tests/pc/audio_fifo_test.c src/pc/audio/spu.c src/pc/audio/spu_reverb.c)
    target_include_directories(memories_audio_fifo_test PRIVATE src)
    target_compile_definitions(memories_audio_fifo_test PRIVATE _POSIX_C_SOURCE=200809L)
    if(NOT MSVC)
        target_compile_options(memories_audio_fifo_test PRIVATE -O2 -fwrapv -Wall -Wextra -Wpedantic -Werror)
    endif()
    find_package(Threads REQUIRED)
    target_link_libraries(memories_audio_fifo_test PRIVATE Threads::Threads)
    add_test(NAME pc_audio_fifo COMMAND memories_audio_fifo_test)
    # The HUD's audio underruns: late device callbacks (src/pc/audio/late_callback.h).
    add_executable(memories_audio_late_test tests/pc/audio_late_test.c)
    target_include_directories(memories_audio_late_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_audio_late_test PRIVATE -O2 -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_audio_late COMMAND memories_audio_late_test)
    add_executable(memories_controls_test tests/pc/controls_test.c src/pc/platform/controls.c)
    target_include_directories(memories_controls_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_controls_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_controls COMMAND memories_controls_test)
    find_package(PNG REQUIRED)
    find_package(Threads REQUIRED)
    # The controls runtime holds the game clock (pc/compat/signal.h) and reads
    # the monotonic clock; on Windows the first is platform/win32.c's, which a
    # unit test cannot link, and the second comes from the threads library.
    set(memories_platform_support "")
    if(WIN32)
        set(memories_platform_support tests/pc/win32_support.c)
    endif()
    # The audio replacement blocks the game clock while it swaps clips and
    # naps while the mixer finishes one: the same two needs.
    target_sources(memories_audio_replace_test PRIVATE ${memories_platform_support})
    target_sources(memories_disc_test PRIVATE ${memories_platform_support})
    target_link_libraries(memories_audio_replace_test PRIVATE Threads::Threads)
    # The software SPU's master volume with two dozen loud voices
    # (tests/pc/spu_master_test.c). -fwrapv as every game build compiles it
    # (build_game32.py, guest_build.py), so the old 32-bit product wraps the
    # same way everywhere and the test fails on it. Linux also runs it as an
    # i386 program, the 32-bit game's width. spu.c naps in Spu_Hold
    # (nanosleep: POSIX, and winpthreads on Windows).
    set(memories_spu_master_tests memories_spu_master_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND memories_spu_master_tests memories_spu_master_m32_test)
    endif()
    foreach(target IN LISTS memories_spu_master_tests)
        add_executable(${target} tests/pc/spu_master_test.c src/pc/audio/spu.c src/pc/audio/spu_reverb.c)
        target_include_directories(${target} PRIVATE src)
        target_compile_definitions(${target} PRIVATE _POSIX_C_SOURCE=200809L)
        if(NOT MSVC)
            target_compile_options(${target} PRIVATE -O2 -fwrapv -Wall -Wextra -Wpedantic -Werror)
        endif()
        if(target STREQUAL "memories_spu_master_m32_test")
            target_compile_options(${target} PRIVATE -m32)
            target_link_options(${target} PRIVATE -m32)
        else()
            target_link_libraries(${target} PRIVATE Threads::Threads)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endforeach()
    add_test(NAME pc_spu_master COMMAND memories_spu_master_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME pc_spu_master_m32 COMMAND memories_spu_master_m32_test)
    endif()
    # The reverb (tests/pc/spu_reverb_test.c): the presets against psx-spx's
    # tables, golden impulse responses, and LIBSPU and the mixer driving it,
    # chunked, saved and loaded, off and muted. The same digests on every
    # compiler and width, so Linux runs the i386 twin too; -fwrapv as the
    # game builds. pc_spu_reverb_exe compares the presets with the retail
    # exe's on the disc (MEMORIES_DISC; skipped without one), apart so the
    # rest never skips. The psyq header's comments are Shift-JIS.
    set(memories_spu_reverb_tests memories_spu_reverb_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND memories_spu_reverb_tests memories_spu_reverb_m32_test)
    endif()
    foreach(target IN LISTS memories_spu_reverb_tests)
        add_executable(${target} tests/pc/spu_reverb_test.c src/pc/audio/spu.c src/pc/audio/spu_reverb.c
            src/pc/sdk/libspu.c src/pc/guest/sha256.c)
        target_include_directories(${target} PRIVATE src)
        target_compile_definitions(${target} PRIVATE _POSIX_C_SOURCE=200809L)
        if(NOT MSVC)
            target_compile_options(${target} PRIVATE -O2 -fwrapv -Wall -Wextra -Wpedantic -Werror -Wno-invalid-utf8)
        endif()
        if(target STREQUAL "memories_spu_reverb_m32_test")
            target_compile_options(${target} PRIVATE -m32)
            target_link_options(${target} PRIVATE -m32)
        else()
            target_link_libraries(${target} PRIVATE Threads::Threads)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endforeach()
    add_test(NAME pc_spu_reverb COMMAND memories_spu_reverb_test)
    add_test(NAME pc_spu_reverb_exe COMMAND memories_spu_reverb_test exe)
    set_tests_properties(pc_spu_reverb_exe PROPERTIES SKIP_RETURN_CODE 77)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME pc_spu_reverb_m32 COMMAND memories_spu_reverb_m32_test)
    endif()
    # controls_evdev_test.c drives the /dev/input reader, which is Linux only.
    set(memories_controls_parts config runtime window)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND memories_controls_parts evdev)
    endif()
    foreach(part IN LISTS memories_controls_parts)
        add_executable(memories_controls_${part}_test tests/pc/controls_${part}_test.c
            src/pc/platform/controls.c src/pc/platform/controls_config.c src/pc/platform/controls_runtime.c
            src/pc/platform/paths.c ${memories_platform_support})
        target_include_directories(memories_controls_${part}_test PRIVATE src)
        target_link_libraries(memories_controls_${part}_test PRIVATE Threads::Threads)
        if(part STREQUAL "window")
            target_sources(memories_controls_${part}_test PRIVATE src/pc/platform/controls_art.c)
            target_link_libraries(memories_controls_${part}_test PRIVATE PNG::PNG)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_controls_${part}_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        add_test(NAME pc_controls_${part} COMMAND memories_controls_${part}_test)
    endforeach()
    # Texture pack manifests: the entries a mod's settings switch on and off.
    add_executable(memories_texture_pack_test tests/pc/texture_pack_test.c src/pc/render/texture_pack.c
        src/pc/mods/json.c src/pc/platform/paths.c ${memories_platform_support})
    target_compile_definitions(memories_texture_pack_test PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(memories_texture_pack_test PRIVATE memories_pc_core PNG::PNG Threads::Threads)
    if(NOT MSVC)
        target_compile_options(memories_texture_pack_test PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME pc_texture_pack COMMAND memories_texture_pack_test)
    # The card frames' bank pictures (card_layout_art.c) against the real texture pack:
    # the card-viewer back per style, and pictures read again after a mod change.
    add_executable(memories_card_layout_art_test tests/pc/card_layout_art_test.c src/pc/render/texture_pack.c
        src/pc/mods/json.c src/pc/platform/paths.c ${memories_platform_support})
    target_compile_definitions(memories_card_layout_art_test PRIVATE _POSIX_C_SOURCE=200809L)
    target_include_directories(memories_card_layout_art_test PRIVATE src)
    target_link_libraries(memories_card_layout_art_test PRIVATE memories_pc_core PNG::PNG Threads::Threads)
    if(NOT MSVC)
        # -Wno-comment: card_layout_art.c writes "*w/*h" inside a comment.
        target_compile_options(memories_card_layout_art_test PRIVATE -Wall -Wextra -Wno-comment -Werror)
    endif()
    add_test(NAME pc_card_layout_art COMMAND memories_card_layout_art_test)
    # A mod's .zip into the mods folder (src/pc/mods/import.c, the Android
    # Mods panel's Import): layouts, what counts as code, Replace, and the
    # .zip files refused before anything is written.
    add_executable(memories_mod_import_test tests/pc/mod_import_test.c src/pc/mods/import.c src/pc/mods/json.c
        src/pc/platform/paths.c)
    target_include_directories(memories_mod_import_test PRIVATE src)
    target_link_libraries(memories_mod_import_test PRIVATE ZLIB::ZLIB)
    if(NOT MSVC)
        target_compile_options(memories_mod_import_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_mod_import COMMAND memories_mod_import_test)
    # A recording's .yfmreplay packed on a thread of its own (src/pc/debug/replay_file.c,
    # notes/replays.md "Packing"): whole and at once, nothing left on a failure, the folder
    # not touched while it runs, several at once, bounded waits.
    find_package(Threads REQUIRED)
    add_executable(memories_replay_pack_test tests/pc/replay_pack_test.c src/pc/debug/replay_file.c src/pc/debug/replay_folders.c
        src/pc/mods/import.c
        src/pc/mods/json.c src/pc/platform/paths.c)
    target_include_directories(memories_replay_pack_test PRIVATE src tests/pc)
    target_link_libraries(memories_replay_pack_test PRIVATE ZLIB::ZLIB Threads::Threads)
    if(NOT MSVC)
        target_compile_options(memories_replay_pack_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_replay_pack COMMAND memories_replay_pack_test)
    # A pack under way when the process ends in exit(), in a process of its own and cold.
    add_test(NAME pc_replay_pack_exit COMMAND memories_replay_pack_test exit)
    set_tests_properties(pc_replay_pack_exit PROPERTIES TIMEOUT 60)
    # Android's replays in the app's folder (src/pc/debug/replay_list.c, notes/replays.md "Android"): My replays'
    # list (never a file being packed), replays/received/'s sweep, a received name, and a from-here start that cannot
    # load here (another system, another REGIONS_FORMAT) refused before the restart.
    add_executable(memories_replay_list_test tests/pc/replay_list_test.c src/pc/debug/replay_list.c
        src/pc/debug/replay_file.c src/pc/debug/replay_folders.c src/pc/mods/import.c src/pc/mods/json.c
        src/pc/platform/paths.c)
    target_include_directories(memories_replay_list_test PRIVATE src tests/pc)
    target_compile_definitions(memories_replay_list_test PRIVATE MEMORIES_REPLAY_LIST_TEST)
    target_link_libraries(memories_replay_list_test PRIVATE ZLIB::ZLIB Threads::Threads)
    if(NOT MSVC)
        target_compile_options(memories_replay_list_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_replay_list COMMAND memories_replay_list_test)
    # What a mod may take, and the list of those refused (src/pc/mods/mod_budget.c).
    add_executable(memories_mod_budget_test tests/pc/mod_budget_test.c src/pc/mods/mod_budget.c)
    target_include_directories(memories_mod_budget_test PRIVATE src)
    if(WIN32)
        target_sources(memories_mod_budget_test PRIVATE src/pc/compat/fs.c)
    endif()
    add_test(NAME pc_mod_budget COMMAND memories_mod_budget_test)
    # The models drawn for mods: who holds which (src/pc/models/model_handles.c)...
    add_executable(memories_model_handles_test tests/pc/model_handles_test.c src/pc/models/model_handles.c)
    target_include_directories(memories_model_handles_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_model_handles_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_model_handles COMMAND memories_model_handles_test)
    # ...and the service itself (model_service.c) over stand-ins of the game's functions, with packets and arenas at
    # the console's addresses: a 32-bit program, on Linux, where they are always free.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(memories_model_service_test tests/pc/model_service_test.c src/pc/models/model_handles.c
            src/pc/render/packets.c src/pc/mod_packets.c src/pc/compat/pgxp_edges.c)
        target_include_directories(memories_model_service_test PRIVATE src)
        target_compile_definitions(memories_model_service_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_model_service_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_model_service_test PRIVATE -m32 -g)
        target_link_options(memories_model_service_test PRIVATE -m32)
        add_test(NAME pc_model_service COMMAND memories_model_service_test)
        set_tests_properties(pc_model_service PROPERTIES SKIP_RETURN_CODE 77)
        # The models the GPU draws (src/pc/render/gpu_model.c): what a pose stands for against the game's own polygon
        # drivers and the software GPU, over records made up of every kind.
        add_executable(memories_gpu_model_test tests/pc/gpu_model_test.c src/pc/render/gpu_model.c
            src/pc/render/soft_gpu.c src/pc/compat/gte.c src/pc/compat/pgxp.c src/pc/compat/pgxp_edges.c
            src/pc/overrides/model_polygon_drivers.c)
        target_include_directories(memories_gpu_model_test PRIVATE src)
        target_compile_definitions(memories_gpu_model_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_gpu_model_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_gpu_model_test PRIVATE -m32 -g -O1 -fno-pie)
        target_link_options(memories_gpu_model_test PRIVATE -m32 -no-pie -Wl,--unresolved-symbols=ignore-in-object-files)
        add_test(NAME pc_gpu_model COMMAND memories_gpu_model_test)
        set_tests_properties(pc_gpu_model PROPERTIES SKIP_RETURN_CODE 77)
        # The same for the game's fog drivers, the map's and the duel's board's, as a pose of slot 2's model.
        add_executable(memories_gpu_fog_test tests/pc/gpu_fog_test.c src/pc/render/gpu_model.c
            src/pc/render/soft_gpu.c src/pc/compat/gte.c src/pc/compat/pgxp.c src/pc/compat/pgxp_edges.c
            src/pc/overrides/model_polygon_drivers.c)
        target_include_directories(memories_gpu_fog_test PRIVATE src)
        memories_link_game_units(memories_gpu_fog_test src/game/sorted_entry_render.c)
        target_compile_definitions(memories_gpu_fog_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_gpu_fog_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_gpu_fog_test PRIVATE -m32 -g -O1 -fno-pie)
        target_link_options(memories_gpu_fog_test PRIVATE -m32 -no-pie -Wl,--wrap=realloc -Wl,--wrap=free)
        add_test(NAME pc_gpu_fog COMMAND memories_gpu_fog_test)
        set_tests_properties(pc_gpu_fog PROPERTIES SKIP_RETURN_CODE 77)
        # What the game's fog drivers leave out for the picture (Model_FogLeftOut), against the drivers themselves.
        add_executable(memories_fog_edges_test tests/pc/fog_edges_test.c src/pc/compat/gte.c
            src/pc/compat/pgxp.c src/pc/compat/pgxp_edges.c src/pc/overrides/model_polygon_drivers.c)
        target_include_directories(memories_fog_edges_test PRIVATE src)
        memories_link_game_units(memories_fog_edges_test src/game/sorted_entry_render.c)
        target_compile_definitions(memories_fog_edges_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_fog_edges_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_fog_edges_test PRIVATE -m32 -g -fno-pie)
        target_link_options(memories_fog_edges_test PRIVATE -m32 -no-pie)
        add_test(NAME pc_fog_edges COMMAND memories_fog_edges_test)
        set_tests_properties(pc_fog_edges PROPERTIES SKIP_RETURN_CODE 77)
        # The big card's quads whole in the picture (src/pc/render/whole_quad.c), cut by the port's own DivideFT4.
        add_executable(memories_whole_quad_test tests/pc/whole_quad_test.c src/pc/render/whole_quad.c src/pc/render/packets.c src/pc/memory.c
            src/pc/mod_packets.c src/pc/render/soft_gpu.c src/pc/sdk/libgte.c src/pc/compat/gte.c src/pc/compat/pgxp.c
            src/pc/compat/pgxp_edges.c)
        target_include_directories(memories_whole_quad_test PRIVATE src)
        target_compile_definitions(memories_whole_quad_test PRIVATE MEMORIES_PC _LANGUAGE_C LANGUAGE_C)
        set_target_properties(memories_whole_quad_test PROPERTIES C_EXTENSIONS ON)
        target_compile_options(memories_whole_quad_test PRIVATE -m32 -g -O1 -fno-pie)
        target_link_options(memories_whole_quad_test PRIVATE -m32 -no-pie -Wl,--unresolved-symbols=ignore-in-object-files)
        target_link_libraries(memories_whole_quad_test PRIVATE m)
        add_test(NAME pc_whole_quad COMMAND memories_whole_quad_test)
        set_tests_properties(pc_whole_quad PROPERTIES SKIP_RETURN_CODE 77)
        # A mod's own scenes (src/pc/render/gpu_scene.c): the markers in a frame's tables.
        add_executable(memories_gpu_scene_test tests/pc/gpu_scene_test.c src/pc/render/gpu_scene.c)
        target_include_directories(memories_gpu_scene_test PRIVATE src)
        target_compile_options(memories_gpu_scene_test PRIVATE -m32 -g -Wall -Wextra -Werror)
        target_link_options(memories_gpu_scene_test PRIVATE -m32)
        target_link_libraries(memories_gpu_scene_test PRIVATE m)
        add_test(NAME pc_gpu_scene COMMAND memories_gpu_scene_test)
        # A monster of a mod's own, a .glb with bones and clips, over the body of a battle model (src/pc/models/skins.c).
        add_executable(memories_skins_test tests/pc/skins_test.c src/pc/models/skins.c src/pc/models/glb.c src/pc/render/gpu_scene.c)
        target_include_directories(memories_skins_test PRIVATE src ${PNG_INCLUDE_DIRS})
        target_compile_options(memories_skins_test PRIVATE -m32 -g -Wall -Wextra -Werror)
        target_link_options(memories_skins_test PRIVATE -m32)
        target_link_libraries(memories_skins_test PRIVATE m)
        set_target_properties(memories_skins_test PROPERTIES C_EXTENSIONS ON)
        add_test(NAME pc_skins COMMAND memories_skins_test)
    endif()
    # The cards' art records, made when asked (src/pc/cards/card_art_cache.c).
    if(NOT WIN32)
        add_executable(memories_card_art_cache_test tests/pc/card_art_cache_test.c src/pc/cards/card_art_cache.c)
        target_include_directories(memories_card_art_cache_test PRIVATE src)
        target_link_libraries(memories_card_art_cache_test PRIVATE Threads::Threads)
        add_test(NAME pc_card_art_cache COMMAND memories_card_art_cache_test)
        set_tests_properties(pc_card_art_cache PROPERTIES TIMEOUT 600)
    endif()
    # The fusions mods add (src/pc/cards/fusion_table.c, built into the test), against a plain list.
    add_executable(memories_fusion_table_test tests/pc/fusion_table_test.c)
    target_include_directories(memories_fusion_table_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_fusion_table_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_fusion_table COMMAND memories_fusion_table_test)
    # Where the translated game's token arena puts an allocation
    # (src/pc/guest/translated_runtime.c), which needs 64-bit host pointers.
    # A search that looks at every region again after each step does not
    # finish in the time limit.
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_executable(memories_translated_arena_test tests/pc/translated_arena_test.c
            src/pc/guest/translated_runtime.c src/pc/guest/translated_alloc.c src/pc/memory.c)
        target_include_directories(memories_translated_arena_test PRIVATE src)
        target_compile_definitions(memories_translated_arena_test PRIVATE _DEFAULT_SOURCE)
        if(NOT MSVC)
            target_compile_options(memories_translated_arena_test PRIVATE -O2 -Wall -Wextra -Wpedantic -Werror)
        endif()
        add_test(NAME pc_translated_arena COMMAND memories_translated_arena_test)
        # yfm.game's pointers in the translated game: the script's side built as there, over the arena.
        add_executable(memories_lua_address_test tests/pc/lua_address_test.c ${MEMORIES_LUA_LIBRARY}
            src/pc/mods/lua_runtime.c src/pc/mods/lua_sandbox.c src/pc/mods/lua_library.c src/pc/mods/lua_yfm.c
            src/pc/mods/lua_game.c src/pc/mods/lua_model.c src/pc/mods/json.c src/pc/platform/paths.c
            src/pc/guest/translated_runtime.c src/pc/memory.c)
        target_include_directories(memories_lua_address_test PRIVATE src)
        target_compile_definitions(memories_lua_address_test PRIVATE _DEFAULT_SOURCE MEMORIES_TRANSLATED)
        target_link_libraries(memories_lua_address_test PRIVATE m Threads::Threads)
        if(WIN32)
            target_link_libraries(memories_lua_address_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_lua_address_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        add_test(NAME pc_lua_address COMMAND memories_lua_address_test)
        # The thread kept off the guest heap in builds with the test hooks: it stops
        # there, and a later thread with the same pthread_t does not.
        add_executable(memories_translated_forbid_test tests/pc/translated_forbid_test.c
            src/pc/guest/translated_runtime.c src/pc/guest/translated_alloc.c src/pc/memory.c)
        target_include_directories(memories_translated_forbid_test PRIVATE src)
        target_compile_definitions(memories_translated_forbid_test PRIVATE _DEFAULT_SOURCE MEMORIES_TEST_HOOKS)
        target_link_libraries(memories_translated_forbid_test PRIVATE Threads::Threads)
        add_test(NAME pc_translated_forbid COMMAND memories_translated_forbid_test)
        add_executable(memories_saved_text_test tests/pc/saved_text_test.c
            src/pc/guest/translated_runtime.c src/pc/guest/translated_alloc.c src/pc/memory.c)
        target_include_directories(memories_saved_text_test PRIVATE src)
        target_compile_definitions(memories_saved_text_test PRIVATE _DEFAULT_SOURCE)
        add_test(NAME pc_saved_text COMMAND memories_saved_text_test)
        set_tests_properties(pc_translated_arena PROPERTIES TIMEOUT 60)
        # A code mod's variables keep their tokens from one process to the next
        # whatever the heap held when it loaded, and a start state loads
        # (issue #567): Save, Prepare, Apply, payloads. mmap: not on Windows.
        if(NOT WIN32)
            add_executable(memories_state_mod_globals_test tests/pc/state_mod_globals_test.c
                src/pc/guest/translated_state_memory.c src/pc/guest/translated_state_symbols.c
                src/pc/guest/translated_runtime.c src/pc/guest/state_io.c src/pc/memory.c)
            target_include_directories(memories_state_mod_globals_test PRIVATE src)
            target_compile_definitions(memories_state_mod_globals_test PRIVATE _DEFAULT_SOURCE)
            target_compile_options(memories_state_mod_globals_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
            find_package(Threads REQUIRED)
            target_link_libraries(memories_state_mod_globals_test PRIVATE Threads::Threads)
            add_test(NAME pc_state_mod_globals COMMAND memories_state_mod_globals_test)
            # A start state from another process frees no block only a static
            # holds, once those blocks are on the host heap (issue #573).
            add_executable(memories_state_host_heap_test tests/pc/state_host_heap_test.c
                src/pc/guest/translated_state_memory.c src/pc/guest/translated_state_symbols.c
                src/pc/guest/translated_runtime.c src/pc/guest/state_io.c src/pc/memory.c)
            target_include_directories(memories_state_host_heap_test PRIVATE src)
            target_compile_definitions(memories_state_host_heap_test PRIVATE _DEFAULT_SOURCE)
            target_compile_options(memories_state_host_heap_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
            target_link_libraries(memories_state_host_heap_test PRIVATE Threads::Threads)
            add_test(NAME pc_state_host_heap COMMAND memories_state_host_heap_test)
            # The mods' overlay after a load: the list of what the window's canvas
            # shows is on the guest heap, the canvas is not.
            set(STATE_OVERLAY_SOURCES ${MOD_TEST_SOURCES})
            list(REMOVE_ITEM STATE_OVERLAY_SOURCES src/pc/mods/mods.c)
            add_executable(memories_state_overlay_test tests/pc/state_overlay_test.c tests/pc/state_overlay_mods.c
                ${STATE_OVERLAY_SOURCES}
                src/pc/guest/translated_state_memory.c src/pc/guest/translated_state_symbols.c
                src/pc/guest/translated_runtime.c src/pc/guest/translated_alloc.c src/pc/guest/state_io.c src/pc/memory.c)
            target_include_directories(memories_state_overlay_test PRIVATE src)
            target_compile_options(memories_state_overlay_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
            target_link_libraries(memories_state_overlay_test PRIVATE m Threads::Threads PNG::PNG)
            add_test(NAME pc_state_overlay COMMAND memories_state_overlay_test)
            # The region table itself, and the mods' packet area, which is
            # never in it (src/pc/mod_packets.c, built into the test).
            add_executable(memories_state_native_memory_test tests/pc/state_native_memory_test.c
                src/pc/guest/translated_state_memory.c src/pc/guest/translated_state_symbols.c
                src/pc/guest/translated_runtime.c src/pc/guest/state_io.c src/pc/memory.c)
            target_include_directories(memories_state_native_memory_test PRIVATE src)
            target_compile_definitions(memories_state_native_memory_test PRIVATE _DEFAULT_SOURCE)
            target_compile_options(memories_state_native_memory_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
            target_link_libraries(memories_state_native_memory_test PRIVATE Threads::Threads)
            add_test(NAME pc_state_native_memory COMMAND memories_state_native_memory_test)
        endif()
        # The registry from several threads, as Import and the picture reader
        # use it beside the game: this file natively, with no game around it.
        find_package(Threads REQUIRED)
        target_link_libraries(memories_translated_arena_test PRIVATE Threads::Threads)
        add_executable(memories_translated_race_test tests/pc/translated_race_test.c
            src/pc/guest/translated_runtime.c src/pc/guest/translated_alloc.c src/pc/memory.c)
        target_include_directories(memories_translated_race_test PRIVATE src)
        target_compile_definitions(memories_translated_race_test PRIVATE _DEFAULT_SOURCE)
        target_link_libraries(memories_translated_race_test PRIVATE Threads::Threads)
        if(NOT MSVC)
            target_compile_options(memories_translated_race_test PRIVATE -O2)
        endif()
        add_test(NAME pc_translated_race COMMAND memories_translated_race_test)
        set_tests_properties(pc_translated_race PROPERTIES TIMEOUT 120)
        # And from a signal handler on the very thread that is changing it.
        if(NOT WIN32)
            add_executable(memories_translated_signal_test tests/pc/translated_signal_test.c
                src/pc/guest/translated_alloc.c src/pc/memory.c)
            target_include_directories(memories_translated_signal_test PRIVATE src)
            target_compile_definitions(memories_translated_signal_test PRIVATE _DEFAULT_SOURCE)
            target_link_libraries(memories_translated_signal_test PRIVATE Threads::Threads)
            if(NOT MSVC)
                target_compile_options(memories_translated_signal_test PRIVATE -O2)
            endif()
            add_test(NAME pc_translated_signal COMMAND memories_translated_signal_test)
            set_tests_properties(pc_translated_signal PROPERTIES TIMEOUT 60)
        endif()
    endif()
    # What Cards_Named finds through its tables (src/pc/cards/name_index.inc),
    # against going down the names.
    add_executable(memories_name_index_test tests/pc/name_index_test.c)
    target_include_directories(memories_name_index_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_name_index_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_name_index COMMAND memories_name_index_test)
    # Card title plates (src/pc/cards/art.c), set from a name in the serif
    # face as a translated card's is: where FreeType is at hand (beside
    # libpng, as in the Windows dependencies), and skipped (77) on a system
    # without the face.
    get_filename_component(memories_png_lib_dir "${PNG_LIBRARY}" DIRECTORY)
    find_path(MEMORIES_FREETYPE_INCLUDE ft2build.h PATH_SUFFIXES freetype2 HINTS "${PNG_PNG_INCLUDE_DIR}")
    find_library(MEMORIES_FREETYPE_LIBRARY freetype HINTS "${memories_png_lib_dir}")
    set(memories_plate_fonts "")
    if(NOT WIN32)
        find_library(MEMORIES_FONTCONFIG_LIBRARY fontconfig)
        set(memories_plate_fonts ${MEMORIES_FONTCONFIG_LIBRARY})
    endif()
    if(MEMORIES_FREETYPE_INCLUDE AND MEMORIES_FREETYPE_LIBRARY AND (WIN32 OR MEMORIES_FONTCONFIG_LIBRARY))
        add_executable(memories_card_plate_test tests/pc/card_plate_test.c src/pc/cards/art.c)
        target_include_directories(memories_card_plate_test PRIVATE src ${MEMORIES_FREETYPE_INCLUDE})
        target_link_libraries(memories_card_plate_test PRIVATE ${MEMORIES_FREETYPE_LIBRARY} ${memories_plate_fonts}
            PNG::PNG)
        if(WIN32)
            target_link_libraries(memories_card_plate_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_card_plate_test PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME pc_card_plate COMMAND memories_card_plate_test)
        set_tests_properties(pc_card_plate PROPERTIES SKIP_RETURN_CODE 77)
        # The records art.c makes of a PNG, byte for byte (card picture,
        # thumbnail, field cutout, portrait) against hashes held.
        add_executable(memories_card_art_test tests/pc/card_art_test.c src/pc/cards/art.c)
        target_include_directories(memories_card_art_test PRIVATE src ${MEMORIES_FREETYPE_INCLUDE})
        target_link_libraries(memories_card_art_test PRIVATE ${MEMORIES_FREETYPE_LIBRARY} ${memories_plate_fonts}
            PNG::PNG)
        if(WIN32)
            target_link_libraries(memories_card_art_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_card_art_test PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME pc_card_art COMMAND memories_card_art_test "${CMAKE_CURRENT_BINARY_DIR}/card-art-test")
        # A modder's picture copied into a mod (picture_import.c, over the real art.c): its folder made, the
        # source read once, the checks, the first free name, and nothing left behind on a failure.
        add_executable(memories_picture_import_test tests/pc/picture_import_test.c src/pc/cards/picture_import.c
            src/pc/cards/art.c src/pc/platform/paths.c)
        target_include_directories(memories_picture_import_test PRIVATE src ${MEMORIES_FREETYPE_INCLUDE})
        target_compile_definitions(memories_picture_import_test PRIVATE _POSIX_C_SOURCE=200809L)
        target_link_libraries(memories_picture_import_test PRIVATE ${MEMORIES_FREETYPE_LIBRARY} ${memories_plate_fonts}
            PNG::PNG)
        if(WIN32)
            target_link_libraries(memories_picture_import_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_picture_import_test PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME pc_picture_import COMMAND memories_picture_import_test
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        # What a duelist's bust costs the start (busts.c Busts_Make with the
        # real art.c): the biggest bust and a typical one, drawn at runtime.
        add_executable(memories_busts_make_test tests/pc/busts_make_test.c src/pc/platform/loading.c src/pc/cards/art.c src/pc/mods/json.c)
        target_include_directories(memories_busts_make_test PRIVATE src ${MEMORIES_FREETYPE_INCLUDE})
        target_compile_definitions(memories_busts_make_test PRIVATE MEMORIES_PC)
        target_link_libraries(memories_busts_make_test PRIVATE ${MEMORIES_FREETYPE_LIBRARY} ${memories_plate_fonts}
            PNG::PNG)
        if(WIN32)
            target_link_libraries(memories_busts_make_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_busts_make_test PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME pc_busts_make COMMAND memories_busts_make_test "${CMAKE_CURRENT_BINARY_DIR}/busts-make-test")
    endif()
    # The update check's version order and release choice
    # (src/pc/platform/update.h, notes/updates.md); no network. The program's
    # name has no "update" in it: Windows takes a 32-bit program without a
    # manifest named so for an installer and asks to elevate it.
    add_executable(memories_release_check_test tests/pc/update_test.c src/pc/platform/update.c src/pc/mods/json.c)
    target_include_directories(memories_release_check_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_release_check_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_update COMMAND memories_release_check_test)
    add_executable(memories_log_test tests/pc/log_test.c src/pc/debug/log.c)
    target_include_directories(memories_log_test PRIVATE src)
    target_link_libraries(memories_log_test PRIVATE Threads::Threads)
    if(NOT MSVC)
        target_compile_options(memories_log_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_log COMMAND memories_log_test)
    # Runs after every test (the fixture at the end of this file) and removes
    # the scratch folders a test could not: killed, or holding a file open.
    add_executable(memories_scratch_sweep_test tests/pc/scratch_sweep_test.c)
    target_include_directories(memories_scratch_sweep_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_scratch_sweep_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_scratch_sweep COMMAND memories_scratch_sweep_test)
    set_tests_properties(pc_scratch_sweep PROPERTIES FIXTURES_CLEANUP memories_scratch)
    # What the sweep removes and keeps, links (junctions) included.
    add_executable(memories_scratch_rules_test tests/pc/scratch_rules_test.c)
    target_include_directories(memories_scratch_rules_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(memories_scratch_rules_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME pc_scratch_rules COMMAND memories_scratch_rules_test)

    # Shared guest helpers also run on fixed 32-bit and native 64-bit hosts.
    add_executable(memories_state_requests_test tests/pc/state_requests_test.c src/pc/guest/state_requests.c)
    add_executable(memories_image_loader_test tests/pc/image_loader_test.c src/pc/guest/image_loader.c)
    add_executable(memories_function_map_test tests/pc/function_map_test.c)
    add_executable(memories_ot_chain_test tests/pc/ot_chain_test.c)
    foreach(helper state_requests image_loader function_map ot_chain)
        target_include_directories(memories_${helper}_test PRIVATE src tests/pc)
        if(WIN32)
            target_link_libraries(memories_${helper}_test PRIVATE memories_pc_fs)
        endif()
        if(NOT MSVC)
            target_compile_options(memories_${helper}_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        if(MEMORIES_SANITIZERS)
            target_compile_options(memories_${helper}_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(memories_${helper}_test PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME pc_${helper} COMMAND memories_${helper}_test)
    endforeach()

    # The tests state every expectation with assert(). A Release configuration
    # defines NDEBUG, which would leave them running and checking nothing;
    # the Windows CI job builds Release, so this is what makes it a test run.
    get_property(memories_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS memories_test_targets)
        if(target MATCHES "_test$")
            if(WIN32)
                target_link_libraries(${target} PRIVATE memories_pc_fs)
            endif()
            if(MSVC)
                target_compile_options(${target} PRIVATE /UNDEBUG)
            else()
                target_compile_options(${target} PRIVATE -UNDEBUG)
            endif()
            # A 32-bit test would otherwise load whichever libwinpthread-1.dll
            # PATH offers first, often a 64-bit one (0xc000007b); the game
            # executable links it statically for the same reason.
            if(MINGW)
                target_link_options(${target} PRIVATE -static)
            endif()
        endif()
    endforeach()
endif()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    if(WIN32)
        set(memories_default_game_target windows)
    else()
        set(memories_default_game_target linux)
    endif()
    set(MEMORIES_GAME_TARGET "${memories_default_game_target}" CACHE STRING "Game target: linux, windows, windows-x64 or macos")
    set_property(CACHE MEMORIES_GAME_TARGET PROPERTY STRINGS linux windows windows-x64 macos)
    add_custom_target(pc_game
        COMMAND "${Python3_EXECUTABLE}" tools/pc/build.py --target "${MEMORIES_GAME_TARGET}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        USES_TERMINAL
        COMMENT "Build the native ${MEMORIES_GAME_TARGET} game")
    add_custom_target(pc_audit
        COMMAND "${Python3_EXECUTABLE}" tools/pc/audit.py
            --output "${CMAKE_BINARY_DIR}/port-audit.json"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Inventory native-port blockers and SDK references")
    # The code mod loader runs in a 32-bit process, so it is built and run by
    # its own script (gcc -m32 here; smoke.py --windows runs the Windows half).
    if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME pc_mods_lifecycle
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_mods_lifecycle.py --target linux
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        add_test(NAME pc_object_loader
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_object_loader.py --target linux
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    # The mod object cache (tools/pc/build_mod.py): what goes into a key, and
    # a header edited while a mod builds. Needs the mod compiler (clang and
    # lld, or gcc -m32).
    if(BUILD_TESTING)
        add_test(NAME pc_mod_cache
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_mod_cache.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The functions of the game that draw frames, which a script cannot call inside one, are those of the game's C.
        add_test(NAME pc_script_frames
            COMMAND "${Python3_EXECUTABLE}" tools/pc/script_functions.py --frames --check
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # What build_mod.py says when the 64-bit targets cannot be built, and
        # the llvm-mingw it points to (no compiler needed).
        add_test(NAME pc_build_mod_toolchain
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_build_mod_toolchain.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # A C mod turned into a script (tools/pc/mod_to_lua.py): pieces of C run natively and as
        # what they became, in the game's script runtime. Needs a clang; skipped without one.
        add_test(NAME pc_mod_to_lua
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_mod_to_lua.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_mod_to_lua PROPERTIES SKIP_RETURN_CODE 77)
        # Every function the SDK's C library declares is lent to a mod of the
        # translated game (Android, macOS), not only to the Windows ones.
        add_test(NAME pc_mod_libc_lent
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_mod_libc_lent.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The released SDKs' header paths the SDK still has (tools/pc/sdk_headers.py,
        # config/pc/sdk_header_aliases.txt): a compatibility header each, and none dropped.
        add_test(NAME pc_sdk_headers
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_sdk_headers.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The SDK's one-click build (tools/pc/sdk): the pins the launchers carry,
        # the embeddable Python's sys.path, and both launchers run on a fake SDK with
        # archives made in the test (nothing downloaded, no compiler started).
        add_test(NAME pc_sdk_launchers
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_sdk_launchers.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The guest pass an SDK ships (tools/pc/build_sdk_guest_ir.py): its
        # pin, the check of an LLVM archive, and package.py's use of it
        # (synthetic archives, nothing downloaded, no compiler started).
        add_test(NAME pc_build_sdk_guest_ir
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_build_sdk_guest_ir.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # check_mod_abi.py unpacks only the release packages whose sha256
        # mod_compat.txt pins (synthetic packages, nothing downloaded).
        add_test(NAME pc_mod_compat_fetch
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_mod_compat_fetch.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    # The FM Editor (tools/pc/fm_editor), on synthetic game files: one case
    # per test file (pc_fm_editor_gui for test_gui.py, ...), as the whole
    # suite outgrew CTest's 1500 s. Most open Tk windows, some take the focus:
    # one at a time, other tests beside them. test_gui.py, a window built for
    # nearly every one of its 96 tests, took 540 s with the machine half busy
    # and passed 1500 s with it full, so it has a limit of its own.
    if(BUILD_TESTING)
        file(GLOB fm_editor_tests CONFIGURE_DEPENDS
            "${CMAKE_SOURCE_DIR}/tools/pc/fm_editor/tests/test_*.py")
        foreach(test_file IN LISTS fm_editor_tests)
            get_filename_component(test_name "${test_file}" NAME_WE)
            string(REGEX REPLACE "^test_" "" test_name "${test_name}")
            get_filename_component(test_file "${test_file}" NAME)
            add_test(NAME pc_fm_editor_${test_name}
                COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s tools/pc/fm_editor/tests
                    -t tools/pc -p "${test_file}"
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
            set_tests_properties(pc_fm_editor_${test_name} PROPERTIES RESOURCE_LOCK fm_editor_tk)
            if(test_name STREQUAL "gui")
                set_tests_properties(pc_fm_editor_gui PROPERTIES TIMEOUT 3600)
            endif()
        endforeach()
        # replay.py's check on made-up recordings (notes/agent-control.md).
        add_test(NAME pc_replay_check
            COMMAND "${Python3_EXECUTABLE}" tests/pc/replay_check_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The player's replays against the game (notes/replays.md): from boot,
        # started and stopped at run time, played with a scratch copy of the
        # saves, and a C line refused. Needs the game and MEMORIES_DISC;
        # skipped without them, as on CI.
        add_test(NAME pc_player_replay
            COMMAND "${Python3_EXECUTABLE}" tests/pc/player_replay_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_player_replay PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 2700)
        # The checkpoints a player's replay takes in play and the seek that uses them (notes/replays.md, "Jumping in a
        # replay"): the control, the budget, the control channel's `checkpoints` and `seek`. Needs the game and MEMORIES_DISC.
        add_test(NAME pc_replay_seek
            COMMAND "${Python3_EXECUTABLE}" tests/pc/replay_seek_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_replay_seek PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 7200)
        # The replay remote (notes/replays.md, "Jumping in a replay"): MEMORIES_REPLAY_REMOTE_AT's presses land where they
        # should and the play matches its recording after them, the restart with and without a client, a press never lost,
        # the refusals told once. Needs the game and MEMORIES_DISC.
        add_test(NAME pc_replay_remote
            COMMAND "${Python3_EXECUTABLE}" tests/pc/replay_remote_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_replay_remote PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 3600)
        # A state loaded with 3D Monsters and Hand Camera on goes on as the game that saved it, VBlank by VBlank
        # (notes/replays.md, "Jumping in a replay", D5), and so does a script that loads a model in its reset(). Needs
        # the game and MEMORIES_DISC.
        add_test(NAME pc_mod_jumps
            COMMAND "${Python3_EXECUTABLE}" tests/pc/mod_jumps_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_mod_jumps PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1800)
        # The attack that 3D Monsters plays is that of the card's star, as in
        # the game's own 3D battle. Needs the game and MEMORIES_DISC.
        add_test(NAME pc_lua_monster_stars
            COMMAND "${Python3_EXECUTABLE}" tests/pc/lua_monster_stars_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_lua_monster_stars PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1800)
        # A mod in C (examples/mods/quiet-sounds) built for the game, loaded and called by it. Needs the game and MEMORIES_DISC.
        add_test(NAME pc_c_mod
            COMMAND "${Python3_EXECUTABLE}" tests/pc/c_mod_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_c_mod PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
        # A control client is answered while the game is paused: info, step 0, peek
        # and quit; the rest waits (notes/agent-control.md). Needs the game and
        # MEMORIES_DISC; skipped without them, as on CI.
        add_test(NAME pc_control_paused
            COMMAND "${Python3_EXECUTABLE}" tests/pc/control_paused_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_control_paused PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
        # yfm_control.py's replies against a made-up game: slow, closed, hung
        # (notes/agent-control.md).
        add_test(NAME pc_control_client
            COMMAND "${Python3_EXECUTABLE}" tests/pc/control_client_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_control_client PROPERTIES TIMEOUT 60)
        # config/pc/model_span_words.csv covers every native row's span words,
        # and each row's digest is the C the tree has (no compiler needed);
        # with clang as the check compiler also the analysis of a few rows
        # and of made-up modules (tools/pc/model_span_words.py).
        add_test(NAME pc_model_span_words
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_model_span_words.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # The model-migration tool in an SDK, without a disc: an SDK written
        # as a build writes it, moved outside the checkout, and `model_gate.py
        # mod-check` run from it (tools/pc/model_sdk.py, model_layout.py).
        add_test(NAME pc_model_sdk
            COMMAND "${Python3_EXECUTABLE}" tools/pc/test_model_sdk.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(pc_model_sdk PROPERTIES TIMEOUT 1800)
        # model_oracle.py's comparison and coverage on made-up games
        # (notes/pc-build.md, "MIPS-only effects").
        add_test(NAME pc_model_oracle_check
            COMMAND "${Python3_EXECUTABLE}" tests/pc/model_oracle_test.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # model_gate.py mod-migrate's classifier (tools/pc/model_migrate.py)
        # says what the game's says of the disc's modules, changed here
        # (MEMORIES_DISC; skipped without it).
        if(TARGET memories_model_module_class_test)
            add_test(NAME pc_model_migrate_class
                COMMAND "${Python3_EXECUTABLE}" tools/pc/test_model_migrate.py --only class
                        --classifier "$<TARGET_FILE:memories_model_module_class_test>"
                        --out "${CMAKE_CURRENT_BINARY_DIR}/model-migrate-class"
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
            set_tests_properties(pc_model_migrate_class PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        # Native units that name files reach compat/fs.h (notes/pc-build.md).
        add_test(NAME pc_utf8_paths
            COMMAND "${Python3_EXECUTABLE}" tools/pc/check_utf8_paths.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        # And so do the readers outside it (the same notes, "Settling").
        add_test(NAME pc_vram_readers
            COMMAND "${Python3_EXECUTABLE}" tools/pc/check_vram_readers.py
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
endif()

if(MEMORIES_PSYZ_ROOT)
    find_package(Git REQUIRED)
    file(READ "${CMAKE_SOURCE_DIR}/config/pc/dependencies.json" pc_dependencies)
    string(JSON psyz_revision GET "${pc_dependencies}" psyz revision)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${MEMORIES_PSYZ_ROOT}" rev-parse HEAD
        OUTPUT_VARIABLE psyz_actual OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE psyz_git_result)
    if(NOT psyz_git_result EQUAL 0 OR NOT psyz_actual STREQUAL psyz_revision)
        message(FATAL_ERROR "PSY-Z must be checked out at ${psyz_revision}; see notes/pc-build.md")
    endif()
    if(NOT EXISTS "${MEMORIES_PSYZ_ROOT}/external/SDL/CMakeLists.txt")
        message(FATAL_ERROR "Initialize PSY-Z's external/SDL submodule; see notes/pc-build.md")
    endif()
    enable_language(CXX)
    # PSY-Z uses BSD type aliases and requires its own C dialect.
    set(CMAKE_C_EXTENSIONS ON)
    add_subdirectory("${MEMORIES_PSYZ_ROOT}/psyz" "${CMAKE_BINARY_DIR}/psyz" EXCLUDE_FROM_ALL)
    add_executable(memories_psyz_probe tests/pc/psyz_probe.c)
    target_link_libraries(memories_psyz_probe PRIVATE psyz)
    if(UNIX)
        target_link_libraries(memories_psyz_probe PRIVATE m)
    endif()
    if(BUILD_TESTING)
        add_test(NAME psyz_contract_probe COMMAND memories_psyz_probe)
    endif()
    add_library(memories_psyz_gpu STATIC src/pc/render/psyz_gpu.c)
    target_link_libraries(memories_psyz_gpu PUBLIC memories_pc_core psyz)
    if(WIN32)
        target_link_libraries(memories_psyz_gpu PUBLIC memories_pc_fs)
    endif()
    if(UNIX)
        target_link_libraries(memories_psyz_gpu PUBLIC m)
    endif()
    add_executable(memories_render_smoke tests/pc/render_smoke.c)
    target_link_libraries(memories_render_smoke PRIVATE memories_psyz_gpu)
    add_executable(memories-pc-preview tests/pc/render_smoke.c)
    target_compile_definitions(memories-pc-preview PRIVATE MEMORIES_PREVIEW=1)
    target_link_libraries(memories-pc-preview PRIVATE memories_psyz_gpu)
    install(TARGETS memories-pc-preview RUNTIME DESTINATION .)
    # Requires a working graphics driver; core/contract tests remain headless.
    option(MEMORIES_RENDER_TESTS "Register the graphics-driver-dependent smoke test" OFF)
    if(BUILD_TESTING AND MEMORIES_RENDER_TESTS)
        add_test(NAME pc_render COMMAND memories_render_smoke)
    endif()
endif()

if(BUILD_TESTING)
    # Units that hand the game host blocks call Memories_LowAlloc/LowFree
    # (src/pc/guest/low_memory.h): real functions in a 64-bit clang build,
    # malloc and free elsewhere, where low_memory.c compiles to nothing.
    foreach(target memories_duelists_test memories_stars_test memories_cards_stars_test memories_cards_order_test
                   memories_cards_refresh_test memories_cards_identity_test memories_card_notes_test memories_card_types_test)
        if(TARGET ${target})
            target_sources(${target} PRIVATE src/pc/guest/low_memory.c)
        endif()
    endforeach()
    # Mods with no picture: none of their models has a skin (src/pc/models/skins.h).
    foreach(target memories_cards_order_test memories_cards_refresh_test memories_cards_stars_test memories_card_types_test
                   memories_card_variants_test memories_disc_test memories_lua_model_test memories_lua_mods_test memories_modpack_test
                   memories_mods_folder_test memories_mods_manager_test memories_mods_map_live_test memories_mods_refused_test
                   memories_mods_on_for_test memories_mods_replay_test memories_mods_signature_test memories_mods_test memories_mods_window_no_code_test
                   memories_mods_window_test memories_state_overlay_test)
        if(TARGET ${target})
            target_sources(${target} PRIVATE tests/pc/skins_none.c)
            target_include_directories(${target} PRIVATE src)
        endif()
    endforeach()
endif()

# Every test leaves the scratch sweep to run after it (tests/pc/scratch.h).
if(BUILD_TESTING)
    get_property(memories_all_tests DIRECTORY PROPERTY TESTS)
    list(REMOVE_ITEM memories_all_tests pc_scratch_sweep)
    foreach(test IN LISTS memories_all_tests)
        set_property(TEST ${test} APPEND PROPERTY FIXTURES_REQUIRED memories_scratch)
    endforeach()
endif()
