#ifndef MOTECH_NET_WINDOW_H
#define MOTECH_NET_WINDOW_H

#include <stdint.h>

/*
 * The private receive filters of the loopback backend, so their test can prove the wrap of the
 * 32 bit datagram numbers.
 */

/** Reach of the duplicate filter. A power of two, so a slot stays the same across the wrap. */
enum { MOTECH_NET_WINDOW_REACH = 1024 };

/* Half of the number range. A distance from here on counts as older. */
static constexpr uint32_t MOTECH_NET_SERIAL_HALF = 0x80000000u;

/**
 * The numbers that already arrived, behind the newest one.
 * @behavior Holds the newest number and one mark for each number within reach of it.
 * @invariant A zeroed window has seen nothing.
 */
typedef struct MoTechNetWindow {
    uint32_t newest;
    bool seen[MOTECH_NET_WINDOW_REACH];
} MoTechNetWindow;

/**
 * Compares two datagram numbers across the wrap.
 * @behavior Returns true when `a` is newer than `b`.
 * @invariant Equal numbers give false.
 */
static inline bool motech_net_serial_newer(uint32_t a, uint32_t b) {
    uint32_t diff = a - b;
    return diff != 0u && diff < MOTECH_NET_SERIAL_HALF;
}

/**
 * Lets each number pass once.
 * @behavior Returns true for a number that is new, or within reach and not seen yet.
 * @invariant The window must not be null.
 */
static inline bool motech_net_window_take(MoTechNetWindow *window, uint32_t seq) {
    if (motech_net_serial_newer(seq, window->newest)) {
        uint32_t step = seq - window->newest;
        uint32_t clear = step < MOTECH_NET_WINDOW_REACH ? step : MOTECH_NET_WINDOW_REACH;
        for (uint32_t i = 0; i < clear; i++) {
            window->seen[(seq - i) % MOTECH_NET_WINDOW_REACH] = false;
        }
        window->newest = seq;
    } else if (window->newest - seq >= MOTECH_NET_WINDOW_REACH ||
               window->seen[seq % MOTECH_NET_WINDOW_REACH]) {
        return false;
    }
    window->seen[seq % MOTECH_NET_WINDOW_REACH] = true;
    return true;
}

#endif
