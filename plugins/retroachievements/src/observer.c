#include "motech_retroachievements.h"

#include <rc_client_internal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "http.h"
#include "motech/text.h"
#include "thread.h"
#include "worker.h"

/** The notices that wait for the game at most. A new one pushes the oldest out. */
static constexpr size_t NOTICES = 32;

/** The unserved addresses that are kept at most. */
static constexpr size_t MISSING_MAX = 1024;

/** Ids from this one on are messages that the service dresses up as achievements. */
static constexpr uint32_t WARNING_ID = 101000001;

/** The HTTP status of a request that never left. */
static constexpr int NOT_SENT = RC_API_SERVER_RESPONSE_CLIENT_ERROR;

/** What the player reads when no answer came. */
static const char *const kNoAnswer = "The service did not answer";

/** What the player reads when memory ran out. */
static const char *const kNoMemory = "Out of memory";

/** The digits of an MD5 as text. */
static const char *const kHexDigits = "0123456789abcdefABCDEF";

/** An open service. The game thread owns every member and the worker owns its own thread. */
typedef struct Observer {
    MoTechMemoryPeek memory;
    MoTechRetroAchievementsHttp http;
    bool own_http;
    rc_client_t *client;
    MoTechRaWorker *worker;
    char content[MOTECH_RA_HASH_BYTES];
    MoTechRaAccount account;
    MoTechObserverState state;
    char reason[MOTECH_OBSERVER_TEXT_BYTES];
    bool cheats;
    bool closing;
    bool signing_in; /* a sign in waits for its answer, also after a sign out */
    bool by_token;
    int last_status;
    uint32_t failures;
    uint64_t retry_ms;
    MoTechObserverNotice notices[NOTICES];
    size_t notice_first;
    size_t notice_count;
    uint32_t *ids;
    size_t id_count;
    uint32_t missing[MISSING_MAX];
    size_t missing_count;
} Observer;

/* ---- notices ---- */

/** Adds a notice about no achievement. */
static MoTechObserverNotice *notify(Observer *observer, MoTechObserverNoticeKind kind,
                                    const char *title, const char *text) {
    if (observer->notice_count == NOTICES) {
        observer->notice_first = (observer->notice_first + 1) % NOTICES;
        observer->notice_count--;
    }
    const size_t at = (observer->notice_first + observer->notice_count) % NOTICES;
    MoTechObserverNotice *notice = &observer->notices[at];
    observer->notice_count++;
    *notice = (MoTechObserverNotice){.kind = kind};
    motech_text_message(notice->title, sizeof notice->title, "%s", title);
    motech_text_message(notice->text, sizeof notice->text, "%s", text);
    return notice;
}

/** Writes the web address of the picture of an achievement, or an empty text. */
static void picture_of(const rc_client_achievement_t *achievement, char *out, size_t cap) {
    const int state = achievement->unlocked != 0 ? RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED
                                                 : RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE;
    if (rc_client_achievement_get_image_url(achievement, state, out, cap) != RC_OK) {
        out[0] = 0;
    }
}

/** Turns an unlock of rcheevos into a notice. */
static void on_event(const rc_client_event_t *event, rc_client_t *client) {
    Observer *observer = rc_client_get_userdata(client);
    if (event->type != RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED) {
        return;
    }
    const rc_client_achievement_t *achievement = event->achievement;
    const bool warning = achievement->id >= WARNING_ID;
    MoTechObserverNotice *notice =
        notify(observer, warning ? MOTECH_OBSERVER_NOTICE_MESSAGE : MOTECH_OBSERVER_NOTICE_UNLOCK,
               achievement->title, achievement->description);
    if (!warning) {
        notice->id = achievement->id;
        notice->points = achievement->points;
        picture_of(achievement, notice->picture, sizeof notice->picture);
    }
}

/* ---- what rcheevos asks for ---- */

/** Keeps an address that the game does not serve, once. */
static void note_missing(Observer *observer, uint32_t address) {
    for (size_t i = 0; i < observer->missing_count; i++) {
        if (observer->missing[i] == address) {
            return;
        }
    }
    if (observer->missing_count < MISSING_MAX) {
        observer->missing[observer->missing_count++] = address;
    }
}

/** Reads the memory of the game for rcheevos. */
static uint32_t read_memory(uint32_t address, uint8_t *buffer, uint32_t bytes,
                            rc_client_t *client) {
    Observer *observer = rc_client_get_userdata(client);
    const uint32_t got = observer->memory.read(observer->memory.self, address, buffer, bytes);
    if (got == 0 || got > bytes) {
        note_missing(observer, address);
        return 0;
    }
    return got;
}

/** Copies a request into a message for the worker, or returns nullptr. */
static MoTechRaMessage *copy_request(const rc_api_request_t *request) {
    MoTechRaMessage *message = motech_ra_message(MOTECH_RA_CALL);
    if (message == nullptr) {
        return nullptr;
    }
    const bool post = request->post_data != nullptr;
    message->url = strdup(request->url);
    message->body = post ? strdup(request->post_data) : nullptr;
    message->content_type = post ? strdup(request->content_type) : nullptr;
    const bool posted = message->body != nullptr && message->content_type != nullptr;
    if (message->url == nullptr || posted != post) {
        motech_ra_message_free(message);
        return nullptr;
    }
    return message;
}

/** Hands a request of rcheevos to the worker. The answer comes in a later frame. */
static void call_server(const rc_api_request_t *request, rc_client_server_callback_t callback,
                        void *callback_data, rc_client_t *client) {
    Observer *observer = rc_client_get_userdata(client);
    MoTechRaMessage *message = observer->closing ? nullptr : copy_request(request);
    if (message == nullptr) {
        const rc_api_server_response_t none = {"", 0, NOT_SENT};
        callback(&none, callback_data);
        return;
    }
    message->callback = callback;
    message->callback_data = callback_data;
    motech_ra_worker_give(observer->worker, message);
}

/** Takes an unlock over from rcheevos, which would keep it in memory alone. The worker writes it to
 * the disk and sends it. */
static int take_unlock(uint32_t id, rc_client_t *client) {
    Observer *observer = rc_client_get_userdata(client);
    MoTechRaMessage *message = motech_ra_message(MOTECH_RA_UNLOCK);
    if (message == nullptr) {
        (void)notify(observer, MOTECH_OBSERVER_NOTICE_REFUSED, "", kNoMemory);
        return 0;
    }
    message->unlock = (MoTechRaUnlock){.id = id, .when = (int64_t)time(nullptr)};
    memcpy(message->unlock.player, observer->account.player, sizeof message->unlock.player);
    memcpy(message->unlock.content, observer->content, sizeof message->unlock.content);
    motech_ra_worker_give(observer->worker, message);
    return 0;
}

/* ---- sign in and set ---- */

/** Tells the worker who is signed in. keep writes or deletes the stored sign in. */
static void tell_account(Observer *observer, bool keep) {
    MoTechRaMessage *message = motech_ra_message(MOTECH_RA_ACCOUNT);
    if (message == nullptr) {
        (void)notify(observer, MOTECH_OBSERVER_NOTICE_MESSAGE, "", kNoMemory);
        return;
    }
    message->account = observer->account;
    message->keep = keep;
    motech_ra_worker_give(observer->worker, message);
}

/** Forgets the set. */
static void drop_set(Observer *observer) {
    free(observer->ids);
    observer->ids = nullptr;
    observer->id_count = 0;
    observer->missing_count = 0;
}

/** Signs the player out here. The stored sign in is left to the caller. */
static void leave_account(Observer *observer) {
    observer->state = MOTECH_OBSERVER_SIGNED_OUT; /* first, since the calls below answer at once */
    observer->reason[0] = 0;
    observer->failures = 0;
    motech_ra_wipe(&observer->account, sizeof observer->account);
    rc_client_logout(observer->client);
    drop_set(observer);
}

/** Signs out after the service refused the player, and says why. */
static void refuse_account(Observer *observer, const char *why) {
    leave_account(observer);
    motech_text_message(observer->reason, sizeof observer->reason, "%s", why);
    (void)notify(observer, MOTECH_OBSERVER_NOTICE_SIGN_IN_FAILED, "", why);
}

/** Plans the next try after the service was not reached. */
static void wait_for_service(Observer *observer, const char *why) {
    observer->state = MOTECH_OBSERVER_WAITING;
    observer->failures += observer->failures < UINT32_MAX ? 1 : 0;
    observer->retry_ms = motech_ra_clock_ms() + motech_ra_backoff_ms(observer->failures);
    motech_text_message(observer->reason, sizeof observer->reason, "%s", why);
}

/** Tells whether the service refused the player, and not only this request. */
static bool refused_player(const Observer *observer, int result) {
    if (motech_ra_unreached(observer->last_status)) {
        return false;
    }
    return result == RC_INVALID_CREDENTIALS || result == RC_EXPIRED_TOKEN ||
           result == RC_ACCESS_DENIED;
}

/** Collects the ids of the loaded set in the order of its list. */
static bool collect_ids(Observer *observer) {
    rc_client_achievement_list_t *list =
        rc_client_create_achievement_list(observer->client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE,
                                          RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    if (list == nullptr) {
        return false;
    }
    size_t count = 0;
    for (uint32_t i = 0; i < list->num_buckets; i++) {
        count += list->buckets[i].num_achievements;
    }
    observer->ids = calloc(count + 1, sizeof *observer->ids);
    for (uint32_t i = 0; observer->ids != nullptr && i < list->num_buckets; i++) {
        const rc_client_achievement_bucket_t *bucket = &list->buckets[i];
        for (uint32_t j = 0; j < bucket->num_achievements; j++) {
            if (bucket->achievements[j]->id < WARNING_ID) {
                observer->ids[observer->id_count++] = bucket->achievements[j]->id;
            }
        }
    }
    rc_client_destroy_achievement_list(list);
    return observer->ids != nullptr;
}

/** Starts to judge the game with a loaded set. */
static void start_watching(Observer *observer) {
    rc_client_user_game_summary_t summary = {0};
    char text[MOTECH_OBSERVER_TEXT_BYTES];
    if (!collect_ids(observer)) {
        wait_for_service(observer, kNoMemory);
        return;
    }
    observer->state = MOTECH_OBSERVER_WATCHING;
    observer->failures = 0;
    observer->reason[0] = 0;
    rc_client_get_user_game_summary(observer->client, &summary);
    motech_text_message(text, sizeof text, "Casual Mode, %u of %u",
                        summary.num_unlocked_achievements, summary.num_core_achievements);
    (void)notify(observer, MOTECH_OBSERVER_NOTICE_READY, observer->account.player, text);
}

/** Acts on the end of a load. */
static void on_loaded(int result, const char *error, [[maybe_unused]] rc_client_t *client,
                      void *context) {
    Observer *observer = context;
    if (observer->closing || observer->state != MOTECH_OBSERVER_LOADING) {
        return;
    }
    const char *why = error != nullptr ? error : rc_error_str(result);
    if (result == RC_OK) {
        start_watching(observer);
    } else if (result == RC_NO_GAME_LOADED) {
        observer->state = MOTECH_OBSERVER_NO_SET;
        motech_text_message(observer->reason, sizeof observer->reason, "%s", why);
    } else {
        wait_for_service(observer, why); /* a refused token shows with the next sign in */
    }
}

/** Starts to load the set of the content. */
static void begin_load(Observer *observer) {
    observer->state = MOTECH_OBSERVER_LOADING;
    drop_set(observer);
    (void)rc_client_begin_load_game(observer->client, observer->content, on_loaded, observer);
}

/** Takes the player and the token that the service names. */
static bool take_account(Observer *observer) {
    const rc_client_user_t *user = rc_client_get_user_info(observer->client);
    if (user == nullptr) {
        return false;
    }
    const MoTechRaAccount before = observer->account;
    const bool plain = motech_ra_plain(user->username, sizeof observer->account.player) &&
                       motech_ra_plain(user->token, sizeof observer->account.token);
    if (!plain) {
        return false;
    }
    observer->account = (MoTechRaAccount){0};
    const bool copied =
        motech_ra_copy(observer->account.player, sizeof observer->account.player, user->username) &&
        motech_ra_copy(observer->account.token, sizeof observer->account.token, user->token);
    if (memcmp(&before, &observer->account, sizeof before) != 0) {
        tell_account(observer, true);
    }
    return copied;
}

/** Acts on the end of a sign in. */
static void on_signed_in(int result, const char *error, [[maybe_unused]] rc_client_t *client,
                         void *context) {
    Observer *observer = context;
    observer->signing_in = false;
    if (observer->closing || observer->state != MOTECH_OBSERVER_SIGNING_IN) {
        return;
    }
    const char *why = error != nullptr ? error : rc_error_str(result);
    if (result == RC_OK && take_account(observer)) {
        begin_load(observer);
    } else if (observer->by_token && !refused_player(observer, result)) {
        wait_for_service(observer, why);
    } else {
        const bool stored = observer->by_token;
        refuse_account(observer, why);
        if (stored) {
            tell_account(observer, true); /* the account is empty, so this deletes the stored one */
        }
    }
}

/** Signs in with the stored token. */
static void begin_token(Observer *observer) {
    observer->state = MOTECH_OBSERVER_SIGNING_IN;
    observer->by_token = true;
    observer->signing_in = true;
    (void)rc_client_begin_login_with_token(observer->client, observer->account.player,
                                           observer->account.token, on_signed_in, observer);
}

/* ---- the messages of the worker ---- */

/** Hands an answer to the request of rcheevos that waits for it. */
static void answer_call(Observer *observer, const MoTechRaMessage *message) {
    const MoTechRetroAchievementsResponse *response = &message->response;
    const rc_api_server_response_t none = {kNoAnswer, strlen(kNoAnswer),
                                           RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR};
    const rc_api_server_response_t given = {response->body, response->size, response->status};
    const rc_api_server_response_t answer = response->status > 0 ? given : none;
    observer->last_status = response->status;
    message->callback(&answer, message->callback_data);
}

/** Tells the player that the service refused an unlock. */
static void on_refused(Observer *observer, const MoTechRaMessage *message) {
    const uint32_t id = message->unlock.id;
    const rc_client_achievement_t *achievement =
        rc_client_get_achievement_info(observer->client, id);
    const char *title = achievement != nullptr ? achievement->title : "";
    notify(observer, MOTECH_OBSERVER_NOTICE_REFUSED, title, message->reason)->id = id;
}

/** Acts on one message of the worker. */
static void on_message(Observer *observer, const MoTechRaMessage *message) {
    if (message->kind == MOTECH_RA_CALL) {
        answer_call(observer, message);
    } else if (message->kind == MOTECH_RA_UNLOCK) {
        on_refused(observer, message);
    } else if (message->kind == MOTECH_RA_DISK_FAILED) {
        char text[MOTECH_OBSERVER_TEXT_BYTES];
        motech_text_message(text, sizeof text, "A file could not be written: %s", message->reason);
        (void)notify(observer, MOTECH_OBSERVER_NOTICE_MESSAGE, "", text);
    } else if (strcmp(message->account.token, observer->account.token) == 0) {
        refuse_account(observer, message->reason[0] != 0 ? message->reason : "Sign in again");
    }
}

/** Takes one message of the worker, so that no frame does the work of several, and starts a try
 * that is due. */
static void pump(Observer *observer) {
    MoTechRaMessage *message = motech_ra_worker_take(observer->worker);
    if (message != nullptr) {
        on_message(observer, message);
        motech_ra_message_free(message);
    }
    const bool waits = observer->state == MOTECH_OBSERVER_WAITING && !observer->signing_in;
    if (waits && motech_ra_clock_ms() >= observer->retry_ms) {
        if (rc_client_get_user_info(observer->client) != nullptr) {
            begin_load(observer);
        } else {
            begin_token(observer);
        }
    }
}

/* ---- the table ---- */

/** Fills sign_in of the table. */
static int observer_sign_in(void *self, const char *player, const char *password) {
    Observer *observer = self;
    const bool named = motech_ra_plain(player, sizeof observer->account.player);
    if (!named || password == nullptr || password[0] == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (observer->state != MOTECH_OBSERVER_SIGNED_OUT) {
        return MOTECH_ERR_EXISTS;
    }
    if (observer->signing_in) {
        return MOTECH_ERR_FULL;
    }
    observer->state = MOTECH_OBSERVER_SIGNING_IN;
    observer->reason[0] = 0;
    observer->by_token = false;
    observer->signing_in = true;
    (void)rc_client_begin_login_with_password(observer->client, player, password, on_signed_in,
                                              observer);
    return MOTECH_OK;
}

/** Fills sign_out of the table. */
static void observer_sign_out(void *self) {
    Observer *observer = self;
    leave_account(observer);
    tell_account(observer, true);
}

/** Fills idle of the table. */
static void observer_idle(void *self) {
    Observer *observer = self;
    pump(observer);
    rc_client_idle(observer->client);
}

/** Fills frame of the table. */
static void observer_frame(void *self) {
    Observer *observer = self;
    pump(observer);
    if (observer->cheats || observer->state != MOTECH_OBSERVER_WATCHING) {
        rc_client_idle(observer->client);
    } else {
        rc_client_do_frame(observer->client);
    }
}

/** Fills cheats of the table. */
static void observer_cheats(void *self, bool active) {
    Observer *observer = self;
    if (observer->cheats && !active) {
        rc_client_reset(observer->client);
    }
    observer->cheats = active;
}

/** Fills status of the table. */
static void observer_status(void *self, MoTechObserverStatus *out) {
    const Observer *observer = self;
    rc_client_user_game_summary_t summary = {0};
    *out = (MoTechObserverStatus){.state = observer->state, .cheats = observer->cheats};
    memcpy(out->player, observer->account.player, sizeof out->player);
    memcpy(out->reason, observer->reason, sizeof out->reason);
    motech_ra_worker_status(observer->worker, &out->unsent, &out->online);
    if (observer->state == MOTECH_OBSERVER_WATCHING) {
        rc_client_get_user_game_summary(observer->client, &summary);
        out->total = summary.num_core_achievements;
        out->unlocked = summary.num_unlocked_achievements;
        out->unsupported = summary.num_unsupported_achievements;
    }
}

/** Fills take_notice of the table. */
static bool observer_take_notice(void *self, MoTechObserverNotice *out) {
    Observer *observer = self;
    if (observer->notice_count == 0) {
        return false;
    }
    *out = observer->notices[observer->notice_first];
    observer->notice_first = (observer->notice_first + 1) % NOTICES;
    observer->notice_count--;
    return true;
}

/** Fills entry_at of the table. */
static bool observer_entry_at(void *self, size_t index, MoTechObserverEntry *out) {
    const Observer *observer = self;
    if (index >= observer->id_count) {
        return false;
    }
    const rc_client_achievement_t *achievement =
        rc_client_get_achievement_info(observer->client, observer->ids[index]);
    if (achievement == nullptr) {
        return false;
    }
    *out = (MoTechObserverEntry){.id = achievement->id,
                                 .points = achievement->points,
                                 .unlocked = achievement->unlocked != 0,
                                 .supported =
                                     achievement->state != RC_CLIENT_ACHIEVEMENT_STATE_DISABLED,
                                 .when = (int64_t)achievement->unlock_time};
    motech_text_message(out->title, sizeof out->title, "%s", achievement->title);
    motech_text_message(out->goal, sizeof out->goal, "%s", achievement->description);
    picture_of(achievement, out->picture, sizeof out->picture);
    return true;
}

/** Fills missing_at of the table. */
static bool observer_missing_at(void *self, size_t index, uint32_t *address) {
    const Observer *observer = self;
    if (index >= observer->missing_count) {
        return false;
    }
    *address = observer->missing[index];
    return true;
}

/** Frees what an observer holds. The worker has no thread any more. */
static void free_observer(Observer *observer) {
    if (observer->client != nullptr) {
        rc_client_destroy(observer->client);
    }
    if (observer->worker != nullptr) {
        motech_ra_worker_free(observer->worker);
    }
    if (observer->own_http) {
        motech_ra_system_http_close(&observer->http);
    }
    free(observer->ids);
    motech_ra_wipe(observer, sizeof *observer);
    free(observer);
}

/** Fills close of the table. Every request gets its answer, since rcheevos frees memory with it. */
static void observer_close(void *self) {
    Observer *observer = self;
    observer->closing = true;
    motech_ra_worker_stop(observer->worker);
    MoTechRaMessage *message = nullptr;
    while ((message = motech_ra_worker_take(observer->worker)) != nullptr) {
        if (message->kind == MOTECH_RA_CALL) {
            answer_call(observer, message);
        }
        motech_ra_message_free(message);
    }
    free_observer(observer);
}

/* ---- opening ---- */

/** Tells whether a name can stand in the header that tells the service who asks. */
static bool name_ok(const char *name) {
    static const char *const allowed =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-_";
    if (name == nullptr) {
        return false;
    }
    const size_t size = strlen(name);
    return size > 0 && size < MOTECH_OBSERVER_NAME_BYTES && strspn(name, allowed) == size;
}

/** Tells whether the texts of a setup are usable. */
static bool texts_ok(const MoTechObserverSetup *setup) {
    const char *hash = setup->content_hash;
    if (!name_ok(setup->client) || !name_ok(setup->version) || hash == nullptr) {
        return false;
    }
    const bool hashed = strlen(hash) == MOTECH_RA_HASH_BYTES - 1 &&
                        strspn(hash, kHexDigits) == MOTECH_RA_HASH_BYTES - 1;
    return hashed && setup->folder != nullptr && setup->folder[0] != 0;
}

/** Tells whether a file system has every function that the plugin calls. */
static bool fs_ok(const MoTechFs *fs) {
    const bool reads = fs->kind != nullptr && fs->read != nullptr;
    const bool writes = fs->mkdir != nullptr && fs->write_private != nullptr;
    return reads && writes && fs->remove_all != nullptr;
}

/** Checks a setup and its tables. */
static int check_setup(const MoTechObserverSetup *setup) {
    if (setup == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int status =
        motech_table_check(&setup->table, MOTECH_TABLE_BYTES_THROUGH(MoTechObserverSetup, memory));
    if (status != MOTECH_OK) {
        return status;
    }
    if (!texts_ok(setup) || setup->fs == nullptr || setup->memory == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    status = motech_table_check(&setup->memory->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechMemoryPeek, read));
    if (status != MOTECH_OK) {
        return status;
    }
    return setup->memory->read != nullptr && fs_ok(setup->fs) ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Checks the table of an HTTPS client. */
static int check_http(const MoTechRetroAchievementsHttp *http) {
    if (http == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const int status = motech_table_check(
        &http->table, MOTECH_TABLE_BYTES_THROUGH(MoTechRetroAchievementsHttp, cancel));
    if (status != MOTECH_OK) {
        return status;
    }
    return http->send != nullptr && http->cancel != nullptr ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Makes the client of rcheevos in Casual Mode. No other line of the plugin touches the mode. */
static bool open_client(Observer *observer) {
    observer->client = rc_client_create(read_memory, call_server);
    if (observer->client == nullptr) {
        return false;
    }
    rc_client_set_hardcore_enabled(observer->client, 0);
    rc_client_set_userdata(observer->client, observer);
    rc_client_set_event_handler(observer->client, on_event);
    observer->client->callbacks.can_submit_achievement_unlock = take_unlock;
    return true;
}

/** Reads the files and starts the worker with them. */
static int open_worker(Observer *observer, const MoTechObserverSetup *setup) {
    MoTechRaWorkerSetup work = {.http = observer->http};
    char clause[MOTECH_OBSERVER_NAME_BYTES];
    memcpy(work.content, observer->content, sizeof work.content);
    (void)rc_client_get_user_agent_clause(observer->client, clause, sizeof clause);
    int status = motech_text_format(work.agent, sizeof work.agent, "%s/%s (%s) %s", setup->client,
                                    setup->version, motech_ra_system_name(), clause);
    if (status == MOTECH_OK) {
        status = motech_ra_store_open(&work.store, setup->fs, setup->folder, observer->content);
    }
    if (status == MOTECH_OK) {
        status = motech_ra_store_read_account(&work.store, &observer->account);
    }
    if (status == MOTECH_OK) {
        status = motech_ra_store_read_ledger(&work.store, &work.ledger);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    observer->worker = motech_ra_worker_start(&work);
    if (observer->worker == nullptr) {
        motech_ra_ledger_free(&work.ledger);
        return MOTECH_ERR_NOMEM;
    }
    return MOTECH_OK;
}

/** Opens an observer on a client that it owns or borrows. A refusal leaves the client alone. */
static int open_observer(const MoTechObserverSetup *setup, const MoTechRetroAchievementsHttp *http,
                         Observer **out) {
    Observer *observer = calloc(1, sizeof *observer);
    if (observer == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    observer->memory = *setup->memory;
    observer->http = *http;
    for (size_t i = 0; i + 1 < sizeof observer->content; i++) {
        const char c = setup->content_hash[i];
        const bool upper = c >= 'A' && c <= 'F';
        observer->content[i] = (char)(upper ? c - 'A' + 'a' : c);
    }
    const int status = open_client(observer) ? open_worker(observer, setup) : MOTECH_ERR_NOMEM;
    if (status != MOTECH_OK) {
        free_observer(observer);
        return status;
    }
    if (observer->account.player[0] != 0) {
        tell_account(observer, false);
        begin_token(observer);
    }
    *out = observer;
    return MOTECH_OK;
}

/** Fills the table of an open observer. */
static MoTechAchievementObserver table_of(Observer *observer) {
    return (MoTechAchievementObserver){.table = MOTECH_TABLE_HEADER(MoTechAchievementObserver),
                                       .self = observer,
                                       .name = "RetroAchievements",
                                       .sign_in = observer_sign_in,
                                       .sign_out = observer_sign_out,
                                       .frame = observer_frame,
                                       .idle = observer_idle,
                                       .cheats = observer_cheats,
                                       .status = observer_status,
                                       .take_notice = observer_take_notice,
                                       .entry_at = observer_entry_at,
                                       .missing_at = observer_missing_at,
                                       .close = observer_close};
}

int motech_retroachievements_open_with(const MoTechObserverSetup *setup,
                                       const MoTechRetroAchievementsHttp *http,
                                       MoTechAchievementObserver *out) {
    int status = out != nullptr ? check_setup(setup) : MOTECH_ERR_INVALID;
    if (status == MOTECH_OK) {
        status = check_http(http);
    }
    Observer *observer = nullptr;
    if (status == MOTECH_OK) {
        status = open_observer(setup, http, &observer);
    }
    if (status == MOTECH_OK) {
        *out = table_of(observer);
    }
    return status;
}

int motech_retroachievements_open(const MoTechObserverSetup *setup,
                                  MoTechAchievementObserver *out) {
    MoTechRetroAchievementsHttp http = {0};
    int status = out != nullptr ? check_setup(setup) : MOTECH_ERR_INVALID;
    if (status == MOTECH_OK) {
        status = motech_ra_system_http_open(&http);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    Observer *observer = nullptr;
    status = open_observer(setup, &http, &observer);
    if (status != MOTECH_OK) {
        motech_ra_system_http_close(&http);
        return status;
    }
    observer->own_http = true;
    *out = table_of(observer);
    return MOTECH_OK;
}
