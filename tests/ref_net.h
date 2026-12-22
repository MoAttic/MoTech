#ifndef MOTECH_TEST_REF_NET_H
#define MOTECH_TEST_REF_NET_H

#include "motech/net.h"

/* Deterministic in memory loopback Network plugin used by unit and E2E tests. */
typedef struct RefNet RefNet;

RefNet *ref_net_create(void);
void ref_net_destroy(RefNet *net);
void ref_net_api(RefNet *net, MoTechNetApi *out);

#endif
