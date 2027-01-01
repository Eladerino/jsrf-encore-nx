#include <stdio.h>
static int failures;
#define CHECK(cond, ...) do { int ok_ = (cond); failures += !ok_; \
    printf(ok_ ? "  ok   " : "  FAIL "); printf(__VA_ARGS__); putchar('\n'); } while (0)
