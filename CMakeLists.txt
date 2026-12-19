cmake_minimum_required(VERSION 3.10)
project(GenshinElementReaction LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)  # C++20：std::numbers 数学常量
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CORE_SOURCES
    src/core/World.cpp
)

set(GAMEPLAY_SOURCES
    src/gameplay/SpawnPreset.cpp
    src/gameplay/BulletPool.cpp
    src/gameplay/EnemyManager.cpp
    src/gameplay/BuffRegistry.cpp
    src/gameplay/LevelLoader.cpp
)

set(SYSTEM_SOURCES
    src/systems/MovementSystem.cpp
    src/systems/InputSystem.cpp
    src/systems/AttackCooldownSystem.cpp
    src/systems/LifetimeSystem.cpp
    src/systems/CollisionSystem.cpp
    src/systems/ElementReactionSystem.cpp
    src/systems/DamageSystem.cpp
    src/systems/HitResolveSystem.cpp
    src/systems/EnemyAISystem.cpp
    src/systems/LevelSystem.cpp
    src/systems/OutputSystem.cpp
    src/systems/PickupSystem.cpp
)

set(BINDING_SOURCES
    src/gameplay/wasm_api.cpp
)

set(ALL_SOURCES
    ${CORE_SOURCES}
    ${GAMEPLAY_SOURCES}
    ${SYSTEM_SOURCES}
    ${BINDING_SOURCES}
)

add_executable(game ${ALL_SOURCES})

target_include_directories(game PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

set_target_properties(game PROPERTIES
    SUFFIX ".js"
)

target_link_options(game PRIVATE
    "SHELL:-s WASM=1"
    "SHELL:-s MODULARIZE=1"
    "SHELL:-s EXPORT_NAME='GameModule'"
    "SHELL:-s EXPORTED_FUNCTIONS='[\"_wasm_init\",\"_wasm_update\",\"_wasm_set_input\",\"_wasm_get_render_data\",\"_wasm_get_render_count\",\"_wasm_get_health_data\",\"_wasm_get_health_count\",\"_wasm_get_damage_numbers\",\"_wasm_get_damage_number_count\",\"_wasm_get_wall_data\",\"_wasm_get_wall_count\",\"_wasm_get_hit_fx_data\",\"_wasm_get_hit_fx_count\",\"_wasm_get_boss_path_data\",\"_wasm_get_boss_path_count\",\"_wasm_get_costmap_data\",\"_wasm_spawn_enemy\",\"_wasm_remove_enemy\",\"_wasm_clear_enemies\",\"_wasm_get_alive_enemy_count\",\"_wasm_start_game\",\"_wasm_get_game_phase\",\"_wasm_get_score\",\"_wasm_get_level\",\"_wasm_get_player_hp_ratio\",\"_wasm_get_buff_choices\",\"_wasm_select_buff\",\"_wasm_get_active_buff_count\",\"_wasm_get_active_buff\",\"_wasm_get_buff_count\",\"_wasm_get_buff_name\",\"_wasm_get_buff_desc\",\"_wasm_reset\",\"_wasm_load_levels\",\"_wasm_get_world_size\",\"_malloc\",\"_free\"]'"
    "SHELL:-s EXPORTED_RUNTIME_METHODS='[\"ccall\",\"cwrap\",\"getValue\",\"HEAPF32\",\"HEAPU8\",\"HEAP32\"]'"
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    "SHELL:-s TOTAL_STACK=1048576"
    "SHELL:-s INITIAL_MEMORY=33554432"
    "SHELL:--no-entry"
)

add_custom_command(TARGET game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/dist
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE_DIR:game>/$<TARGET_FILE_BASE_NAME:game>.wasm
        ${CMAKE_SOURCE_DIR}/dist/game.wasm
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE_DIR:game>/$<TARGET_FILE_BASE_NAME:game>.js
        ${CMAKE_SOURCE_DIR}/dist/game.js
    COMMENT "Copying WASM artifacts to dist/"
)