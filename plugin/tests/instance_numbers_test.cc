// P2p: the numbers of the instances (instance_numbers.h). Pure logic.
//   g++ -std=c++17 -O1 -Wall -Wextra -Iplugin/src plugin/tests/instance_numbers_test.cc -o /tmp/instance_numbers_test && /tmp/instance_numbers_test
#include <cstdio>
#include <vector>
#include "instance_numbers.h"
using namespace companion;
static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

struct Inst {
    InstanceNumbers &n;
    InstanceNumbers::Id id = 0;
    uint32_t no = 0;
    int told = 0;
    explicit Inst(InstanceNumbers &nn, uint32_t pinned = 0) : n(nn) { id = n.add([this](uint32_t v) { no = v; told++; }, no, pinned); }
    ~Inst() { n.release(id); }
    void load(uint32_t saved) { no = n.restore(id, saved); }
};

int main() {
    // 1. a fresh project: 1, 2, 3
    {
        InstanceNumbers n;
        Inst a(n), b(n), c(n);
        CHECK(a.no == 1 && b.no == 2 && c.no == 3, "a fresh project numbers 1, 2, 3");
    }
    // 2. delete one, add a new one: the freed number is used again; the numbers of the others stay
    {
        InstanceNumbers n;
        Inst a(n), b(n), c(n);
        for (auto *x : {&a, &b, &c}) n.settle(x->id);
        {
            Inst d(n);
            CHECK(d.no == 4, "the next one is 4");
        }
        CHECK(n.number(b.id) == 2, "the others keep their numbers");
        // delete 2 (b): destroy and make a new one
        n.release(b.id);
        Inst e(n);
        CHECK(e.no == 2, "a number freed by a deleted instance is reused (lowest free)");
        b.id = 0; // (already released: the destructor's release is a no-op for an unknown id)
        CHECK(a.no == 1 && c.no == 3, "1 and 3 are unchanged");
    }
    // 3. save and reopen: the host makes three plug-ins (some more that it throws away), the states come one by one; 2, 3, 4 come back as 2, 3, 4
    {
        InstanceNumbers n;
        { Inst t1(n), t2(n), t3(n); } // transients made and dropped by the host
        Inst a(n), b(n), c(n);        // provisional 1, 2, 3
        CHECK(a.no == 1 && b.no == 2 && c.no == 3, "provisional numbers by the lowest free");
        a.load(2);
        CHECK(a.no == 2 && b.no == 1 && b.told == 1, "a takes its saved 2; the provisional holder b moves to the lowest free");
        b.load(3);
        CHECK(b.no == 3 && c.no == 1 && c.told == 1, "b takes its saved 3; the provisional holder c moves");
        c.load(4);
        CHECK(a.no == 2 && b.no == 3 && c.no == 4, "after all three states: 2, 3, 4 as saved");
        CHECK(n.number(a.id) == 2 && n.number(b.id) == 3 && n.number(c.id) == 4, "the registry agrees");
    }
    // 4. a duplicated (or pasted) instance has the number of a settled one: it gets the lowest free number
    {
        InstanceNumbers n;
        Inst a(n), b(n);
        a.load(1);
        b.load(2);
        Inst copy(n); // provisional 3
        copy.load(2); // the state of b was copied
        CHECK(b.no == 2 && b.told == 0, "the original keeps its number");
        CHECK(copy.no == 3, "the copy gets the lowest free number (3)");
        n.release(a.id);
        Inst copy2(n); // provisional 1 (a is gone)
        copy2.load(3);
        CHECK(copy2.no == 1, "a copy gets the lowest free number (1), not a higher one");
    }
    // 5. an old project without a saved number: the lowest free number of the order the host loads them in, and it stays
    {
        InstanceNumbers n;
        Inst a(n), b(n);
        a.load(0);
        b.load(0);
        CHECK(a.no == 1 && b.no == 2, "no saved number: the numbers of the load order");
        Inst c(n);
        CHECK(c.no == 3, "and the next is 3");
    }
    // 6. a settled instance keeps its number when a second state says another number
    {
        InstanceNumbers n;
        Inst a(n);
        a.load(1);
        a.load(5);
        CHECK(a.no == 1, "a state that arrives for an instance that already runs does not renumber it");
    }
    // 7. a saved number held by a settled instance whose companion runs (settle) is not taken away
    {
        InstanceNumbers n;
        Inst a(n), b(n); // 1, 2
        n.settle(a.id);  // a's companion started with 1
        b.load(1);
        CHECK(a.no == 1 && a.told == 0 && b.no == 2, "a started instance keeps its number; the other keeps the lowest free");
    }
    // 8. a pinned number (CI: a second host program) is never changed
    {
        InstanceNumbers n;
        Inst a(n, 7);
        CHECK(a.no == 7, "pinned number");
        a.load(2);
        CHECK(a.no == 7, "pinned number ignores the state");
        Inst b(n);
        CHECK(b.no == 1, "others take the lowest free");
    }
    // 9. a saved number nobody holds is taken (a project with 3 and 5 and an instance missing)
    {
        InstanceNumbers n;
        Inst a(n), b(n);
        a.load(3);
        b.load(5);
        CHECK(a.no == 3 && b.no == 5, "saved numbers that are free are taken as saved");
        Inst c(n);
        CHECK(c.no == 1, "a new instance next to 3 and 5 takes 1");
        Inst d(n);
        CHECK(d.no == 2, "then 2");
        Inst e(n);
        CHECK(e.no == 4, "then 4");
    }
    printf(fails ? "instance_numbers: FAILED\n" : "instance_numbers: all passed\n");
    return fails != 0;
}
