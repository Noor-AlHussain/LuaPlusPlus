/*
** test_framework.c — implementation for the minimal unit test harness.
** See test_framework.h for usage.
*/
#include "test_framework.h"
#include <stdarg.h>
#include <stdlib.h>

int tf_total          = 0;
int tf_failed          = 0;
int tf_current_failed  = 0;
const char *tf_current_name = NULL;

void tf_begin(const char *name) {
    tf_current_name   = name;
    tf_current_failed = 0;
    tf_total++;
}

void tf_end(void) {
    if (tf_current_failed) {
        tf_failed++;
        printf("  [FAIL] %s\n", tf_current_name);
    } else {
        printf("  [ OK ] %s\n", tf_current_name);
    }
}

void tf_fail(const char *file, int line, const char *fmt, ...) {
    tf_current_failed = 1;
    fprintf(stderr, "    %s:%d: ", file, line);
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n");
}

int tf_report(void) {
    printf("\n──────────────────────────────\n");
    printf("  %d/%d tests passed\n", tf_total - tf_failed, tf_total);
    printf("──────────────────────────────\n");
    return tf_failed == 0 ? 0 : 1;
}
