#include "store.h"

#include <stdlib.h>
#include <string.h>

#include "motech/json.h"
#include "motech/text.h"

/** The schema member of a sign in file. */
static const char *const kSchema = "motech.retroachievements.account/1";

/** The most bytes of a sign in file, and as many nodes. */
static constexpr size_t ACCOUNT_MAX = 1024;

void motech_ra_wipe(void *bytes, size_t size) {
    volatile unsigned char *at = bytes;
    for (size_t i = 0; i < size; i++) {
        at[i] = 0;
    }
}

int motech_ra_store_open(MoTechRaStore *store, const MoTechFs *fs, const char *folder,
                         const char *content) {
    *store = (MoTechRaStore){.fs = fs};
    int status = motech_text_format(store->account, sizeof store->account,
                                    "%s/retroachievements.json", folder);
    if (status == MOTECH_OK) {
        status = motech_text_format(store->ledger, sizeof store->ledger,
                                    "%s/retroachievements-unlocks.json", folder);
    }
    if (status == MOTECH_OK) {
        status = motech_text_format(store->set, sizeof store->set,
                                    "%s/retroachievements-set-%s.json", folder, content);
    }
    return status == MOTECH_OK ? motech_fs_mkdirs(fs, folder) : MOTECH_ERR_INVALID;
}

/** Reads the members of a sign in file. */
static int parse_account(const char *text, size_t size, MoTechRaAccount *account) {
    static const char *const names[] = {"schema", "player", "token"};
    static constexpr size_t count = sizeof names / sizeof names[0];
    static const MoTechJsonMembers members = {names, count, count};
    MoTechJsonNode nodes[ACCOUNT_MAX];
    MoTechJson json = {0};
    char schema[MOTECH_OBSERVER_NAME_BYTES];
    const int status = motech_json_read(text, size, (MoTechJsonRoom){nodes, ACCOUNT_MAX}, &json);
    if (status != MOTECH_OK) {
        return status;
    }
    const uint32_t named = motech_json_member(&json, 0, "schema");
    const uint32_t player = motech_json_member(&json, 0, "player");
    const uint32_t token = motech_json_member(&json, 0, "token");
    if (!motech_json_has_only(&json, 0, &members) ||
        !motech_json_text(&json, named, schema, sizeof schema)) {
        return MOTECH_ERR_FORMAT;
    }
    const bool read = motech_json_text(&json, player, account->player, sizeof account->player) &&
                      motech_json_text(&json, token, account->token, sizeof account->token);
    return read && strcmp(schema, kSchema) == 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_ra_store_read_account(const MoTechRaStore *store, MoTechRaAccount *account) {
    void *text = nullptr;
    size_t size = 0;
    *account = (MoTechRaAccount){0};
    int status = store->fs->read(store->fs->self, store->account, ACCOUNT_MAX, &text, &size);
    if (status == MOTECH_ERR_NOT_FOUND) {
        return MOTECH_OK;
    }
    if (status == MOTECH_OK) {
        status = parse_account(text, size, account);
        motech_ra_wipe(text, size);
        free(text);
    }
    if (status != MOTECH_OK) {
        motech_ra_wipe(account, sizeof *account);
    }
    return status;
}

int motech_ra_store_write_account(const MoTechRaStore *store, const MoTechRaAccount *account) {
    if (account->player[0] == 0) {
        return store->fs->remove_all(store->fs->self, store->account);
    }
    char text[ACCOUNT_MAX];
    int status = motech_text_format(text, sizeof text,
                                    "{\"schema\":\"%s\",\"player\":\"%s\",\"token\":\"%s\"}\n",
                                    kSchema, account->player, account->token);
    if (status == MOTECH_OK) {
        status = store->fs->write_private(store->fs->self, store->account, text, strlen(text));
    }
    motech_ra_wipe(text, sizeof text);
    return status;
}

int motech_ra_store_read_ledger(const MoTechRaStore *store, MoTechRaLedger *ledger) {
    void *text = nullptr;
    size_t size = 0;
    int status = store->fs->read(store->fs->self, store->ledger, MOTECH_RA_FILE_MAX, &text, &size);
    if (status == MOTECH_ERR_NOT_FOUND) {
        return MOTECH_OK;
    }
    if (status == MOTECH_OK) {
        status = motech_ra_ledger_read(ledger, text, size);
        free(text);
    }
    return status;
}

int motech_ra_store_write_ledger(const MoTechRaStore *store, const MoTechRaLedger *ledger) {
    char *text = motech_ra_ledger_text(ledger);
    if (text == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const int status = store->fs->write_private(store->fs->self, store->ledger, text, strlen(text));
    free(text);
    return status;
}

int motech_ra_store_read_set(const MoTechRaStore *store, char **text, size_t *size) {
    void *bytes = nullptr;
    const int status =
        store->fs->read(store->fs->self, store->set, MOTECH_RA_FILE_MAX, &bytes, size);
    *text = status == MOTECH_OK ? bytes : nullptr;
    return status;
}

int motech_ra_store_write_set(const MoTechRaStore *store, const char *text, size_t size) {
    return store->fs->write_private(store->fs->self, store->set, text, size);
}
