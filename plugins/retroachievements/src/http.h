#ifndef MOTECH_RETROACHIEVEMENTS_HTTP_H
#define MOTECH_RETROACHIEVEMENTS_HTTP_H

#include "motech_retroachievements.h"

/** Opens the HTTPS client of the system. Returns MOTECH_ERR_UNSUPPORTED on a system without one. */
int motech_ra_system_http_open(MoTechRetroAchievementsHttp *out);

/** Frees the HTTPS client after its last request. */
void motech_ra_system_http_close(MoTechRetroAchievementsHttp *http);

#endif
