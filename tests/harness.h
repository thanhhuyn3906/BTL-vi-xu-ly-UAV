/* Khung test chung: moi ca chay trong 1 tien trinh rieng = 1 lan khoi dong board. */
#ifndef HARNESS_H
#define HARNESS_H
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct { const char *name; void (*fn)(void); int arg; } Case;
static int n_check, n_fail, case_arg;

static void check_at(int ok, int line, const char *fmt, ...)
{
    n_check++;
    if (ok) {
        return;
    }
    if (++n_fail <= 8) {
        va_list ap;
        va_start(ap, fmt);
        printf("  dong %d: ", line);
        vprintf(fmt, ap);
        printf("\n");
        va_end(ap);
    }
}
#define CHECK(cond, ...) check_at(!!(cond), __LINE__, __VA_ARGS__)

static const Case *find_case(int argc, char **argv, const Case *cases, int n)
{
    if (argc == 2 && strcmp(argv[1], "--list") == 0) {
        for (int i = 0; i < n; i++) {
            puts(cases[i].name);
        }
        return NULL;
    }
    for (int i = 0; argc == 2 && i < n; i++) {
        if (strcmp(argv[1], cases[i].name) == 0) {
            case_arg = cases[i].arg;
            return &cases[i];
        }
    }
    printf("khong co ca test nay\n");
    n_fail = 1;
    return NULL;
}

static int harness_end(void)
{
    printf("checks=%d fails=%d\n", n_check, n_fail);
    fflush(stdout);
    return (n_fail != 0 || n_check == 0) ? 1 : 0;
}
#endif
