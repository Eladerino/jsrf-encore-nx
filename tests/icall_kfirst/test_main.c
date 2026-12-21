#include <stdio.h>
#include <string.h>

static void f_manual(void) {}
static void f_table(void) {}
static void f_thunk(void) {}
static int n_manual, n_table, n_kernel;

/* Stand-ins with the real address map: a hand hook at 0x1000, generated
 * code at 0x2000..0x2FFF, thunks at 0xFE000000 up to 512 slots. */
recomp_func_t recomp_lookup_manual(uint32_t va)
{ n_manual++; return va == 0x1000u ? f_manual : 0; }
recomp_func_t recomp_lookup(uint32_t va)
{ n_table++; return (va >= 0x2000u && va < 0x3000u) ? f_table : 0; }
recomp_func_t recomp_lookup_kernel(uint32_t va)
{ n_kernel++; return (va >= 0xFE000000u && va < 0xFE000000u + 512 * 4) ? f_thunk : 0; }

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); fails++; } } while (0)

int main(int argc, char **argv)
{
    int on = argc > 1 && !strcmp(argv[1], "on");
    uint64_t site = 0;
    printf("icall_kfirst: switch %s\n", on ? "on" : "off");

    n_manual = n_table = n_kernel = 0;
    CHECK(recomp_icall_resolve(0x1000u, &site) == f_manual && site == 0,
          "hand hook resolves and is not cached");
    site = 0;
    CHECK(recomp_icall_resolve(0x2400u, &site) == f_table && (site >> 32) == 0x2400u,
          "generated code resolves and is cached");
    site = 0;
    n_manual = n_table = n_kernel = 0;
    CHECK(recomp_icall_resolve(0xFE000010u, &site) == f_thunk && site == 0,
          "thunk resolves and is not cached");
    if (on)
        CHECK(n_manual == 0 && n_table == 0 && n_kernel == 1,
              "thunk skips the hook and table lookups");
    else
        CHECK(n_manual == 1 && n_table == 1 && n_kernel == 1,
              "thunk takes the old order");
    n_manual = n_table = n_kernel = 0;
    CHECK(recomp_icall_resolve(0xFFF00000u, &site) == 0 && site == 0,
          "high VA that is no thunk still fails");
    CHECK(n_manual == 1 && n_table == 1, "and still asked the hook and table lookups");
    CHECK(recomp_icall_resolve(0x5000u, &site) == 0, "unknown low VA fails");
    return fails ? 1 : 0;
}
