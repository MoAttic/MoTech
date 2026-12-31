/* The hand proof of the real HTTPS client, see docs/HandProofs.md. It sends one GET. */
#include <stdio.h>
#include <stdlib.h>

#include "http.h"

int main(int argc, char **argv) {
    MoTechRetroAchievementsHttp http = {0};
    if (argc != 2) {
        (void)fprintf(stderr, "usage: motech_retroachievements_https_proof <https address>\n");
        return 2;
    }
    const int opened = motech_ra_system_http_open(&http);
    if (opened != MOTECH_OK) {
        (void)printf("no HTTPS client: %s\n", motech_status_name(opened));
        return 1;
    }
    const MoTechRetroAchievementsRequest request = {.url = argv[1],
                                                    .user_agent = "https-proof/1.0"};
    MoTechRetroAchievementsResponse response = {0};
    const int sent = http.send(http.self, &request, &response);
    (void)printf("send: %s, HTTP %d, %zu bytes\n", motech_status_name(sent), response.status,
                 response.size);
    free(response.body);
    response = (MoTechRetroAchievementsResponse){0};
    http.cancel(http.self);
    const int after = http.send(http.self, &request, &response);
    (void)printf("after cancel: %s\n", motech_status_name(after));
    free(response.body);
    motech_ra_system_http_close(&http);
    return sent == MOTECH_OK && after != MOTECH_OK ? 0 : 1;
}
