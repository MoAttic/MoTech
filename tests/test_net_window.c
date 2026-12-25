#include "net/window.h"

#include "check.h"
#include "weird.h"

/* The receive filters across the wrap of the 32 bit datagram numbers. */

/* A second of datagrams at the rate, started half a second before the wrap, each sent twice. */
static void check_second_across_wrap(uint32_t hz) {
    const uint32_t first = UINT32_MAX - hz / 2;
    MoTechNetWindow window = {.newest = first - 1};
    uint32_t newest = first - 1;
    for (uint32_t i = 0; i < hz; i++) {
        const uint32_t seq = first + i;
        CHECK(motech_net_serial_newer(seq, newest));
        newest = seq;
        CHECK(motech_net_window_take(&window, seq));
        CHECK(!motech_net_window_take(&window, seq));
        CHECK_EQ(window.newest, seq);
    }
    for (uint32_t i = 0; i < hz; i++) {
        CHECK(!motech_net_window_take(&window, first + i));
        CHECK(!motech_net_serial_newer(first + i, newest));
    }
}

/* A late number passes once within reach, on both sides of the wrap, and never out of reach. */
static void test_late_numbers(void) {
    MoTechNetWindow window = {.newest = UINT32_MAX - 2};
    CHECK(motech_net_window_take(&window, 3));
    CHECK(motech_net_window_take(&window, UINT32_MAX));
    CHECK(motech_net_window_take(&window, 0));
    CHECK(!motech_net_window_take(&window, UINT32_MAX));
    CHECK(!motech_net_window_take(&window, 0));
    CHECK(!motech_net_window_take(&window, 3u - MOTECH_NET_WINDOW_REACH));
    CHECK(motech_net_window_take(&window, 4u - MOTECH_NET_WINDOW_REACH));
    CHECK_EQ(window.newest, 3u);
}

static void test_half_range(void) {
    CHECK(!motech_net_serial_newer(0, 0));
    CHECK(motech_net_serial_newer(0, UINT32_MAX));
    CHECK(!motech_net_serial_newer(UINT32_MAX, 0));
    CHECK(motech_net_serial_newer(MOTECH_NET_SERIAL_HALF - 1u, 0));
    CHECK(!motech_net_serial_newer(MOTECH_NET_SERIAL_HALF, 0));
    CHECK(!motech_net_serial_newer(0, MOTECH_NET_SERIAL_HALF));
}

int main(void) {
    test_begin();
    check_second_across_wrap((uint32_t)WEIRD_HZ_LOW);
    check_second_across_wrap((uint32_t)WEIRD_HZ_HIGH);
    test_late_numbers();
    test_half_range();
    return test_finish();
}
