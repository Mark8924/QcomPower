/* Host tests use monotonic milliseconds and the same two-bit masks as QcomSensors. */
#include <assert.h>
#include <stdio.h>
#include "shengkeys_hall.h"

enum { OPEN = 0, CLOSED = 1, TABLET = 2, BOTH = 3 };

static void test_boot(void)
{
    SHENGKEYS_HALL h;
    for (unsigned mask = OPEN; mask <= BOTH; ++mask) {
        shengkeys_hall_init(&h, mask);
        assert(!h.deadline_ms && !h.effective_lid_closed);
        assert(shengkeys_hall_update(&h, mask, 0) == 0);
        assert(shengkeys_hall_update(&h, mask | 0x80U, 200) == 0);
        assert(shengkeys_hall_expire(&h, 10000, mask) == 0);
        assert(shengkeys_hall_update(&h, OPEN, 10001) == 0);
        assert(shengkeys_hall_update(&h, CLOSED, 10002) == 0);
        assert(shengkeys_hall_expire(&h, 10402, CLOSED) == 0x02);
    }
}

static void test_first_close_and_open(void)
{
    SHENGKEYS_HALL h;
    const uint64_t start = 0xffffffffULL - 100;
    shengkeys_hall_init(&h, OPEN);
    /* QcomSensors was already loaded, so the very first callback is real. */
    assert(shengkeys_hall_update(&h, CLOSED, start) == 0);
    assert(h.deadline_ms == start + 400);
    assert(shengkeys_hall_update(&h, CLOSED, start + 250) == 0);
    assert(shengkeys_hall_expire(&h, start + 399, CLOSED) == 0);
    assert(!h.effective_lid_closed);
    assert(shengkeys_hall_expire(&h, start + 400, CLOSED) == 0x02);
    assert(h.effective_lid_closed && !h.deadline_ms);
    assert(shengkeys_hall_update(&h, CLOSED, start + 400) == 0);
    assert(shengkeys_hall_expire(&h, start + 400, CLOSED) == 0);
    assert(shengkeys_hall_update(&h, OPEN, start + 400) == 0x04);
    assert(!h.effective_lid_closed && !h.deadline_ms);
    assert(shengkeys_hall_update(&h, OPEN, start + 401) == 0);
}

static void test_cancel_and_reclose(void)
{
    SHENGKEYS_HALL h;
    for (unsigned mask = OPEN; mask <= BOTH; ++mask) {
        if (mask == CLOSED) continue;
        shengkeys_hall_init(&h, OPEN);
        assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
        assert(shengkeys_hall_update(&h, mask, 398) == 0);
        assert(!h.deadline_ms);
        assert(shengkeys_hall_expire(&h, 400, CLOSED) == 0);

        /* A subsequent close needs its own full interval. */
        assert(shengkeys_hall_update(&h, OPEN, 500) == 0);
        assert(shengkeys_hall_update(&h, CLOSED, 501) == 0);
        assert(shengkeys_hall_expire(&h, 900, CLOSED) == 0);
        assert(shengkeys_hall_expire(&h, 901, CLOSED) == 0x02);
    }
}

static void test_folded(void)
{
    SHENGKEYS_HALL h;
    shengkeys_hall_init(&h, OPEN);
    for (unsigned i = 0; i < 10; ++i) {
        unsigned mask = i & 1 ? TABLET : BOTH;
        assert(shengkeys_hall_update(&h, mask, 1000 * i) == 0);
        assert(!h.deadline_ms && !h.effective_lid_closed);
        assert(shengkeys_hall_expire(&h, 1000 * i + 500, mask) == 0);
    }
}

static void test_live_veto(void)
{
    SHENGKEYS_HALL h;
    for (unsigned live = OPEN; live <= BOTH; ++live) {
        if (live == CLOSED) continue;
        shengkeys_hall_init(&h, OPEN);
        assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
        assert(shengkeys_hall_expire(&h, 407, live) == 0);
        assert(h.mask == live && !h.deadline_ms && !h.effective_lid_closed);
        assert(shengkeys_hall_expire(&h, 800, CLOSED) == 0);
        assert(shengkeys_hall_update(&h, CLOSED, 900) == 0);
        assert(shengkeys_hall_expire(&h, 1300, CLOSED) == 0x02);
    }
}

static void test_new_deadline(void)
{
    SHENGKEYS_HALL h;
    shengkeys_hall_init(&h, OPEN);
    assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
    assert(shengkeys_hall_update(&h, BOTH, 200) == 0);
    assert(shengkeys_hall_update(&h, CLOSED, 300) == 0);
    /* An old watchdog timeout cannot commit the new candidate. */
    assert(shengkeys_hall_expire(&h, 400, CLOSED) == 0);
    assert(shengkeys_hall_expire(&h, 699, CLOSED) == 0);
    assert(shengkeys_hall_expire(&h, 700, CLOSED) == 0x02);
    assert(shengkeys_hall_update(&h, TABLET, 701) == 0x04);
    assert(shengkeys_hall_update(&h, OPEN, 702) == 0);
}

static void test_power_with_lid_asserted(void)
{
    SHENGKEYS_HALL h;

    /* Folding the keyboard behind the screen cancels the tentative close. */
    shengkeys_hall_init(&h, OPEN);
    assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
    assert(shengkeys_hall_update(&h, BOTH, 100) == 0);
    assert(shengkeys_hall_power(&h, 0, 0) == SHENG_SYSTEM_POWER);
    assert(shengkeys_hall_power(&h, 1, 0) == SHENG_SYSTEM_WAKE);
    assert(h.mask == BOTH && !h.deadline_ms && !h.effective_lid_closed);

    /* A closed boot baseline is not a request to wake. */
    shengkeys_hall_init(&h, CLOSED);
    assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
    assert(shengkeys_hall_power(&h, 0, 0) == SHENG_SYSTEM_POWER);
    assert(shengkeys_hall_power(&h, 1, 0) == SHENG_SYSTEM_WAKE);
    assert(h.mask == CLOSED && !h.deadline_ms && !h.effective_lid_closed);
}

static void test_power(void)
{
    SHENGKEYS_HALL h;
    shengkeys_hall_init(&h, OPEN);
    assert(shengkeys_hall_power(&h, 0, 0) == 0x01);
    assert(shengkeys_hall_power(&h, 1, 0) == 0x04);

    /* A power IRQ can cancel the timer before the worker reads the buttons. */
    assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
    int cancelled = h.deadline_ms != 0;
    h.deadline_ms = 0;
    assert(shengkeys_hall_power(&h, 0, cancelled) == SHENG_SYSTEM_WAKE);
    assert(shengkeys_hall_expire(&h, 400, CLOSED) == 0);
    assert(shengkeys_hall_power(&h, 0, 0) == SHENG_SYSTEM_POWER);

    /* A close still pending at the time of the report also requests wake. */
    shengkeys_hall_init(&h, OPEN);
    assert(shengkeys_hall_update(&h, CLOSED, 0) == 0);
    assert(shengkeys_hall_power(&h, 0, 0) == 0x04);
    assert(!h.deadline_ms);
    assert(shengkeys_hall_update(&h, CLOSED, 399) == 0);
    assert(shengkeys_hall_expire(&h, 800, CLOSED) == 0);
    assert(shengkeys_hall_update(&h, OPEN, 801) == 0);
    assert(shengkeys_hall_update(&h, CLOSED, 802) == 0);
    assert(shengkeys_hall_expire(&h, 1202, CLOSED) == 0x02);
    /* The display-off callback may lag behind the committed lid sleep. */
    assert(shengkeys_hall_power(&h, 0, 0) == SHENG_SYSTEM_WAKE);
    assert(shengkeys_hall_power(&h, 0, 0) == SHENG_SYSTEM_POWER);
    assert(shengkeys_hall_update(&h, CLOSED, 1203) == 0);
    assert(shengkeys_hall_expire(&h, 1700, CLOSED) == 0);
    assert(shengkeys_hall_update(&h, OPEN, 1701) == 0);
}

int main(void)
{
    test_boot();
    test_first_close_and_open();
    test_cancel_and_reclose();
    test_folded();
    test_live_veto();
    test_new_deadline();
    test_power_with_lid_asserted();
    test_power();
    puts("PASS: test_shengkeys_hall_host");
    return 0;
}
