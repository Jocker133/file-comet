#ifndef TEST_H
#define TEST_H

// Micro-framework de tests, sans aucune dependance externe.
// Les compteurs sont definis (une seule fois) dans tests.c.
#include <stdio.h>
#include <string.h>

extern int g_check_count;
extern int g_fail_count;

// Verifie qu'une condition est vraie.
#define CHECK(cond) do {                                              \
    g_check_count++;                                                  \
    if (!(cond)) {                                                    \
        g_fail_count++;                                               \
        printf("  [FAIL] %s:%d : %s\n", __FILE__, __LINE__, #cond);  \
    }                                                                 \
} while (0)

// Verifie une egalite numerique, en affichant les valeurs si ca rate.
#define CHECK_EQ(actual, expected) do {                               \
    unsigned long long _a = (unsigned long long)(actual);            \
    unsigned long long _e = (unsigned long long)(expected);          \
    g_check_count++;                                                  \
    if (_a != _e) {                                                   \
        g_fail_count++;                                               \
        printf("  [FAIL] %s:%d : %s == %s  (obtenu %llu, attendu %llu)\n", \
               __FILE__, __LINE__, #actual, #expected, _a, _e);      \
    }                                                                 \
} while (0)

// Verifie une egalite de chaines.
#define CHECK_STR(actual, expected) do {                              \
    g_check_count++;                                                  \
    if (strcmp((actual), (expected)) != 0) {                         \
        g_fail_count++;                                               \
        printf("  [FAIL] %s:%d : %s == \"%s\"  (obtenu \"%s\")\n",   \
               __FILE__, __LINE__, #actual, (expected), (actual));   \
    }                                                                 \
} while (0)

// Lance une fonction de test et affiche son nom.
#define RUN_TEST(fn) do { printf("- %s\n", #fn); fn(); } while (0)

#endif // TEST_H
