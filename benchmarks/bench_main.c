/*
** benchmarks/bench_main.c
**
** Drives the built lua++ binary against a fixed set of representative
** workloads and reports wall-clock time for each. This is a thin
** wrapper around popen()+lua++, not a microbenchmark framework —
** the interesting work happens inside LuaJIT, so all we need to
** measure here is end-to-end process time for a `lua++ eval '...'`
** invocation, which is also what a real user experiences.
**
** LUAPP_BENCH_BINARY is injected by CMake as the path to the build
** tree's lua++ executable (see benchmarks/CMakeLists.txt).
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef LUAPP_BENCH_BINARY
#define LUAPP_BENCH_BINARY "./build/lua++"
#endif

typedef struct {
    const char *name;
    const char *source;
} Workload;

static const Workload WORKLOADS[] = {
    {
        "loop_1m_sum",
        "var sum = 0\n"
        "FOR i = 1, 1000000 DO sum = sum + i END\n"
        "PRINT sum"
    },
    {
        "fibonacci_28",
        "func fib(n)\n"
        "  IF n < 2 THEN return n END\n"
        "  return fib(n-1) + fib(n-2)\n"
        "end\n"
        "PRINT fib(28)"
    },
    {
        "arraylist_100k_push_sum",
        "var al = ArrayList()\n"
        "FOR i = 1, 100000 DO al:push(i) END\n"
        "PRINT al:sum()"
    },
    {
        "class_instantiation_100k",
        "Class Vec2\n"
        "  var x = 0\n"
        "  var y = 0\n"
        "  func init(px, py) self.x = px; self.y = py end\n"
        "end\n"
        "var total = 0\n"
        "FOR i = 1, 100000 DO\n"
        "  var v = new Vec2(i, i)\n"
        "  total = total + v.x\n"
        "END\n"
        "PRINT total"
    },
};

#define N_WORKLOADS (int)(sizeof(WORKLOADS) / sizeof(WORKLOADS[0]))

static double run_once(const char *source) {
    char cmd[8192];
    snprintf(cmd, sizeof(cmd), "%s -e %c%s%c >/dev/null 2>&1",
             LUAPP_BENCH_BINARY, '\'', source, '\'');

    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    int rc = system(cmd);
    clock_gettime(CLOCK_MONOTONIC, &end);

    if (rc != 0) {
        fprintf(stderr, "warning: workload exited with code %d\n", rc);
    }

    double elapsed_ms = (end.tv_sec - start.tv_sec) * 1000.0 +
                        (end.tv_nsec - start.tv_nsec) / 1.0e6;
    return elapsed_ms;
}

int main(void) {
    printf("Lua++ benchmark suite — binary: %s\n", LUAPP_BENCH_BINARY);
    printf("%-32s %12s\n", "workload", "time (ms)");
    printf("%-32s %12s\n", "--------", "---------");

    for (int i = 0; i < N_WORKLOADS; i++) {
        double ms = run_once(WORKLOADS[i].source);
        printf("%-32s %12.2f\n", WORKLOADS[i].name, ms);
    }

    return 0;
}
