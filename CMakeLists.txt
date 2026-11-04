cmake_minimum_required(VERSION 3.16)
project(LuaPlusPlus
    VERSION 0.1.0
    DESCRIPTION "A Very High Level, game-focused language that transpiles to clean Lua 5.1 and runs on LuaJIT."
    LANGUAGES C
)

# ─────────────────────────────────────────────────────────────────
# Options
# ─────────────────────────────────────────────────────────────────
option(LUAPP_BUILD_TESTS      "Build the test suite"               ON)
option(LUAPP_BUILD_BENCHMARKS "Build benchmark binaries"            OFF)
option(LUAPP_BUILD_LPPDB      "Build lppdb, the checker and debugger (carries the tree-walk interpreter)" ON)
option(LUAPP_ENABLE_LTO       "Enable link-time optimization in Release" ON)
option(LUAPP_STRICT_WARNINGS  "Treat warnings as errors"            OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ─────────────────────────────────────────────────────────────────
# Compiler flags
# ─────────────────────────────────────────────────────────────────
add_compile_options(
    -Wall -Wextra
    -Wno-unused-parameter
    $<$<CONFIG:Release>:-O2>
    $<$<CONFIG:Debug>:-g3>
    $<$<CONFIG:Debug>:-O0>
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
)
add_link_options(
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
)

if(LUAPP_STRICT_WARNINGS)
    add_compile_options(-Werror)
endif()

if(LUAPP_ENABLE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT LTO_OK)
    if(LTO_OK)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    endif()
endif()

# ─────────────────────────────────────────────────────────────────
# LuaJIT (prebuilt static lib shipped in-tree)
# ─────────────────────────────────────────────────────────────────
set(LUAJIT_DIR   ${CMAKE_SOURCE_DIR}/luajit/src)
set(LUAJIT_LIB   ${LUAJIT_DIR}/libluajit.a)

if(NOT EXISTS ${LUAJIT_LIB})
    message(FATAL_ERROR
        "LuaJIT static library not found at ${LUAJIT_LIB}.\n"
        "Run: cd luajit/src && make")
endif()

add_library(luajit_prebuilt STATIC IMPORTED)
set_target_properties(luajit_prebuilt PROPERTIES
    IMPORTED_LOCATION ${LUAJIT_LIB}
)

# ─────────────────────────────────────────────────────────────────
# Core compiler frontend (lexer + parser) — shared by everything
# ─────────────────────────────────────────────────────────────────
add_library(luapp_frontend STATIC
    src/diag/diag.c
    src/diag/diag_report.c
    src/lexer/lexer.c
    src/parser/parser.c
)
target_include_directories(luapp_frontend PUBLIC src)

# ─────────────────────────────────────────────────────────────────
# Transpiler2 — the production code generator
# ─────────────────────────────────────────────────────────────────
add_library(luapp_transpiler2 STATIC
    src/transpiler2/core/transpiler_core.c
    src/transpiler2/core/emit.c
    src/transpiler2/core/scope.c
    src/transpiler2/core/symbol_table.c
    src/transpiler2/emitters/emit_expr.c
    src/transpiler2/emitters/emit_stmt.c
    src/transpiler2/emitters/emit_class.c
    src/transpiler2/emitters/emit_func.c
    src/transpiler2/emitters/emit_module.c
    src/transpiler2/optimizer/optimizer.c
    src/transpiler2/codegen/codegen.c
    src/transpiler2/codegen/sourcemap.c
)
target_include_directories(luapp_transpiler2 PUBLIC
    src
    src/transpiler2
    ${LUAJIT_DIR}
)
target_link_libraries(luapp_transpiler2 PUBLIC luapp_frontend)

# ─────────────────────────────────────────────────────────────────
# Tree-walk interpreter: the test and debug oracle. It is part of lppdb,
# NOT of lua++ (Part 25 checkpoint 4).
# ─────────────────────────────────────────────────────────────────
if(LUAPP_BUILD_LPPDB)
    add_library(luapp_interpreter STATIC
        src/interpreter/interpreter.c
    )
    target_include_directories(luapp_interpreter PUBLIC src)
    target_link_libraries(luapp_interpreter PUBLIC luapp_frontend)
endif()

# ─────────────────────────────────────────────────────────────────
# Main CLI binary: lua++
# ─────────────────────────────────────────────────────────────────
# depwalk.c = import/require resolver; main_luajit.c calls it
add_executable(lua++ src/main_luajit.c src/depwalk.c)
target_include_directories(lua++ PRIVATE src ${LUAJIT_DIR})
target_link_libraries(lua++ PRIVATE
    luapp_transpiler2
    luapp_frontend
    luajit_prebuilt
    pthread
    m
    dl
)

# Debug-build symbol for source-map / verbose diagnostics
target_compile_definitions(lua++ PRIVATE
    $<$<CONFIG:Debug>:LUAPP_DEBUG=1>
)

# ─────────────────────────────────────────────────────────────────
# lppdb: the checker and debugger. Its own binary (decision 10): no VM, no
# LuaJIT. `lppdb check` reports diagnostics, `lppdb interp` runs the
# tree-walk interpreter that used to be reachable as `lua++ --interp`.
# ─────────────────────────────────────────────────────────────────
if(LUAPP_BUILD_LPPDB)
    add_executable(lppdb src/main_lppdb.c)
    target_include_directories(lppdb PRIVATE src)
    target_link_libraries(lppdb PRIVATE luapp_interpreter luapp_frontend m)
endif()

# ─────────────────────────────────────────────────────────────────
# Tests
# ─────────────────────────────────────────────────────────────────
if(LUAPP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ─────────────────────────────────────────────────────────────────
# Benchmarks
# ─────────────────────────────────────────────────────────────────
if(LUAPP_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

# ─────────────────────────────────────────────────────────────────
# Install rules
# ─────────────────────────────────────────────────────────────────
install(TARGETS lua++ RUNTIME DESTINATION bin)
if(LUAPP_BUILD_LPPDB)
    install(TARGETS lppdb RUNTIME DESTINATION bin)
endif()
install(DIRECTORY src/libraries/ DESTINATION share/luapp/libraries FILES_MATCHING PATTERN "*.lpp")

message(STATUS "")
message(STATUS "Lua++ ${PROJECT_VERSION} configured")
message(STATUS "  Build type      : ${CMAKE_BUILD_TYPE}")
message(STATUS "  Tests           : ${LUAPP_BUILD_TESTS}")
message(STATUS "  lppdb           : ${LUAPP_BUILD_LPPDB}")
message(STATUS "  LTO             : ${CMAKE_INTERPROCEDURAL_OPTIMIZATION}")
message(STATUS "")
