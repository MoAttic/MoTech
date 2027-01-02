#include "motech/extract_packs.h"

#include <string.h>

#include "extract_internal.h"
#include "motech/text.h"

static const char k_dots[] = "...";

/** Tells whether a screen still takes rows. */
static bool open_list(const MoTechExtractScreen *screen) {
    return motech_extract_live(screen) && screen->phase < MOTECH_EXTRACT_COMPLETE;
}

/** Ends the active row and takes the next one. The caller checked that the list has room. */
static char *next_row(MoTechExtractScreen *screen, MoTechExtractRow kind) {
    motech_extract_finish_row(screen);
    size_t at = screen->rom_count++;
    if (screen->rom_slots < screen->rom_count) {
        screen->rom_slots = screen->rom_count;
    }
    screen->rows[at] = kind;
    return screen->roms[at];
}

/** Appends a row of a word and a text when a slot is free. */
static int add_done(MoTechExtractScreen *screen, const char *verb, const char *text) {
    if (!open_list(screen) || !motech_extract_printable(text)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->rom_count >= screen->rom_slots) {
        return MOTECH_ERR_FULL;
    }
    motech_text_message(next_row(screen, MOTECH_EXTRACT_ROW_OK), MOTECH_EXTRACT_TEXT_CAP, "%s %s",
                        verb, text);
    return MOTECH_OK;
}

int motech_extract_screen_add_checked(MoTechExtractScreen *screen, const char *what) {
    return add_done(screen, "Checked", what);
}

int motech_extract_screen_add_kept(MoTechExtractScreen *screen, const char *rom) {
    return add_done(screen, "Kept", rom);
}

/** Tells whether the counts of a failure fit its fault and its paths. */
static bool counts_ok(const MoTechExtractFailure *f) {
    size_t files = f->missing + f->corrupt;
    if (f->fault == MOTECH_EXTRACT_FAULT_FILES) {
        return f->item_count > 0 && f->item_count <= files && f->reason == nullptr;
    }
    bool whole = f->fault == MOTECH_EXTRACT_FAULT_PACK_MISSING ||
                 f->fault == MOTECH_EXTRACT_FAULT_PACK_CORRUPT;
    return whole && files == 0 && f->item_count <= 1;
}

/** Tells whether every text of a failure can be drawn. */
static bool failure_ok(const MoTechExtractFailure *f) {
    if (f == nullptr || !motech_extract_printable(f->pack) || !counts_ok(f)) {
        return false;
    }
    if (f->rom != nullptr && !motech_extract_printable(f->rom)) {
        return false;
    }
    if (f->reason != nullptr && !motech_extract_printable(f->reason)) {
        return false;
    }
    if (f->item_count > 0 && f->items == nullptr) {
        return false;
    }
    for (size_t i = 0; i < f->item_count; i++) {
        if (!motech_extract_printable(f->items[i])) {
            return false;
        }
    }
    return true;
}

/** Writes what is wrong with a pack. */
static void write_fault(char *out, const MoTechExtractFailure *f) {
    if (f->fault != MOTECH_EXTRACT_FAULT_FILES) {
        bool gone = f->fault == MOTECH_EXTRACT_FAULT_PACK_MISSING;
        const char *words = gone ? "pack missing" : "pack corrupt";
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s",
                            f->reason != nullptr ? f->reason : words);
        return;
    }
    size_t first = f->missing > 0 ? f->missing : f->corrupt;
    const char *noun = first == 1 ? "file" : "files";
    const char *word = f->missing > 0 ? "missing" : "corrupt";
    if (f->missing > 0 && f->corrupt > 0) {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%zu %s missing, %zu corrupt", first,
                            noun, f->corrupt);
    } else {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%zu %s %s", first, noun, word);
    }
}

/** Writes a path, of a long one its last folders after three dots. */
static void write_path(char *out, const char *path) {
    size_t length = strlen(path);
    if (length <= MOTECH_EXTRACT_PATH_CHARS) {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s", path);
        return;
    }
    const char *end = path + length - (MOTECH_EXTRACT_PATH_CHARS - (sizeof k_dots - 1));
    const char *folder = strchr(end, '/');
    motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s%s", k_dots,
                        folder != nullptr ? folder : end);
}

int motech_extract_screen_add_repair(MoTechExtractScreen *screen,
                                     const MoTechExtractFailure *failure) {
    if (!open_list(screen) || !failure_ok(failure)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->rom_count >= screen->rom_slots) {
        return MOTECH_ERR_FULL;
    }
    char fault[MOTECH_EXTRACT_TEXT_CAP];
    write_fault(fault, failure);
    motech_text_message(next_row(screen, MOTECH_EXTRACT_ROW_REPAIR), MOTECH_EXTRACT_TEXT_CAP,
                        "%s: %s", failure->pack, fault);
    return MOTECH_OK;
}

/** Appends the paths of a failure in at most room rows, the last of which may count the rest. */
static void add_paths(MoTechExtractScreen *screen, const MoTechExtractFailure *f, size_t room) {
    size_t files = f->missing + f->corrupt;
    size_t total = files > 0 ? files : f->item_count;
    size_t named = f->item_count;
    bool all = total <= room && named == total;
    if (room == 0) {
        return;
    }
    if (!all && named > room - 1) {
        named = room - 1;
    }
    for (size_t i = 0; i < named; i++) {
        write_path(next_row(screen, MOTECH_EXTRACT_ROW_DETAIL), f->items[i]);
    }
    if (!all) {
        motech_text_message(next_row(screen, MOTECH_EXTRACT_ROW_DETAIL), MOTECH_EXTRACT_TEXT_CAP,
                            "and %zu more", total - named);
    }
}

/** Appends a text to a list that commas part. What does not fit ends in three dots. */
static void join(char *list, const char *text) {
    char joined[MOTECH_EXTRACT_TEXT_CAP];
    motech_text_message(joined, sizeof joined, "%s%s%s", list, list[0] != '\0' ? ", " : "", text);
    memcpy(list, joined, sizeof joined);
}

/** Remembers the names of a failure for the line under the bar and the row of the ROMs. */
static void note_failure(MoTechExtractScreen *screen, const MoTechExtractFailure *f) {
    if (f->essential && screen->required[0] == '\0') {
        motech_text_message(screen->required, sizeof screen->required, "%s", f->pack);
    }
    if (screen->failures > 0) {
        join(screen->without, screen->last_without);
    }
    motech_text_message(screen->last_without, sizeof screen->last_without, "%s", f->pack);
    if (f->rom != nullptr) {
        join(screen->lost_roms, f->rom);
    }
    screen->failures++;
}

int motech_extract_screen_add_failure(MoTechExtractScreen *screen,
                                      const MoTechExtractFailure *failure) {
    if (!open_list(screen) || !failure_ok(failure)) {
        return MOTECH_ERR_INVALID;
    }
    note_failure(screen, failure);
    size_t rows = MOTECH_EXTRACT_MAX_ROMS - 1; /* one stays for the ROMs not found */
    if (screen->rom_count >= rows) {
        return MOTECH_OK;
    }
    char fault[MOTECH_EXTRACT_TEXT_CAP];
    write_fault(fault, failure);
    motech_text_message(next_row(screen, MOTECH_EXTRACT_ROW_FAILED), MOTECH_EXTRACT_TEXT_CAP,
                        "Failed %s: %s", failure->pack, fault);
    size_t room = rows - screen->rom_count;
    add_paths(screen, failure, room < MOTECH_EXTRACT_MAX_ITEMS ? room : MOTECH_EXTRACT_MAX_ITEMS);
    return MOTECH_OK;
}

/** Writes what happens next under the bar. */
static void write_outcome(MoTechExtractScreen *screen) {
    char *out = screen->status;
    if (screen->required[0] != '\0') {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "Stopped. %s is required to play",
                            screen->required);
    } else if (screen->failures > 1) {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "Starts without %s and %s",
                            screen->without, screen->last_without);
    } else {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "Starts without %s",
                            screen->last_without);
    }
}

int motech_extract_screen_stop(MoTechExtractScreen *screen) {
    if (!open_list(screen) || screen->failures == 0) {
        return MOTECH_ERR_INVALID;
    }
    motech_extract_finish_row(screen);
    if (screen->lost_roms[0] != '\0' && screen->rom_count < MOTECH_EXTRACT_MAX_ROMS) {
        motech_text_message(next_row(screen, MOTECH_EXTRACT_ROW_DETAIL), MOTECH_EXTRACT_TEXT_CAP,
                            "No ROM found: %s", screen->lost_roms);
    }
    write_outcome(screen);
    if (screen->required[0] == '\0') {
        screen->fraction = 1.0f;
    }
    screen->phase = MOTECH_EXTRACT_COMPLETE;
    return MOTECH_OK;
}

int motech_extract_screen_pass(MoTechExtractScreen *screen) {
    if (!open_list(screen) || screen->phase == MOTECH_EXTRACT_PAUSE || screen->failures > 0) {
        return MOTECH_ERR_INVALID;
    }
    motech_text_message(screen->status, MOTECH_EXTRACT_TEXT_CAP, "All files found. No ROM needed");
    screen->settled = true;
    screen->fraction = 1.0f;
    return MOTECH_OK;
}
