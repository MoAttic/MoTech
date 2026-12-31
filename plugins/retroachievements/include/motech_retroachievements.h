#ifndef MOTECH_RETROACHIEVEMENTS_H
#define MOTECH_RETROACHIEVEMENTS_H

#include <stddef.h>

#include "motech/achievement_observer.h"
#include "motech/plugin.h"
#include "motech/status.h"

/**
 * @module The RetroAchievements service behind the contract of motech/achievement_observer.h. The
 * library rcheevos judges the memory of the game in Casual Mode with the set that the service
 * sends. A game calls one function of this header at its start and the generic table after it.
 */

/**
 * One request to the service.
 * @behavior A request with a body is a POST and one without is a GET.
 * @invariant url starts with https. body and content_type are both set or both nullptr. The texts
 * live until send returns. The body can hold a password, so nothing logs or keeps it.
 */
typedef struct MoTechRetroAchievementsRequest {
    const char *url;
    const char *body;
    const char *content_type;
    const char *user_agent;
} MoTechRetroAchievementsRequest;

/**
 * The answer to one request.
 * @behavior status is the HTTP status, and body holds size bytes of the answer.
 * @invariant body comes from malloc or is nullptr. The plugin frees it.
 */
typedef struct MoTechRetroAchievementsResponse {
    int status;
    char *body;
    size_t size;
} MoTechRetroAchievementsResponse;

/**
 * What sends the requests, for a host with an HTTPS client of its own and for tests.
 * @behavior send waits for the answer and returns MOTECH_OK for any HTTP status, or an error when
 * no answer came. cancel ends the running send and makes every later one fail at once.
 * @invariant send runs only on the worker thread of the plugin, one at a time. It checks the
 * certificate of the server and follows no redirect. cancel comes once, from the thread that closes
 * the observer, also while send runs.
 */
typedef struct MoTechRetroAchievementsHttp {
    MoTechTableHeader table;
    void *self;
    int (*send)(void *self, const MoTechRetroAchievementsRequest *request,
                MoTechRetroAchievementsResponse *response);
    void (*cancel)(void *self);
} MoTechRetroAchievementsHttp;

/**
 * Opens the service with the HTTPS client of the system.
 * @behavior Uses WinHTTP on Windows and libcurl elsewhere. libcurl is found when this runs, so the
 * program also starts on a system without it.
 * @invariant Is a MoTechObserverOpen. Returns MOTECH_ERR_UNSUPPORTED without an HTTPS client, and
 * the refusals of motech_retroachievements_open_with.
 */
[[nodiscard]] int motech_retroachievements_open(const MoTechObserverSetup *setup,
                                                MoTechAchievementObserver *out);

/**
 * Opens the service with the HTTPS client of the host, such as the one of Android.
 * @behavior Reads the files of the plugin, starts its worker thread and signs in a player who has a
 * stored sign in. content_hash of the setup is an MD5 as 32 hexadecimal digits.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and for a bad name, version or hash,
 * MOTECH_ERR_CONTRACT for a table without a needed function, MOTECH_ERR_FORMAT for a damaged file,
 * which stays as it is, and the refusals of motech_table_check and of the file system.
 */
[[nodiscard]] int motech_retroachievements_open_with(const MoTechObserverSetup *setup,
                                                     const MoTechRetroAchievementsHttp *http,
                                                     MoTechAchievementObserver *out);

#endif
