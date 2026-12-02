/* linux/tests/dedupe_test.c: matron/src/platform/windows/msg_dedupe.h: the same message written once, the count said when another one comes. */
#include <stdio.h>
#include "../../matron/src/platform/windows/msg_dedupe.h"
int main(void) {
    vmsg_dedupe d = {{0}, 0, 0, 0};
    unsigned sk;
    int fails = 0;
#define CK(c, w) do { if (!(c)) { printf("FAIL %s\n", w); fails++; } } while (0)
    CK(vmsg_dedupe_check(&d, "awake.lua:124: invalid paramset index: out", &sk) == 1 && sk == 0, "the first message is written");
    for (int i = 0; i < 700; i++) CK(vmsg_dedupe_check(&d, "awake.lua:124: invalid paramset index: out", &sk) == 0, "an identical message is not written");
    CK(vmsg_dedupe_check(&d, "something else", &sk) == 1 && sk == 700, "another message is written, with the count of the 700 before");
    CK(vmsg_dedupe_check(&d, "awake.lua:124: invalid paramset index: out", &sk) == 1 && sk == 0, "the old message is new again after another one");
    CK(vmsg_dedupe_check(&d, "x", &sk) == 1 && sk == 0, "no repeats: no count");
    /* M51: while it goes on, the count is said every 10 seconds, and the count at the end only has what was not said yet */
    vmsg_dedupe e = {{0}, 0, 0, 0};
    CK(vmsg_dedupe_check(&e, "boom", &sk) == 1, "first line");
    long long t = 1000;
    unsigned said = 0;
    for (int i = 0; i < 5000; i++) { CK(vmsg_dedupe_check(&e, "boom", &sk) == 0, "repeat"); said += vmsg_dedupe_progress(&e, t + i / 100); }
    CK(said > 0 && said < 5000, "the count is said while it goes on (said %u)");
    unsigned before = e.repeats - e.shown;
    CK(vmsg_dedupe_check(&e, "other", &sk) == 1 && sk == before && said + sk == 5000, "the end says only the rest: said + rest = all repeats");
    vmsg_dedupe f = {{0}, 0, 0, 0};
    vmsg_dedupe_check(&f, "x", &sk);
    for (int i = 0; i < 20; i++) { vmsg_dedupe_check(&f, "x", &sk); CK(vmsg_dedupe_progress(&f, 500 + i % 5) == 0, "within 10 seconds nothing is said"); }
    printf(fails ? "dedupe_test: %d failures\n" : "dedupe_test: passed\n", fails);
    return fails != 0;
}
