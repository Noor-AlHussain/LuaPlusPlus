# benchmarks/CMakeLists.txt
#
# Only configured when -DLUAPP_BUILD_BENCHMARKS=ON. Builds a tiny C
# harness that shells out to the just-built `lua++` binary and times a
# handful of representative workloads. The actual pass/fail regression
# gate lives in check_regression.sh (used by CI and runnable locally),
# not here — this target just makes `make bench` convenient.

add_executable(luapp_bench bench_main.c)
target_link_libraries(luapp_bench PRIVATE m)

# luapp_bench needs to know where the lua++ binary it should drive
# lives; pass it the build-tree location at compile time.
target_compile_definitions(luapp_bench PRIVATE
    LUAPP_BENCH_BINARY="$<TARGET_FILE:lua++>"
)
add_dependencies(luapp_bench lua++)
