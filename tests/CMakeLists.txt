# tests/CMakeLists.txt
#
# Three layers of tests, registered with CTest so `ctest` / `make test`
# runs everything (plus module-system checks and an opt-in sanitizer
# sweep, registered at the bottom of this file):
#
#   unit/        — C unit tests for lexer/parser/emitters (one binary
#                  per area, built directly against the library targets)
#   integration/ — end-to-end .lpp scripts executed by the real lua++
#                  binary; pass/fail comes from the script's own exit
#                  code (embedded test blocks use assert()-style checks)
#   golden/      — input.lpp -> expected .lua pairs, diffed against
#                  `lua++ emit` output to catch codegen regressions

# ─── Unit tests (C) ────────────────────────────────────────────────
file(GLOB UNIT_TEST_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/unit/test_*.c)
# test_framework.c is the shared harness (no main), not a test of its own
list(FILTER UNIT_TEST_SOURCES EXCLUDE REGEX "/test_framework[.]c$")

foreach(test_src ${UNIT_TEST_SOURCES})
    get_filename_component(test_name ${test_src} NAME_WE)
    add_executable(${test_name} ${test_src} unit/test_framework.c)
    target_include_directories(${test_name} PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/unit
    )
    target_link_libraries(${test_name} PRIVATE luapp_frontend luapp_transpiler2 m)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

# ─── Integration tests (.lpp scripts run by lua++) ─────────────────
file(GLOB INTEGRATION_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/integration/*.lpp)

foreach(script ${INTEGRATION_SCRIPTS})
    get_filename_component(script_name ${script} NAME_WE)
    add_test(
        NAME integration_${script_name}
        COMMAND $<TARGET_FILE:lua++> ${script}
    )
    set_tests_properties(integration_${script_name} PROPERTIES TIMEOUT 10)
endforeach()

# Also run every standard library file as an integration smoke test —
# each one carries its own embedded assertions and exits non-zero on
# failure, which CTest picks up directly.
file(GLOB_RECURSE STDLIB_FILES ${CMAKE_SOURCE_DIR}/src/libraries/*.lpp)

foreach(lib ${STDLIB_FILES})
    file(RELATIVE_PATH lib_rel ${CMAKE_SOURCE_DIR}/src/libraries ${lib})
    string(REPLACE "/" "_" lib_test_name ${lib_rel})
    add_test(
        NAME stdlib_${lib_test_name}
        COMMAND $<TARGET_FILE:lua++> ${lib}
    )
    set_tests_properties(stdlib_${lib_test_name} PROPERTIES TIMEOUT 10)
endforeach()

# ─── Golden tests (codegen regression) ─────────────────────────────
add_test(
    NAME golden_tests
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/golden/run_golden.sh $<TARGET_FILE:lua++>
)

# ─── REPL checks (stateful REPL behavior: history, !N, :type, and
#     the Part 19 fix making top-level var/Class persist as globals
#     across separate REPL inputs) ──────────────────────────────────
add_test(
    NAME repl_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_repl_checks.sh $<TARGET_FILE:lua++>
)
set_tests_properties(repl_checks PROPERTIES TIMEOUT 30)

# ─── Interpreter unit tests (optional target) ──────────────────────
# Deliberately NOT under unit/test_*.c: the glob above links every
# match against luapp_frontend + luapp_transpiler2 only, and the
# tree-walk interpreter is an optional target (LUAPP_BUILD_LPPDB), so
# a test that needs it would fail to link when it is off.
if(TARGET luapp_interpreter)
    add_executable(test_interpreter
        unit/interpreter/test_interpreter.c unit/test_framework.c)
    target_include_directories(test_interpreter PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/unit
    )
    target_link_libraries(test_interpreter PRIVATE
        luapp_interpreter luapp_frontend m)
    add_test(NAME test_interpreter COMMAND test_interpreter)
endif()

# ─── Module system checks (import/require + src/depwalk.c) ─────────
# Real multi-file projects in temp dirs, run through the real lua++.
# Nothing else exercises the module system: no stdlib file imports
# anything.
add_test(
    NAME module_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_modules.sh $<TARGET_FILE:lua++>
)
set_tests_properties(module_checks PROPERTIES TIMEOUT 120)

# --- Byte-level input hardening (Part 25 / L0.0) ---------------------
# Hostile bytes through the real lua++: over-long literals, NUL bytes,
# BOMs, malformed `var`, lexer errors that used to be swallowed.
add_test(
    NAME bytelevel_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_bytelevel.sh $<TARGET_FILE:lua++>
)
set_tests_properties(bytelevel_checks PROPERTIES TIMEOUT 60)

# --- Diagnostics substrate (Part 25 checkpoint 2 / L0.1) -------------
# Span fidelity of every AST node over every real .lpp file (links the
# lexer/parser directly), and a mechanical proof from `nm -u` that the
# compile pipeline performs no I/O.
add_test(
    NAME span_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_spans.sh
)
set_tests_properties(span_checks PROPERTIES TIMEOUT 120)
add_test(
    NAME report_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_reporters.sh
)
set_tests_properties(report_checks PROPERTIES TIMEOUT 300)
add_test(
    NAME purity_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_purity.sh
)
set_tests_properties(purity_checks PROPERTIES TIMEOUT 120)

# --- The command line and lppdb (Part 25 checkpoint 4 / L0.3) --------
# lua++ takes commands now (run, eval, repl, emit, version, help) and no
# longer carries the interpreter; lppdb is its own binary. run_lppdb.sh
# builds the independent diag_dump oracle itself and holds `lppdb check`
# byte-identical to it, in all three formats.
add_test(
    NAME cli_checks
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_cli.sh $<TARGET_FILE:lua++>
)
set_tests_properties(cli_checks PROPERTIES TIMEOUT 120)
if(TARGET lppdb)
    add_test(
        NAME lppdb_checks
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_lppdb.sh $<TARGET_FILE:lppdb>
    )
    set_tests_properties(lppdb_checks PROPERTIES TIMEOUT 300)
endif()

# --- One version, in one place (Part 25 / consistency pass) -----------
# VERSION is the source; src/version.h is generated from it; the README badge,
# CMake and every banner and report must say the same number.
if(TARGET lppdb)
    add_test(
        NAME version_checks
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_versions.sh $<TARGET_FILE:lua++> $<TARGET_FILE:lppdb>
    )
    set_tests_properties(version_checks PROPERTIES TIMEOUT 120)
    # Does each documentation check go red when it should? (breaks a copy, expects a failure)
    add_test(
        NAME docs_selftest
        COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/docs/selftest.py $<TARGET_FILE:lua++> $<TARGET_FILE:lppdb>
    )
    # Slow on purpose (it runs the doc check on 24 broken copies; minutes on a phone): skip it with
    # `ctest -LE slow`.
    set_tests_properties(docs_selftest PROPERTIES TIMEOUT 1800 LABELS slow)
endif()

# --- The shipped examples work (Part 25 / consistency pass) -----------
# Every program in examples/: lppdb check is clean, lua++ run prints the
# expected output, and the interpreter agrees.
if(TARGET lppdb)
    add_test(
        NAME examples_checks
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_examples.sh $<TARGET_FILE:lua++> $<TARGET_FILE:lppdb>
    )
    set_tests_properties(examples_checks PROPERTIES TIMEOUT 120)
endif()

# --- The docs tell the truth (Part 25 / consistency pass) -------------
# Runs every lua++ / lppdb command and every lpp block that the README and
# docs/ show, and checks the flags, the repository name and the links.
if(TARGET lppdb)
    add_test(
        NAME docs_checks
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_docs.sh $<TARGET_FILE:lua++> $<TARGET_FILE:lppdb>
    )
    set_tests_properties(docs_checks PROPERTIES TIMEOUT 300)
endif()

# ─── Sanitizer sweep (opt-in) ──────────────────────────────────────
# Rebuilds lua++ and every unit binary with -fsanitize=address,undefined
# and runs all suites against them. This is the standing guard for the
# use-after-free class of bug (three were found in the parser in
# Part 22) -- plain builds can't see those. Opt-in because it needs the
# compiler's sanitizer runtime installed; a future CI job should turn
# it on:  cmake -DLUAPP_TEST_SANITIZERS=ON ...
option(LUAPP_TEST_SANITIZERS "Register the ASan+UBSan sweep as a ctest test" OFF)
if(LUAPP_TEST_SANITIZERS)
    add_test(
        NAME sanitizer_sweep
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_sanitizers.sh
    )
    set_tests_properties(sanitizer_sweep PROPERTIES
        TIMEOUT 600
        ENVIRONMENT "LUAJIT_DIR=${LUAJIT_DIR}")
endif()
