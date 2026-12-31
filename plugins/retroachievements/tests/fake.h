#ifndef MOTECH_RETROACHIEVEMENTS_FAKE_H
#define MOTECH_RETROACHIEVEMENTS_FAKE_H

/* A service, a disk and a game memory for the tests. The worker thread calls the first two, so a
 * monitor guards each. */

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "motech/text.h"
#include "motech_retroachievements.h"
#include "thread.h"

constexpr size_t FAKE_FILES = 8;
constexpr size_t FAKE_PATH = 256;
constexpr size_t FAKE_TEXT = 16384;
constexpr uint32_t FAKE_FIRST_ID = 5000;

/* ---- the disk ---- */

typedef struct FakeFile {
    char path[FAKE_PATH];
    char *data;
    size_t size;
} FakeFile;

typedef struct FakeDisk {
    MoTechFs fs;
    MoTechRaMonitor *monitor;
    FakeFile files[FAKE_FILES];
    size_t count;
    bool broken;     /* every write fails */
    int open_writes; /* writes that others could read */
} FakeDisk;

static inline FakeFile *fake_find(FakeDisk *disk, const char *path) {
    for (size_t i = 0; i < disk->count; i++) {
        if (strcmp(disk->files[i].path, path) == 0) {
            return &disk->files[i];
        }
    }
    return nullptr;
}

static inline MoTechFsKind fake_kind(void *self, const char *path) {
    FakeDisk *disk = self;
    motech_ra_enter(disk->monitor);
    const bool file = fake_find(disk, path) != nullptr;
    motech_ra_leave(disk->monitor);
    return file ? MOTECH_FS_FILE : MOTECH_FS_DIR;
}

static inline int fake_read(void *self, const char *path, size_t max, void **data, size_t *size) {
    FakeDisk *disk = self;
    int status = MOTECH_ERR_NOT_FOUND;
    motech_ra_enter(disk->monitor);
    const FakeFile *file = fake_find(disk, path);
    if (file != nullptr) {
        char *copy = file->size <= max ? malloc(file->size + 1) : nullptr;
        status = copy != nullptr ? MOTECH_OK : MOTECH_ERR_FORMAT;
        if (copy != nullptr) {
            memcpy(copy, file->data, file->size + 1);
            *data = copy;
            *size = file->size;
        }
    }
    motech_ra_leave(disk->monitor);
    return status;
}

static inline int fake_put(FakeDisk *disk, const char *path, const void *data, size_t size) {
    FakeFile *file = fake_find(disk, path);
    if (disk->broken || (file == nullptr && disk->count == FAKE_FILES)) {
        return MOTECH_ERR_IO;
    }
    char *copy = calloc(size + 1, 1);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(copy, data, size);
    if (file == nullptr) {
        file = &disk->files[disk->count++];
        *file = (FakeFile){0};
        motech_text_message(file->path, sizeof file->path, "%s", path);
    }
    free(file->data);
    file->data = copy;
    file->size = size;
    return MOTECH_OK;
}

static inline int fake_write_private(void *self, const char *path, const void *data, size_t size) {
    FakeDisk *disk = self;
    motech_ra_enter(disk->monitor);
    const int status = fake_put(disk, path, data, size);
    motech_ra_leave(disk->monitor);
    return status;
}

static inline int fake_write(void *self, const char *path, const void *data, size_t size) {
    FakeDisk *disk = self;
    motech_ra_enter(disk->monitor);
    disk->open_writes++;
    motech_ra_leave(disk->monitor);
    return fake_write_private(self, path, data, size);
}

static inline int fake_mkdir([[maybe_unused]] void *self, [[maybe_unused]] const char *path) {
    return MOTECH_OK;
}

static inline int fake_remove(void *self, const char *path) {
    FakeDisk *disk = self;
    motech_ra_enter(disk->monitor);
    FakeFile *file = fake_find(disk, path);
    if (file != nullptr) {
        free(file->data);
        *file = disk->files[--disk->count];
    }
    motech_ra_leave(disk->monitor);
    return MOTECH_OK;
}

static inline void fake_disk_init(FakeDisk *disk) {
    *disk = (FakeDisk){.monitor = motech_ra_monitor_create()};
    disk->fs = (MoTechFs){.self = disk,
                          .kind = fake_kind,
                          .read = fake_read,
                          .write = fake_write,
                          .mkdir = fake_mkdir,
                          .remove_all = fake_remove,
                          .write_private = fake_write_private};
}

static inline void fake_disk_free(FakeDisk *disk) {
    for (size_t i = 0; i < disk->count; i++) {
        free(disk->files[i].data);
    }
    motech_ra_monitor_destroy(disk->monitor);
}

/* Tells whether a file holds a text. A missing file holds none. */
static inline bool fake_holds(FakeDisk *disk, const char *path, const char *text) {
    motech_ra_enter(disk->monitor);
    const FakeFile *file = fake_find(disk, path);
    const bool holds = file != nullptr && strstr(file->data, text) != nullptr;
    motech_ra_leave(disk->monitor);
    return holds;
}

/* ---- the memory of the game ---- */

typedef struct FakeMemory {
    uint8_t bytes[64];
    uint32_t hole; /* the one address that the game does not serve */
} FakeMemory;

static inline uint32_t fake_peek(void *self, uint32_t address, uint8_t *out, uint32_t bytes) {
    const FakeMemory *memory = self;
    if (address >= sizeof memory->bytes || bytes > sizeof memory->bytes - address) {
        return 0;
    }
    if (address == memory->hole) {
        return 0;
    }
    memcpy(out, memory->bytes + address, bytes);
    return bytes;
}

/* ---- the service ---- */

typedef enum FakeMood {
    FAKE_ONLINE,
    FAKE_OFFLINE, /* no answer */
    FAKE_HOTSPOT, /* a page that is not from the service */
    FAKE_SILENT   /* no answer until the cancel */
} FakeMood;

typedef struct FakeSite {
    MoTechRaMonitor *monitor;
    FakeMood mood;
    int fail_awards;       /* this many unlocks get a server fault first */
    const char *award;     /* the answer to an unlock */
    int award_status;      /* its HTTP status */
    const char *session;   /* the answer to the start of a session */
    uint32_t achievements; /* how many the set has. Number i needs the value 1 at address i */
    bool cancelled;
    int inside; /* requests that did not return yet */
    int logins, sets, sessions, awards;
    int hardcore; /* requests that ask for another mode */
    int malformed;
    char last_award[512];
    char agent[256];
} FakeSite;

static inline void fake_site_init(FakeSite *site) {
    *site = (FakeSite){.monitor = motech_ra_monitor_create(),
                       .award = "{\"Success\":true,\"Score\":1,\"AchievementID\":1}",
                       .award_status = 200,
                       .session = "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[]}",
                       .achievements = 2};
}

/* Writes the set of the service. */
static inline void fake_set(const FakeSite *site, char *out, size_t cap) {
    motech_text_message(out, cap,
                        "{\"Success\":true,\"GameId\":1234,\"Title\":\"Sample\",\"ConsoleId\":17,"
                        "\"ImageIconUrl\":\"http://server/i.png\",\"RichPresenceGameId\":1234,"
                        "\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,"
                        "\"GameId\":1234,\"Title\":null,\"Type\":\"core\",\"ImageIconUrl\":"
                        "\"http://server/i.png\",\"Leaderboards\":[],\"Achievements\":[");
    for (uint32_t i = 0; i < site->achievements; i++) {
        const size_t used = strlen(out);
        motech_text_message(out + used, cap - used,
                            "%s{\"ID\":%u,\"Title\":\"Feat %u\",\"Description\":\"Goal %u\","
                            "\"Flags\":3,\"Points\":5,\"MemAddr\":\"0xH%04x=1\",\"Author\":\"A\","
                            "\"BadgeName\":\"00234\",\"Created\":1,\"Modified\":1}",
                            i > 0 ? "," : "", FAKE_FIRST_ID + i, i, i, i);
    }
    const size_t used = strlen(out);
    motech_text_message(out + used, cap - used, "]}]}");
}

/* Answers one request of a site that is online. */
static inline int fake_answer(FakeSite *site, const char *body, char *out, size_t cap) {
    if (strncmp(body, "r=login2&", 9) == 0) {
        site->logins++;
        const bool known =
            strstr(body, "&p=secret") != nullptr || strstr(body, "&t=TOKEN1") != nullptr;
        motech_text_message(
            out, cap, "%s",
            known ? "{\"Success\":true,\"User\":\"Ann\",\"Token\":\"TOKEN1\",\"Score\":0}"
                  : "{\"Success\":false,\"Error\":\"Invalid user/password combination\",\"Code\":"
                    "\"invalid_credentials\",\"Status\":401}");
        return known ? 200 : 401;
    }
    if (strncmp(body, "r=achievementsets&", 18) == 0) {
        site->sets++;
        fake_set(site, out, cap);
        return 200;
    }
    if (strncmp(body, "r=startsession&", 15) == 0) {
        site->sessions++;
        motech_text_message(out, cap, "%s", site->session);
        return 200;
    }
    if (strncmp(body, "r=awardachievement&", 19) == 0) {
        site->awards++;
        motech_text_message(site->last_award, sizeof site->last_award, "%s", body);
        if (site->fail_awards > 0) {
            site->fail_awards--;
            motech_text_message(out, cap, "{\"Success\":false,\"Error\":\"Down\"}");
            return 503;
        }
        motech_text_message(out, cap, "%s", site->award);
        return site->award_status;
    }
    motech_text_message(out, cap, "{\"Success\":true}");
    return 200;
}

static inline int fake_send(void *self, const MoTechRetroAchievementsRequest *request,
                            MoTechRetroAchievementsResponse *response) {
    FakeSite *site = self;
    char *text = calloc(FAKE_TEXT, 1);
    int status = 0;
    if (text == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    motech_ra_enter(site->monitor);
    site->inside++;
    const bool good = strncmp(request->url, "https://", 8) == 0 && request->body != nullptr;
    site->malformed += good ? 0 : 1; /* the counters of CHECK belong to the main thread */
    motech_text_message(site->agent, sizeof site->agent, "%s", request->user_agent);
    site->hardcore += strstr(request->body, "&h=1") != nullptr ? 1 : 0;
    while (site->mood == FAKE_SILENT && !site->cancelled) {
        motech_ra_wait(site->monitor, -1);
    }
    if (site->mood == FAKE_HOTSPOT) {
        motech_text_message(text, FAKE_TEXT, "<html>Accept our terms</html>");
        status = 403;
    } else if (site->mood == FAKE_ONLINE && !site->cancelled) {
        status = fake_answer(site, request->body, text, FAKE_TEXT);
    }
    site->inside--;
    motech_ra_leave(site->monitor);
    if (status == 0) {
        free(text);
        return MOTECH_ERR_IO;
    }
    *response = (MoTechRetroAchievementsResponse){status, text, strlen(text)};
    return MOTECH_OK;
}

static inline void fake_cancel(void *self) {
    FakeSite *site = self;
    motech_ra_enter(site->monitor);
    site->cancelled = true;
    motech_ra_wake(site->monitor);
    motech_ra_leave(site->monitor);
}

/* Reads a counter of the service. */
static inline int fake_count(FakeSite *site, const int *counter) {
    motech_ra_enter(site->monitor);
    const int count = *counter;
    motech_ra_leave(site->monitor);
    return count;
}

static inline void fake_mood(FakeSite *site, FakeMood mood) {
    motech_ra_enter(site->monitor);
    site->mood = mood;
    motech_ra_wake(site->monitor);
    motech_ra_leave(site->monitor);
}

#endif
