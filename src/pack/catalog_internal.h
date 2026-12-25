#ifndef MOTECH_PACK_CATALOG_INTERNAL_H
#define MOTECH_PACK_CATALOG_INTERNAL_H

#include "motech/catalog.h"

/*
 * Private seam between the merge in catalog.c and the boot gate in catalog_boot.c. No other file
 * includes this header.
 */

/** Tells whether the path starts with one of the folders a mod may touch. */
bool motech_catalog_prefix_allowed(const MoTechModpackDecl *d, const char *path);

#endif
