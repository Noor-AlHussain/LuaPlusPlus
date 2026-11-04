/*
** test_framework.h — a deliberately tiny xUnit-style harness.
**
** Why not pull in a third-party framework? Lua++'s unit tests only
** need three things: assertions with file/line context, a way to
** group them, and a non-zero exit code on failure (which is all
** CTest needs). Anything fancier is a dependency we don't need.
**
** Usage:
**
**   #include "test_framework.h"
**
**   TEST(lexer_tokenizes_numbers) {
**       Lexer *lx = lexer_new("42 3.14");
**       Token *t  = lexer_next(lx);
**       ASSERT_EQ_INT(t->type, TK_NUMBER);
**       ASSERT_STR_EQ(t->value, "42");
**   }
**
**   int main(void) {
**       RUN_TEST(lexer_tokenizes_numbers);
**       return TEST_REPORT();
**   }
*/
#ifndef LUAPP_TEST_FRAMEWORK_H
#define LUAPP_TEST_FRAMEWORK_H

#include <stdio.h>
#include <string.h>

extern int  tf_total;
extern int  tf_failed;
extern int  tf_current_failed;
extern const char *tf_current_name;

void tf_begin(const char *name);
void tf_end(void);
void tf_fail(const char *file, int line, const char *fmt, ...);

#define TEST(name) static void test_##name(void)

#define RUN_TEST(name) do {            \
    tf_begin(#name);                   \
    test_##name();                     \
    tf_end();                          \
} while (0)

/* NOTE: these assertion macros expand to `return;` on failure, so they
** can only be used directly inside a `void`-returning TEST(...) body
** (or a void helper). Helpers that need to return a value, like
** parse_one() in test_parser.c, should check parser_has_error()
** manually instead of using ASSERT_* before their return statement. */
#define ASSERT_TRUE(cond) do {                                          \
    if (!(cond)) {                                                      \
        tf_fail(__FILE__, __LINE__, "ASSERT_TRUE failed: %s", #cond);   \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))

#define ASSERT_EQ_INT(a, b) do {                                        \
    long long _a = (long long)(a), _b = (long long)(b);                 \
    if (_a != _b) {                                                     \
        tf_fail(__FILE__, __LINE__,                                     \
                "ASSERT_EQ_INT failed: %s (%lld) != %s (%lld)",         \
                #a, _a, #b, _b);                                        \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_STR_EQ(a, b) do {                                        \
    const char *_a = (a), *_b = (b);                                    \
    if (strcmp(_a, _b) != 0) {                                          \
        tf_fail(__FILE__, __LINE__,                                     \
                "ASSERT_STR_EQ failed: \"%s\" != \"%s\"", _a, _b);       \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_STR_CONTAINS(haystack, needle) do {                      \
    const char *_h = (haystack), *_n = (needle);                        \
    if (!strstr(_h, _n)) {                                              \
        tf_fail(__FILE__, __LINE__,                                     \
                "ASSERT_STR_CONTAINS failed: \"%s\" not found in \"%s\"",\
                _n, _h);                                                \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_NOT_NULL(ptr) do {                                       \
    if ((ptr) == NULL) {                                                \
        tf_fail(__FILE__, __LINE__, "ASSERT_NOT_NULL failed: %s", #ptr);\
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_NULL(ptr) do {                                           \
    if ((ptr) != NULL) {                                                \
        tf_fail(__FILE__, __LINE__, "ASSERT_NULL failed: %s", #ptr);    \
        return;                                                         \
    }                                                                   \
} while (0)

/** Call at the end of main(); prints a summary and returns the
 *  process exit code (0 on success, 1 if any test failed). */
int tf_report(void);
#define TEST_REPORT() tf_report()

#endif /* LUAPP_TEST_FRAMEWORK_H */
