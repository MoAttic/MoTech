#ifndef MOTECH_NETUDP_FAKE_NET_H
#define MOTECH_NETUDP_FAKE_NET_H

#include <stdint.h>

/*
 * A network and a clock in memory for the link and hostile tests. fake_net.c takes the place of
 * the socket file of the system, so no test opens a socket or waits. Datagrams to the loopback
 * address arrive at the socket that holds the port of that family, and a LAN datagram arrives at
 * every socket of its family that holds the port. A full socket drops, as a real one does.
 */

/** Moves the virtual clock on. */
void fake_net_advance(uint64_t elapsed_ns);

/** Gives or takes the LAN link of the machine. It has one at the start. */
void fake_net_link(bool present);

/** Drops the next `count` datagrams whose first byte is `kind`, in place of any earlier order. */
void fake_net_drop(uint8_t kind, uint32_t count);

/** The datagrams of the current order that no send has lost yet. */
uint32_t fake_net_drops_left(void);

#endif
