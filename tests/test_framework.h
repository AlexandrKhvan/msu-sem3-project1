#ifndef TEST_FRAMEWORK_H
#define TEST_FRAMEWORK_H

#include <stdio.h>
#include <stdbool.h>
#include <string.h>

extern int g_tests_run;
extern int g_tests_failed;

#define TEST_SUITE_START(name) \
    printf("=== Running Suite: %s ===\n", name)

#define TEST_SUITE_END() \
    printf("Summary: %d run, %d failed\n\n", g_tests_run, g_tests_failed)

#define RUN_TEST(test_func) \
    do { \
        printf("  [RUN]  %s\n", #test_func); \
        int failed_before = g_tests_failed; \
        g_tests_run++; \
        test_func(); \
        if (g_tests_failed == failed_before) { \
            printf("  [PASS] %s\n", #test_func); \
        } else { \
            printf("  [FAIL] %s\n", #test_func); \
        } \
    } while (0)

#define ASSERT(expr) \
    do { \
        if (!(expr)) { \
            fprintf(stderr, "    ASSERTION FAILED: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
            g_tests_failed++; \
            return; \
        } \
    } while (0)

#define ASSERT_EQ(actual, expected) \
    do { \
        long long a = (long long)(actual); \
        long long e = (long long)(expected); \
        if (a != e) { \
            fprintf(stderr, "    ASSERTION FAILED: %s == %s (actual %lld, expected %lld) (%s:%d)\n", \
                    #actual, #expected, a, e, __FILE__, __LINE__); \
            g_tests_failed++; \
            return; \
        } \
    } while (0)

#define ASSERT_STR_EQ(actual, expected) \
    do { \
        const char *act = (actual); \
        const char *exp = (expected); \
        if ((act == NULL && exp != NULL) || (act != NULL && exp == NULL) || \
            (act != NULL && exp != NULL && strcmp(act, exp) != 0)) { \
            fprintf(stderr, "    ASSERTION FAILED: %s == %s (actual \"%s\", expected \"%s\") (%s:%d)\n", \
                    #actual, #expected, act ? act : "NULL", exp ? exp : "NULL", __FILE__, __LINE__); \
            g_tests_failed++; \
            return; \
        } \
    } while (0)

#define ASSERT_NOT_NULL(ptr) \
    do { \
        if ((ptr) == NULL) { \
            fprintf(stderr, "    ASSERTION FAILED: %s != NULL (%s:%d)\n", #ptr, __FILE__, __LINE__); \
            g_tests_failed++; \
            return; \
        } \
    } while (0)

#define ASSERT_NULL(ptr) \
    do { \
        if ((ptr) != NULL) { \
            fprintf(stderr, "    ASSERTION FAILED: %s == NULL (%s:%d)\n", #ptr, __FILE__, __LINE__); \
            g_tests_failed++; \
            return; \
        } \
    } while (0)

#endif // TEST_FRAMEWORK_H
