#include "motech/installer.h"

#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/text.h"

/** The buttons while a player browses, from left to right. */
enum { BROWSE_CHECK = 0, BROWSE_ALL, BROWSE_CLOSE };
/** The buttons while a player chooses, from left to right. */
enum { REVIEW_INSTALL = 0, REVIEW_BACK, REVIEW_CLOSE };
/** The buttons at the end, from left to right. */
enum { REPORT_MORE = 0, REPORT_CLOSE };

/* The fraction that shows no bar. */
constexpr float NO_BAR = -1.0f;

static const char k_close[] = "Close";
static const char k_cancel[] = "Cancel";

/** What the panel says and offers in a phase. */
typedef struct Page {
    const char *title;
    const char *buttons[MOTECH_INSET_MAX_BUTTONS];
    size_t button_count;
} Page;

static const Page k_pages[] = {
    [MOTECH_INSTALLER_BROWSE] = {"Add Content", {"Check marked files", "Mark all", k_close}, 3},
    [MOTECH_INSTALLER_CHECK] = {"Checking Files", {k_cancel}, 1},
    [MOTECH_INSTALLER_REVIEW] = {"Choose What to Install", {"Install", "Back", k_close}, 3},
    [MOTECH_INSTALLER_RUN] = {"Installing", {k_cancel}, 1},
    [MOTECH_INSTALLER_REPORT] = {"Done", {"Add more", k_close}, 2},
};

/** What a row says of a state, and what an install of it is called. */
typedef struct Words {
    const char *state;
    const char *action;
} Words;

static const Words k_words[MOTECH_ROM_STATE_COUNT] = {
    [MOTECH_ROM_WAITING] = {"", nullptr},
    [MOTECH_ROM_NEW] = {"New", "Install"},
    [MOTECH_ROM_INSTALLED] = {"Already installed", "Reinstall"},
    [MOTECH_ROM_EDITION] = {"Another edition", "Add"},
    [MOTECH_ROM_REVISION] = {"Another revision", "Update"},
    [MOTECH_ROM_REPAIR] = {"Installed with files missing", "Repair"},
    [MOTECH_ROM_PART] = {"Incomplete, also mark", nullptr},
    [MOTECH_ROM_REPEAT] = {"Same as another marked file", nullptr},
    [MOTECH_ROM_ARCHIVE] = {"Unpack this archive first", nullptr},
    [MOTECH_ROM_DAMAGED] = {"Damaged", nullptr},
    [MOTECH_ROM_UNKNOWN] = {"Not recognized", nullptr},
    [MOTECH_ROM_UNREADABLE] = {"Cannot be read", nullptr},
    [MOTECH_ROM_ADDED] = {"Installed", nullptr},
    [MOTECH_ROM_PENDING] = {"Complete after a restart", nullptr},
    [MOTECH_ROM_FAILED] = {"Failed", nullptr},
    [MOTECH_ROM_CANCELLED] = {"Cancelled", nullptr},
};

/** Tells whether a text is there and not empty. */
static bool told(const char *text) {
    return text != nullptr && text[0] != '\0';
}

/** Tells whether a host sets every call that it must. */
static bool host_sound(const MoTechInstallerHost *host) {
    bool lends = host->open != nullptr && host->close != nullptr;
    bool extracts = host->begin != nullptr && host->step != nullptr;
    return lends && extracts && host->end != nullptr;
}

/** Tells whether two editions are the same one or share a ROM. */
static bool editions_clash(const MoTechInstallEdition *a, const MoTechInstallEdition *b) {
    if (strcmp(a->pack, b->pack) == 0 && strcmp(a->id, b->id) == 0) {
        return true;
    }
    for (size_t i = 0; i < a->part_count; i++) {
        for (size_t k = 0; k < b->part_count; k++) {
            if (motech_pack_digest_equal(&a->parts[i].digest, &b->parts[k].digest)) {
                return true;
            }
        }
    }
    return false;
}

/** Tells whether the editions hold the rules of their type and none stands twice. */
static bool editions_sound(const MoTechInstallerConfig *config) {
    for (size_t i = 0; i < config->edition_count; i++) {
        const MoTechInstallerEdition *edition = &config->editions[i];
        if (!told(edition->title) || !told(edition->pack_title)) {
            return false;
        }
        MoTechInstallState state = MOTECH_INSTALL_ABSENT;
        if (motech_install_state(&config->store, &edition->edition, &state) ==
            MOTECH_ERR_CONTRACT) {
            return false;
        }
        for (size_t k = 0; k < i; k++) {
            if (editions_clash(&config->editions[k].edition, &edition->edition)) {
                return false;
            }
        }
    }
    return true;
}

/** Tells whether every place has a title and a path. */
static bool places_sound(const MoTechInstallerConfig *config) {
    if (config->places == nullptr) {
        return config->place_count == 0;
    }
    for (size_t i = 0; i < config->place_count; i++) {
        if (!told(config->places[i].title) || !told(config->places[i].path)) {
            return false;
        }
    }
    return true;
}

/** Tells whether no ending is empty. */
static bool endings_sound(const MoTechInstallerConfig *config) {
    if (config->endings == nullptr) {
        return config->ending_count == 0;
    }
    for (size_t i = 0; i < config->ending_count; i++) {
        if (!told(config->endings[i])) {
            return false;
        }
    }
    return true;
}

/** Tells whether a config holds the rules of its type. */
static bool config_sound(const MoTechInstallerConfig *config) {
    bool given = config->editions != nullptr && config->edition_count > 0;
    if (!given || !host_sound(&config->host)) {
        return false;
    }
    return places_sound(config) && endings_sound(config) && editions_sound(config);
}

int motech_installer_create(const MoTechInstallerConfig *config, MoTechInstaller **out) {
    if (config == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (!config_sound(config)) {
        return MOTECH_ERR_CONTRACT;
    }
    MoTechInstaller *installer = (MoTechInstaller *)calloc(1, sizeof *installer);
    if (installer == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    installer->config = *config;
    int status = motech_installer_browse_start(installer);
    if (status != MOTECH_OK) {
        motech_installer_destroy(installer);
        return status;
    }
    *out = installer;
    return MOTECH_OK;
}

void motech_installer_destroy(MoTechInstaller *installer) {
    if (installer == nullptr) {
        return;
    }
    motech_installer_check_stop(installer);
    motech_installer_run_cancel(installer);
    motech_installer_browse_free(installer);
    motech_installer_clear(installer);
    free(installer->files);
    free(installer->reader.chunk);
    free(installer);
}

/** Writes the note of a file that is installed, left out or judged for good. */
static void write_outcome(const MoTechInstallerFile *file, MoTechInsetRow *out) {
    const char *state = k_words[file->state].state;
    if (file->reason[0] != '\0') {
        motech_text_message(out->note, sizeof out->note, "%s: %s", state, file->reason);
    } else {
        motech_text_message(out->note, sizeof out->note, "%s", state);
    }
}

/** Writes the note of a file while a phase works, or returns false for one that is judged. */
static bool write_working(const MoTechInstaller *installer, size_t index, MoTechInsetRow *out) {
    const MoTechInstallerFile *file = &installer->files[index];
    const char *note = nullptr;
    if (installer->phase == MOTECH_INSTALLER_CHECK) {
        bool reading = file->state == MOTECH_ROM_WAITING && installer->reader.at == index;
        note = motech_installer_ready(file) ? "Recognized" : note;
        note = reading ? "Reading" : note;
    } else if (motech_installer_ready(file)) {
        bool now = file->edition == installer->runner.at;
        note = now ? "Installing" : "Waiting";
        note = file->chosen ? note : "Skipped";
    }
    if (note == nullptr) {
        return false;
    }
    motech_text_message(out->note, sizeof out->note, "%s", note);
    return true;
}

/** Fills the row of a marked file. */
static void write_file(const MoTechInstaller *installer, size_t index, MoTechInsetRow *out) {
    const MoTechInstallerFile *file = &installer->files[index];
    bool known = file->edition != MOTECH_INSTALLER_NO_EDITION;
    motech_text_message(out->label, sizeof out->label, "%s",
                        known ? installer->config.editions[file->edition].title
                              : motech_installer_name(file->path));
    bool ready = motech_installer_ready(file);
    out->quiet = !ready && file->state != MOTECH_ROM_WAITING && file->state < MOTECH_ROM_ADDED;
    if (installer->phase == MOTECH_INSTALLER_REVIEW && ready) {
        const Words *words = &k_words[file->state];
        out->mark = file->chosen ? MOTECH_INSET_MARK_ON : MOTECH_INSET_MARK_OFF;
        motech_text_message(out->note, sizeof out->note, "%s. %s", words->state,
                            file->chosen ? words->action : "Skip");
        return;
    }
    if (!write_working(installer, index, out)) {
        write_outcome(file, out);
    }
}

/** Fills a row of the panel. Fits the row of a MoTechInsetView. */
static void write_row(void *self, size_t index, MoTechInsetRow *out) {
    const MoTechInstaller *installer = (const MoTechInstaller *)self;
    *out = (MoTechInsetRow){0};
    if (installer->phase == MOTECH_INSTALLER_BROWSE) {
        motech_installer_browse_row(installer, index, out);
    } else {
        write_file(installer, index, out);
    }
}

/** Writes the line over the buttons while a player browses. */
static void write_browse_status(MoTechInstaller *installer) {
    char *out = installer->status;
    if (installer->folder_status != MOTECH_OK) {
        motech_text_message(out, sizeof installer->status, "This folder cannot be read");
    } else if (installer->file_count == 0) {
        motech_text_message(out, sizeof installer->status, "Mark the ROM files to add");
    } else {
        motech_text_message(out, sizeof installer->status, "%zu marked", installer->file_count);
    }
}

/** Writes the line over the buttons while a player chooses. */
static void write_review_status(MoTechInstaller *installer) {
    char *out = installer->status;
    MoTechInsetTarget focus = installer->inset.focus;
    if (focus.part != MOTECH_INSET_ROW || focus.index >= installer->file_count) {
        motech_text_message(out, sizeof installer->status,
                            "%zu chosen. Your ROM files stay as they are",
                            motech_installer_chosen(installer));
        return;
    }
    const MoTechInstallerFile *file = &installer->files[focus.index];
    const char *name = motech_installer_name(file->path);
    if (file->edition == MOTECH_INSTALLER_NO_EDITION) {
        motech_text_message(out, sizeof installer->status, "%s", name);
    } else {
        motech_text_message(out, sizeof installer->status, "%s: %s",
                            installer->config.editions[file->edition].pack_title, name);
    }
}

/** Writes the line over the buttons at the end. */
static void write_report_status(MoTechInstaller *installer) {
    const char *text = "Your ROM files were not changed";
    if (installer->totals.pending > 0) {
        text = "Restart the game to complete what is installed";
    } else if (installer->config.in_match && installer->totals.added > 0) {
        text = "Ready after this match";
    }
    motech_text_message(installer->status, sizeof installer->status, "%s", text);
}

/** Writes the line over the buttons and returns how far the bar is. */
static float write_status(MoTechInstaller *installer) {
    const MoTechInstallerReader *reader = &installer->reader;
    const MoTechInstallerRunner *runner = &installer->runner;
    installer->status[0] = '\0';
    switch (installer->phase) {
    case MOTECH_INSTALLER_BROWSE:
        write_browse_status(installer);
        return NO_BAR;
    case MOTECH_INSTALLER_REVIEW:
        write_review_status(installer);
        return NO_BAR;
    case MOTECH_INSTALLER_CHECK: {
        float part = 0.0f;
        if (reader->at < installer->file_count) {
            motech_text_message(installer->status, sizeof installer->status, "Reading %s",
                                motech_installer_name(installer->files[reader->at].path));
            bool sized = reader->open && reader->source.size > 0;
            part = sized ? (float)reader->done / (float)reader->source.size : 0.0f;
        }
        return ((float)reader->at + part) / (float)installer->file_count;
    }
    case MOTECH_INSTALLER_RUN:
        if (runner->file[0] != '\0') {
            motech_text_message(installer->status, sizeof installer->status, "Writing %s",
                                runner->file);
        }
        return ((float)runner->finished + runner->fraction) / (float)runner->planned;
    case MOTECH_INSTALLER_REPORT:
    case MOTECH_INSTALLER_CLOSED:
        write_report_status(installer);
        return NO_BAR;
    }
    return NO_BAR;
}

/** Describes what the panel shows now. The installer is open. */
static MoTechInsetView view_of(MoTechInstaller *installer) {
    const Page *page = &k_pages[installer->phase];
    const char *place = "";
    size_t rows = installer->file_count;
    if (installer->phase == MOTECH_INSTALLER_BROWSE) {
        rows = motech_installer_browse_rows(installer);
        place = installer->folder != nullptr ? installer->folder : place;
    }
    float fraction = write_status(installer);
    MoTechInsetView view = {
        .title = page->title,
        .place = place,
        .status = installer->status,
        .button_count = page->button_count,
        .row_count = rows,
        .self = installer,
        .row = write_row,
        .fraction = fraction < 1.0f ? fraction : 1.0f,
    };
    memcpy((void *)view.buttons, (const void *)page->buttons, sizeof view.buttons);
    return view;
}

/** Goes to a phase with the focus on one of its buttons. */
static void enter(MoTechInstaller *installer, MoTechInstallerPhase phase, size_t button) {
    installer->phase = phase;
    installer->inset = (MoTechInset){.focus = {MOTECH_INSET_BUTTON, button}};
}

/** Goes back to the list of files with the focus on its first row. */
static void enter_browse(MoTechInstaller *installer) {
    installer->phase = MOTECH_INSTALLER_BROWSE;
    installer->inset = (MoTechInset){0};
}

/** Does what Back says in the phase. */
static int go_back(MoTechInstaller *installer) {
    switch (installer->phase) {
    case MOTECH_INSTALLER_BROWSE: {
        int status = motech_installer_browse_up(installer);
        if (status != MOTECH_ERR_NOT_FOUND) {
            return status;
        }
        installer->phase = MOTECH_INSTALLER_CLOSED;
        break;
    }
    case MOTECH_INSTALLER_CHECK:
        motech_installer_check_stop(installer);
        enter_browse(installer);
        break;
    case MOTECH_INSTALLER_REVIEW:
        enter_browse(installer);
        break;
    case MOTECH_INSTALLER_RUN:
        motech_installer_run_cancel(installer);
        enter(installer, MOTECH_INSTALLER_REPORT, REPORT_CLOSE);
        break;
    case MOTECH_INSTALLER_REPORT:
    case MOTECH_INSTALLER_CLOSED:
        installer->phase = MOTECH_INSTALLER_CLOSED;
        break;
    }
    return MOTECH_OK;
}

/** Accepts a row or a button while a player browses. */
static int accept_browse(MoTechInstaller *installer, MoTechInsetTarget target) {
    if (target.part == MOTECH_INSET_ROW) {
        return motech_installer_browse_accept(installer, target.index);
    }
    if (target.index == BROWSE_ALL) {
        return motech_installer_browse_all(installer);
    }
    if (target.index == BROWSE_CLOSE) {
        installer->phase = MOTECH_INSTALLER_CLOSED;
        return MOTECH_OK;
    }
    if (installer->file_count == 0) {
        return MOTECH_OK; /* the line over the buttons asks for a mark */
    }
    int status = motech_installer_check_start(installer);
    if (status == MOTECH_OK) {
        enter(installer, MOTECH_INSTALLER_CHECK, 0);
    }
    return status;
}

/** Accepts a row or a button while a player chooses. */
static void accept_review(MoTechInstaller *installer, MoTechInsetTarget target) {
    if (target.part == MOTECH_INSET_ROW) {
        motech_installer_toggle(installer, target.index);
    } else if (target.index == REVIEW_BACK) {
        enter_browse(installer);
    } else if (target.index == REVIEW_CLOSE) {
        installer->phase = MOTECH_INSTALLER_CLOSED;
    } else if (motech_installer_chosen(installer) > 0) {
        motech_installer_run_start(installer);
        enter(installer, MOTECH_INSTALLER_RUN, 0);
    }
}

/** Accepts the row or the button that has the focus. */
static int accept(MoTechInstaller *installer) {
    MoTechInsetTarget target = installer->inset.focus;
    bool button = target.part == MOTECH_INSET_BUTTON;
    installer->frame.hit_count = 0; /* the places of the old picture may not be there any more */
    switch (installer->phase) {
    case MOTECH_INSTALLER_BROWSE:
        return accept_browse(installer, target);
    case MOTECH_INSTALLER_REVIEW:
        accept_review(installer, target);
        return MOTECH_OK;
    case MOTECH_INSTALLER_CHECK:
    case MOTECH_INSTALLER_RUN:
        return button ? go_back(installer) : MOTECH_OK;
    case MOTECH_INSTALLER_REPORT:
        if (button && target.index == REPORT_MORE) {
            motech_installer_clear(installer);
            enter_browse(installer);
        } else if (button) {
            installer->phase = MOTECH_INSTALLER_CLOSED;
        }
        return MOTECH_OK;
    case MOTECH_INSTALLER_CLOSED:
        break;
    }
    return MOTECH_ERR_INVALID;
}

/** Tells whether an installer is there and not closed. */
static bool is_open(const MoTechInstaller *installer) {
    return installer != nullptr && installer->phase != MOTECH_INSTALLER_CLOSED;
}

int motech_installer_input(MoTechInstaller *installer, MoTechInsetInput input) {
    if (!is_open(installer)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechInsetView view = view_of(installer);
    int status = motech_inset_move(&installer->inset, &view, input);
    if (status != MOTECH_OK) {
        return status;
    }
    if (input == MOTECH_INSET_ACCEPT) {
        return accept(installer);
    }
    if (input == MOTECH_INSET_BACK) {
        installer->frame.hit_count = 0;
        return go_back(installer);
    }
    return MOTECH_OK;
}

int motech_installer_pointer(MoTechInstaller *installer, MoTechInstallerPointer event) {
    if (!is_open(installer)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechInsetView view = view_of(installer);
    if (event.kind == MOTECH_INSTALLER_WHEEL) {
        return motech_inset_scroll(&installer->inset, &view, event.wheel);
    }
    if (event.kind != MOTECH_INSTALLER_POINT && event.kind != MOTECH_INSTALLER_PRESS) {
        return MOTECH_ERR_INVALID;
    }
    MoTechInsetTarget target = motech_inset_hit(&installer->frame, event.x, event.y);
    if (target.part == MOTECH_INSET_NOTHING) {
        return MOTECH_OK;
    }
    int status = motech_inset_focus(&installer->inset, &view, target);
    if (status != MOTECH_OK || event.kind == MOTECH_INSTALLER_POINT) {
        return status;
    }
    return accept(installer);
}

int motech_installer_step(MoTechInstaller *installer) {
    if (installer == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (installer->phase == MOTECH_INSTALLER_CHECK && motech_installer_check_step(installer)) {
        bool any = motech_installer_chosen(installer) > 0;
        enter(installer, MOTECH_INSTALLER_REVIEW, any ? REVIEW_INSTALL : REVIEW_BACK);
    } else if (installer->phase == MOTECH_INSTALLER_RUN && motech_installer_run_step(installer)) {
        enter(installer, MOTECH_INSTALLER_REPORT, REPORT_CLOSE);
    }
    return MOTECH_OK;
}

bool motech_installer_busy(const MoTechInstaller *installer) {
    MoTechInstallerPhase phase = motech_installer_phase(installer);
    return phase == MOTECH_INSTALLER_CHECK || phase == MOTECH_INSTALLER_RUN;
}

MoTechInstallerPhase motech_installer_phase(const MoTechInstaller *installer) {
    return installer != nullptr ? installer->phase : MOTECH_INSTALLER_CLOSED;
}

size_t motech_installer_rom_count(const MoTechInstaller *installer) {
    return installer != nullptr ? installer->file_count : 0;
}

int motech_installer_rom(const MoTechInstaller *installer, size_t index, MoTechInstallerRom *out) {
    if (installer == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (index >= installer->file_count) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const MoTechInstallerFile *file = &installer->files[index];
    bool known = file->edition != MOTECH_INSTALLER_NO_EDITION;
    *out = (MoTechInstallerRom){
        .path = file->path,
        .state = file->state,
        .edition = known ? &installer->config.editions[file->edition] : nullptr,
        .chosen = file->chosen,
        .reason = file->reason,
    };
    return MOTECH_OK;
}

MoTechInstallerTotals motech_installer_totals(const MoTechInstaller *installer) {
    return installer != nullptr ? installer->totals : (MoTechInstallerTotals){0};
}

int motech_installer_frame(MoTechInstaller *installer, float width, float height,
                           MoTechInsetFrame *out) {
    if (!is_open(installer) || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechInsetView view = view_of(installer);
    int status = motech_inset_frame(&installer->inset, &view, width, height, &installer->frame);
    if (status == MOTECH_OK) {
        *out = installer->frame;
    }
    return status;
}
