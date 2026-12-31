#include "worker.h"

#include <rc_api_runtime.h>
#include <rc_api_user.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "motech/text.h"
#include "thread.h"

/** The HTTP answers that the worker tells apart. */
enum {
    HTTP_OK = 200,
    HTTP_UNAUTHORIZED = 401,
    HTTP_FORBIDDEN = 403,
    HTTP_TOO_MANY = 429,
    HTTP_SERVER_FAULT = 500
};

/** A list of messages, the oldest first. */
typedef struct Queue {
    MoTechRaMessage *first;
    MoTechRaMessage *last;
} Queue;

/** The members above the line belong to both threads and need the lock. Those below it belong to
 * the worker thread alone once it runs. */
struct MoTechRaWorker {
    MoTechRaMonitor *monitor;
    Queue in;
    Queue out;
    uint32_t unsent;
    bool online;
    bool stop;
    /* ---- */
    MoTechRaWorkerSetup setup;
    MoTechRaAccount account;
    bool disk_failed;
    MoTechRaThread *thread;
};

/** What the service said about an unlock. */
typedef enum Verdict { VERDICT_SENT, VERDICT_RETRY, VERDICT_REFUSED, VERDICT_SIGNED_OUT } Verdict;

/* ---- messages ---- */

MoTechRaMessage *motech_ra_message(MoTechRaKind kind) {
    MoTechRaMessage *message = calloc(1, sizeof *message);
    if (message != nullptr) {
        message->kind = kind;
    }
    return message;
}

void motech_ra_message_free(MoTechRaMessage *message) {
    if (message->body != nullptr) {
        motech_ra_wipe(message->body, strlen(message->body)); /* it can hold a password */
    }
    if (message->response.body != nullptr) {
        motech_ra_wipe(message->response.body, message->response.size); /* or a token */
    }
    free(message->url);
    free(message->body);
    free(message->content_type);
    free(message->response.body);
    motech_ra_wipe(message, sizeof *message);
    free(message);
}

/** Adds a message to the end of a list. */
static void push(Queue *queue, MoTechRaMessage *message) {
    message->next = nullptr;
    if (queue->last != nullptr) {
        queue->last->next = message;
    } else {
        queue->first = message;
    }
    queue->last = message;
}

/** Takes the first message of a list, or returns nullptr. */
static MoTechRaMessage *pop(Queue *queue) {
    MoTechRaMessage *message = queue->first;
    if (message != nullptr) {
        queue->first = message->next;
        queue->last = queue->first != nullptr ? queue->last : nullptr;
        message->next = nullptr;
    }
    return message;
}

void motech_ra_worker_give(MoTechRaWorker *worker, MoTechRaMessage *message) {
    motech_ra_enter(worker->monitor);
    push(&worker->in, message);
    motech_ra_wake(worker->monitor);
    motech_ra_leave(worker->monitor);
}

MoTechRaMessage *motech_ra_worker_take(MoTechRaWorker *worker) {
    motech_ra_enter(worker->monitor);
    MoTechRaMessage *message = pop(&worker->out);
    motech_ra_leave(worker->monitor);
    return message;
}

void motech_ra_worker_status(MoTechRaWorker *worker, uint32_t *unsent, bool *online) {
    motech_ra_enter(worker->monitor);
    *unsent = worker->unsent;
    *online = worker->online;
    motech_ra_leave(worker->monitor);
}

/** Tells the game thread something. */
static void tell(MoTechRaWorker *worker, MoTechRaMessage *message) {
    motech_ra_enter(worker->monitor);
    push(&worker->out, message);
    motech_ra_leave(worker->monitor);
}

/* ---- the disk ---- */

/** Tells the game thread about the first of several failed writes in a row. */
static void note_disk(MoTechRaWorker *worker, int status) {
    const bool failed = status != MOTECH_OK;
    if (failed && !worker->disk_failed) {
        MoTechRaMessage *message = motech_ra_message(MOTECH_RA_DISK_FAILED);
        if (message != nullptr) {
            motech_text_message(message->reason, sizeof message->reason, "%s",
                                motech_status_name(status));
            tell(worker, message);
        }
    }
    worker->disk_failed = failed;
}

/** Counts the unsent unlocks for the game thread. */
static void count_unsent(MoTechRaWorker *worker) {
    const uint32_t unsent = motech_ra_ledger_unsent(&worker->setup.ledger, worker->account.player);
    motech_ra_enter(worker->monitor);
    worker->unsent = unsent;
    motech_ra_leave(worker->monitor);
}

/** Writes the ledger after a change. */
static void keep_ledger(MoTechRaWorker *worker) {
    note_disk(worker, motech_ra_store_write_ledger(&worker->setup.store, &worker->setup.ledger));
    count_unsent(worker);
}

/* ---- requests ---- */

bool motech_ra_unreached(int status) {
    return status <= 0 || status == HTTP_TOO_MANY || status >= HTTP_SERVER_FAULT;
}

/** Ends the text of an answer with a NUL byte, which rcheevos expects. */
static void end_text(MoTechRetroAchievementsResponse *response) {
    char *ended = realloc(response->body, response->size + 1);
    if (ended == nullptr) {
        free(response->body);
        *response = (MoTechRetroAchievementsResponse){0};
        return;
    }
    ended[response->size] = 0;
    response->body = ended;
}

/** Sends one request and waits for its answer. No answer gives the status 0. The service speaks
 * JSON alone, so a page of a hotspot or of a proxy is no answer of it, whatever its status. */
static MoTechRetroAchievementsResponse perform(MoTechRaWorker *worker, const char *url,
                                               const char *body, const char *content_type) {
    MoTechRetroAchievementsResponse response = {0};
    const MoTechRetroAchievementsRequest request = {url, body, content_type, worker->setup.agent};
    const MoTechRetroAchievementsHttp *http = &worker->setup.http;
    if (http->send(http->self, &request, &response) != MOTECH_OK) {
        free(response.body);
        response = (MoTechRetroAchievementsResponse){0};
    }
    end_text(&response);
    if (response.body == nullptr || response.body[0] != '{') {
        free(response.body);
        response = (MoTechRetroAchievementsResponse){0};
    }
    const bool online = !motech_ra_unreached(response.status);
    motech_ra_enter(worker->monitor);
    worker->online = online;
    motech_ra_leave(worker->monitor);
    return response;
}

/** Tells whether a request calls one function of the service. */
static bool calls(const MoTechRaMessage *message, const char *function) {
    static const char lead[] = "r=";
    const char *body = message->body;
    const size_t size = strlen(function);
    if (body == nullptr || strncmp(body, lead, sizeof lead - 1) != 0) {
        return false;
    }
    body += sizeof lead - 1;
    return strncmp(body, function, size) == 0 && body[size] == '&';
}

/** Views an answer as rcheevos takes it. */
static rc_api_server_response_t view(const MoTechRetroAchievementsResponse *response) {
    return (rc_api_server_response_t){response->body, response->size, response->status};
}

/** Keeps a set that rcheevos can read, for a later start without a network. */
static void keep_set(MoTechRaWorker *worker, const MoTechRaMessage *message) {
    rc_api_fetch_game_sets_response_t sets = {0};
    const rc_api_server_response_t answer = view(&message->response);
    const int result = rc_api_process_fetch_game_sets_server_response(&sets, &answer);
    if (result == RC_OK && sets.response.succeeded != 0 && sets.id != 0) {
        note_disk(worker, motech_ra_store_write_set(&worker->setup.store, message->response.body,
                                                    message->response.size));
    }
    rc_api_destroy_fetch_game_sets_response(&sets);
}

/** Adds unlocks that the service named to the ledger as sent. */
static void add_named(MoTechRaWorker *worker, const rc_api_unlock_entry_t *entries,
                      uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        MoTechRaUnlock unlock = {
            .id = entries[i].achievement_id, .when = (int64_t)entries[i].when, .sent = true};
        memcpy(unlock.player, worker->account.player, sizeof unlock.player);
        memcpy(unlock.content, worker->setup.content, sizeof unlock.content);
        /* MOTECH_ERR_EXISTS keeps the one that is held, and without memory only a hint is lost */
        const int status = motech_ra_ledger_add(&worker->setup.ledger, &unlock);
        if (status == MOTECH_ERR_NOMEM) {
            return;
        }
    }
}

/** Puts the unlocks of the ledger in the place of an answer. */
static void answer_session(MoTechRaWorker *worker, MoTechRaMessage *message) {
    char *text = motech_ra_ledger_session(&worker->setup.ledger, worker->account.player,
                                          worker->setup.content, (int64_t)time(nullptr));
    if (text != nullptr) {
        free(message->response.body);
        message->response = (MoTechRetroAchievementsResponse){HTTP_OK, text, strlen(text)};
    }
}

/** Takes the unlocks that the service names at the start of a session. Those it lacks yet stay
 * unlocked for the player too. */
static void keep_session(MoTechRaWorker *worker, MoTechRaMessage *message) {
    rc_api_start_session_response_t session = {0};
    const rc_api_server_response_t answer = view(&message->response);
    const int result = rc_api_process_start_session_server_response(&session, &answer);
    if (result == RC_OK && session.response.succeeded != 0) {
        motech_ra_ledger_forget_sent(&worker->setup.ledger, worker->account.player,
                                     worker->setup.content);
        add_named(worker, session.unlocks, session.num_unlocks);
        add_named(worker, session.hardcore_unlocks, session.num_hardcore_unlocks);
        keep_ledger(worker);
        if (motech_ra_ledger_next(&worker->setup.ledger, worker->account.player) != nullptr) {
            answer_session(worker, message);
        }
    }
    rc_api_destroy_start_session_response(&session);
}

/** Answers a sign in by token from the stored account. */
static void answer_sign_in(const MoTechRaWorker *worker, MoTechRaMessage *message) {
    char text[MOTECH_OBSERVER_TEXT_BYTES + MOTECH_RA_TOKEN_BYTES];
    const int status =
        motech_text_format(text, sizeof text, "{\"Success\":true,\"User\":\"%s\",\"Token\":\"%s\"}",
                           worker->account.player, worker->account.token);
    char *copy = status == MOTECH_OK ? strdup(text) : nullptr;
    motech_ra_wipe(text, sizeof text);
    if (copy != nullptr) {
        free(message->response.body);
        message->response = (MoTechRetroAchievementsResponse){HTTP_OK, copy, strlen(copy)};
    }
}

/** Answers a start without a network from what the last start left on the disk. A sign in with a
 * password always needs the service. */
static void answer_offline(MoTechRaWorker *worker, MoTechRaMessage *message) {
    char *set = nullptr;
    size_t size = 0;
    const bool signed_in = worker->account.player[0] != 0;
    if (!signed_in || motech_ra_store_read_set(&worker->setup.store, &set, &size) != MOTECH_OK) {
        return;
    }
    if (calls(message, "achievementsets")) {
        free(message->response.body);
        message->response = (MoTechRetroAchievementsResponse){HTTP_OK, set, size};
        return;
    }
    free(set);
    if (calls(message, "startsession")) {
        answer_session(worker, message);
    } else if (calls(message, "login2") && strstr(message->body, "&t=") != nullptr) {
        answer_sign_in(worker, message);
    }
}

/** Does a request of rcheevos and sends the answer back. */
static void do_call(MoTechRaWorker *worker, MoTechRaMessage *message, bool stopping) {
    if (!stopping) {
        message->response = perform(worker, message->url, message->body, message->content_type);
        if (motech_ra_unreached(message->response.status)) {
            answer_offline(worker, message);
        } else if (calls(message, "achievementsets")) {
            keep_set(worker, message);
        } else if (calls(message, "startsession")) {
            keep_session(worker, message);
        }
    }
    tell(worker, message);
}

/* ---- unlocks ---- */

/** Judges the answer to an unlock and copies the reason of a refusal. */
static Verdict judge(const MoTechRetroAchievementsResponse *response, char *reason, size_t cap) {
    if (motech_ra_unreached(response->status)) {
        return VERDICT_RETRY;
    }
    if (response->status == HTTP_UNAUTHORIZED || response->status == HTTP_FORBIDDEN) {
        return VERDICT_SIGNED_OUT;
    }
    rc_api_award_achievement_response_t award = {0};
    const rc_api_server_response_t answer = view(response);
    const int result = rc_api_process_award_achievement_server_response(&award, &answer);
    Verdict verdict = VERDICT_RETRY; /* a broken answer says nothing about the unlock */
    if (result == RC_OK) {
        verdict = award.response.succeeded != 0 ? VERDICT_SENT : VERDICT_REFUSED;
    }
    const char *said = award.response.error_message;
    motech_text_message(reason, cap, "%s", said != nullptr ? said : "");
    rc_api_destroy_award_achievement_response(&award);
    return verdict;
}

/** Sends one unlock in Casual Mode with its real age. */
static Verdict send_unlock(MoTechRaWorker *worker, const MoTechRaUnlock *unlock, char *reason,
                           size_t cap) {
    const int64_t age = (int64_t)time(nullptr) - unlock->when;
    const bool aged = age > 0 && age <= UINT32_MAX;
    const rc_api_award_achievement_request_t award = {.username = worker->account.player,
                                                      .api_token = worker->account.token,
                                                      .achievement_id = unlock->id,
                                                      .hardcore = 0,
                                                      .game_hash = unlock->content,
                                                      .seconds_since_unlock =
                                                          aged ? (uint32_t)age : 0};
    rc_api_request_t request = {0};
    Verdict verdict = VERDICT_RETRY;
    if (rc_api_init_award_achievement_request(&request, &award) == RC_OK) {
        MoTechRetroAchievementsResponse response =
            perform(worker, request.url, request.post_data, request.content_type);
        verdict = judge(&response, reason, cap);
        free(response.body);
    }
    rc_api_destroy_request(&request);
    return verdict;
}

/** Forgets an account whose token the service refused and tells the game thread. */
static void lose_session(MoTechRaWorker *worker, MoTechRaMessage *message) {
    message->kind = MOTECH_RA_SESSION_LOST;
    message->account = worker->account;
    motech_ra_wipe(&worker->account, sizeof worker->account);
    note_disk(worker, motech_ra_store_write_account(&worker->setup.store, &worker->account));
    count_unsent(worker);
    tell(worker, message);
}

/** Sends the oldest unlock of the player and acts on what the service says. */
static void send_next(MoTechRaWorker *worker) {
    MoTechRaLedger *ledger = &worker->setup.ledger;
    MoTechRaUnlock *unlock = motech_ra_ledger_next(ledger, worker->account.player);
    MoTechRaMessage *message = motech_ra_message(MOTECH_RA_UNLOCK);
    if (message == nullptr) {
        motech_ra_ledger_failed(ledger, motech_ra_clock_ms());
        return;
    }
    message->unlock = *unlock;
    const Verdict verdict = send_unlock(worker, unlock, message->reason, sizeof message->reason);
    if (verdict == VERDICT_SIGNED_OUT) {
        lose_session(worker, message);
        return;
    }
    if (verdict == VERDICT_REFUSED) {
        motech_ra_ledger_drop(ledger, unlock);
        tell(worker, message);
    } else {
        unlock->sent = verdict == VERDICT_SENT;
        motech_ra_message_free(message);
    }
    if (verdict == VERDICT_RETRY) {
        motech_ra_ledger_failed(ledger, motech_ra_clock_ms());
        return;
    }
    motech_ra_ledger_reached(ledger);
    keep_ledger(worker);
}

/* ---- the thread ---- */

/** Does one message. An unlock is on the disk before anything sends it. */
static void do_message(MoTechRaWorker *worker, MoTechRaMessage *message, bool stopping) {
    if (message->kind == MOTECH_RA_CALL) {
        do_call(worker, message, stopping);
        return;
    }
    if (message->kind == MOTECH_RA_UNLOCK) {
        if (motech_ra_ledger_add(&worker->setup.ledger, &message->unlock) == MOTECH_ERR_NOMEM) {
            note_disk(worker, MOTECH_ERR_NOMEM);
        }
        keep_ledger(worker);
    } else {
        worker->account = message->account;
        motech_ra_ledger_reached(&worker->setup.ledger); /* a new token is worth a try at once */
        if (message->keep) {
            note_disk(worker,
                      motech_ra_store_write_account(&worker->setup.store, &worker->account));
        }
        count_unsent(worker);
    }
    motech_ra_message_free(message);
}

/** Waits for work. Returns a message, or nullptr when an unlock is due or the thread stops. Unlocks
 * that are due go before requests, so the service knows them before it starts a session. */
static MoTechRaMessage *next_work(MoTechRaWorker *worker, bool *stopping) {
    MoTechRaMessage *message = nullptr;
    motech_ra_enter(worker->monitor);
    for (;;) {
        *stopping = worker->stop;
        const int64_t wait = motech_ra_ledger_wait_ms(&worker->setup.ledger, worker->account.player,
                                                      motech_ra_clock_ms());
        const MoTechRaMessage *first = worker->in.first;
        const bool request = first != nullptr && first->kind == MOTECH_RA_CALL;
        const bool may_send = first == nullptr || request;
        const bool due = wait == 0 && !*stopping;
        if (due && may_send) {
            break;
        }
        message = pop(&worker->in);
        if (message != nullptr || *stopping) {
            break;
        }
        motech_ra_wait(worker->monitor, wait);
    }
    motech_ra_leave(worker->monitor);
    return message;
}

/** Works until the worker stops and nothing is left to write. */
static void worker_main(void *context) {
    MoTechRaWorker *worker = context;
    for (;;) {
        bool stopping = false;
        MoTechRaMessage *message = next_work(worker, &stopping);
        if (message != nullptr) {
            do_message(worker, message, stopping);
        } else if (stopping) {
            return;
        } else {
            send_next(worker);
        }
    }
}

MoTechRaWorker *motech_ra_worker_start(const MoTechRaWorkerSetup *setup) {
    MoTechRaWorker *worker = calloc(1, sizeof *worker);
    if (worker == nullptr) {
        return nullptr;
    }
    worker->setup = *setup;
    worker->monitor = motech_ra_monitor_create();
    if (worker->monitor != nullptr) {
        worker->thread = motech_ra_thread_start(worker_main, worker);
    }
    if (worker->thread == nullptr) {
        motech_ra_monitor_destroy(worker->monitor);
        free(worker);
        return nullptr;
    }
    return worker;
}

void motech_ra_worker_stop(MoTechRaWorker *worker) {
    motech_ra_enter(worker->monitor);
    worker->stop = true;
    motech_ra_wake(worker->monitor);
    motech_ra_leave(worker->monitor);
    worker->setup.http.cancel(worker->setup.http.self);
    motech_ra_thread_join(worker->thread);
    worker->thread = nullptr;
}

void motech_ra_worker_free(MoTechRaWorker *worker) {
    MoTechRaMessage *message = nullptr;
    while ((message = pop(&worker->out)) != nullptr) {
        motech_ra_message_free(message);
    }
    motech_ra_ledger_free(&worker->setup.ledger);
    motech_ra_monitor_destroy(worker->monitor);
    motech_ra_wipe(worker, sizeof *worker);
    free(worker);
}
