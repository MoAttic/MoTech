#ifndef MOTECH_TEST_TINY_HOST_H
#define MOTECH_TEST_TINY_HOST_H

#include "tiny.h"

/*
 * The host of the Tiny benchmark on Linux: the steady clock, the processor time and the largest
 * resident size of the process, and the load of the machine over the last minute. A call that the
 * system refuses ends the process. motech_testing holds it on Linux alone.
 */
MoTechTinyHost motech_tiny_host_real(void);

#endif
