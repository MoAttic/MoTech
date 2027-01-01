#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/text.h"

/**
 * @module The list of places, folders and files of the installer, and the marks of a player. It
 * MUST only read: a mark is kept in memory and no file is touched.
 */

constexpr size_t PATH_CAP = 4096;
constexpr size_t FIRST_CAP = 32;

static const char k_up[] = "..";

/** Copies a text to the heap. */
static char *copy_text(const char *text) {
    size_t bytes = strlen(text) + 1;
    char *copy = (char *)malloc(bytes);
    if (copy != nullptr) {
        memcpy(copy, text, bytes);
    }
    return copy;
}

const char *motech_installer_name(const char *path) {
    const char *name = path;
    for (const char *c = path; *c != '\0'; c++) {
        bool separator = *c == '/' || *c == '\\';
        if (separator && c[1] != '\0') {
            name = c + 1;
        }
    }
    return name;
}

/** Empties the list of the folder and keeps its room. */
static void clear_entries(MoTechInstaller *installer) {
    for (size_t i = 0; i < installer->entry_count; i++) {
        free(installer->entries[i].name);
    }
    installer->entry_count = 0;
}

void motech_installer_browse_free(MoTechInstaller *installer) {
    clear_entries(installer);
    free(installer->entries);
    installer->entries = nullptr;
    installer->entry_cap = 0;
    free(installer->folder);
    installer->folder = nullptr;
}

/** Makes an ASCII letter small. */
static char small(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/** Compares two texts without the case of ASCII letters. */
static int compare_names(const char *a, const char *b) {
    while (*a != '\0' && small(*a) == small(*b)) {
        a++;
        b++;
    }
    return (int)(unsigned char)small(*a) - (int)(unsigned char)small(*b);
}

/** Puts folders before files and each in the order of the names. */
static int order_entries(const void *a, const void *b) {
    const MoTechInstallerEntry *left = (const MoTechInstallerEntry *)a;
    const MoTechInstallerEntry *right = (const MoTechInstallerEntry *)b;
    if (left->folder != right->folder) {
        return left->folder ? -1 : 1;
    }
    int order = compare_names(left->name, right->name);
    return order != 0 ? order : strcmp(left->name, right->name);
}

/** Tells whether the list shows a file of this name. */
static bool has_ending(const MoTechInstallerConfig *config, const char *name) {
    size_t length = strlen(name);
    for (size_t i = 0; i < config->ending_count; i++) {
        size_t tail = strlen(config->endings[i]);
        if (length > tail && compare_names(name + length - tail, config->endings[i]) == 0) {
            return true;
        }
    }
    return config->ending_count == 0;
}

/** Appends one entry. */
static int add_entry(MoTechInstaller *installer, const char *name, bool folder) {
    if (installer->entry_count == installer->entry_cap) {
        size_t cap = installer->entry_cap == 0 ? FIRST_CAP : installer->entry_cap * 2;
        MoTechInstallerEntry *entries =
            (MoTechInstallerEntry *)realloc(installer->entries, cap * sizeof *entries);
        if (entries == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        installer->entries = entries;
        installer->entry_cap = cap;
    }
    char *copy = copy_text(name);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    installer->entries[installer->entry_count++] = (MoTechInstallerEntry){copy, folder};
    return MOTECH_OK;
}

/** Writes the path of a name in the folder that is shown. */
static int entry_path(const MoTechInstaller *installer, const char *name, char out[PATH_CAP]) {
    size_t length = strlen(installer->folder);
    const char *slash = installer->folder[length - 1] == '/' ? "" : "/"; /* a root ends in one */
    return motech_text_format(out, PATH_CAP, "%s%s%s", installer->folder, slash, name);
}

/** Takes one name of the folder. Fits MoTechFsNameFn. */
static int take_entry(void *user, const char *name) {
    MoTechInstaller *installer = (MoTechInstaller *)user;
    char path[PATH_CAP];
    if (name[0] == '.' || entry_path(installer, name, path) != MOTECH_OK) {
        return MOTECH_OK; /* a hidden one, or a path that no call can take */
    }
    const MoTechFs *fs = installer->config.store.fs;
    bool folder = fs->kind(fs->self, path) == MOTECH_FS_DIR;
    bool shown = folder || has_ending(&installer->config, name);
    return shown ? add_entry(installer, name, folder) : MOTECH_OK;
}

/** Shows a folder, whose path the installer then owns. One that cannot be read shows no entry. */
static int show_folder(MoTechInstaller *installer, char *folder) {
    clear_entries(installer);
    free(installer->folder);
    installer->folder = folder;
    installer->inset = (MoTechInset){0};
    const MoTechFs *fs = installer->config.store.fs;
    installer->folder_status = fs->list(fs->self, folder, take_entry, installer);
    if (installer->entry_count > 1) {
        qsort(installer->entries, installer->entry_count, sizeof installer->entries[0],
              order_entries);
    }
    return installer->folder_status == MOTECH_ERR_NOMEM ? MOTECH_ERR_NOMEM : MOTECH_OK;
}

/** Shows the folder of a place. */
static int show_place(MoTechInstaller *installer, size_t index) {
    char *folder = copy_text(installer->config.places[index].path);
    if (folder == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    installer->place = index;
    installer->depth = 0;
    return show_folder(installer, folder);
}

/** Shows the list of the places with the focus on the one that was left. */
static void show_places(MoTechInstaller *installer) {
    clear_entries(installer);
    free(installer->folder);
    installer->folder = nullptr;
    installer->folder_status = MOTECH_OK;
    installer->inset = (MoTechInset){.focus = {MOTECH_INSET_ROW, installer->place}};
}

int motech_installer_browse_start(MoTechInstaller *installer) {
    installer->place = 0;
    if (installer->config.place_count == 1) {
        return show_place(installer, 0);
    }
    show_places(installer);
    return MOTECH_OK;
}

size_t motech_installer_browse_rows(const MoTechInstaller *installer) {
    return installer->folder == nullptr ? installer->config.place_count
                                        : installer->entry_count + 1; /* the way up comes first */
}

void motech_installer_browse_row(const MoTechInstaller *installer, size_t index,
                                 MoTechInsetRow *out) {
    const char *label = k_up;
    const char *slash = "";
    if (installer->folder == nullptr) {
        label = installer->config.places[index].title;
    } else if (index > 0) {
        const MoTechInstallerEntry *entry = &installer->entries[index - 1];
        label = entry->name;
        if (entry->folder) {
            slash = "/";
        } else {
            char path[PATH_CAP];
            bool marked = entry_path(installer, label, path) == MOTECH_OK &&
                          motech_installer_find(installer, path) < installer->file_count;
            out->mark = marked ? MOTECH_INSET_MARK_ON : MOTECH_INSET_MARK_OFF;
        }
    }
    motech_text_message(out->label, sizeof out->label, "%s%s", label, slash);
}

size_t motech_installer_find(const MoTechInstaller *installer, const char *path) {
    size_t i = 0;
    while (i < installer->file_count && strcmp(installer->files[i].path, path) != 0) {
        i++;
    }
    return i;
}

/** Marks one file. */
static int mark_file(MoTechInstaller *installer, const char *path) {
    if (motech_installer_find(installer, path) < installer->file_count) {
        return MOTECH_OK;
    }
    if (installer->file_count == installer->file_cap) {
        size_t cap = installer->file_cap == 0 ? FIRST_CAP : installer->file_cap * 2;
        MoTechInstallerFile *files =
            (MoTechInstallerFile *)realloc(installer->files, cap * sizeof *files);
        if (files == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        installer->files = files;
        installer->file_cap = cap;
    }
    char *copy = copy_text(path);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    installer->files[installer->file_count++] =
        (MoTechInstallerFile){.path = copy, .edition = MOTECH_INSTALLER_NO_EDITION};
    return MOTECH_OK;
}

/** Clears the mark at an index and keeps the order of the rest. */
static void clear_file(MoTechInstaller *installer, size_t index) {
    free(installer->files[index].path);
    installer->file_count--;
    memmove(&installer->files[index], &installer->files[index + 1],
            (installer->file_count - index) * sizeof installer->files[0]);
}

void motech_installer_clear(MoTechInstaller *installer) {
    for (size_t i = 0; i < installer->file_count; i++) {
        free(installer->files[i].path);
    }
    installer->file_count = 0;
}

int motech_installer_mark(MoTechInstaller *installer, const char *path) {
    bool named = path != nullptr && path[0] != '\0';
    if (installer == nullptr || !named || installer->phase != MOTECH_INSTALLER_BROWSE) {
        return MOTECH_ERR_INVALID;
    }
    return mark_file(installer, path);
}

int motech_installer_browse_up(MoTechInstaller *installer) {
    if (installer->folder == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (installer->depth == 0) {
        if (installer->config.place_count == 1) {
            return MOTECH_ERR_NOT_FOUND; /* the only place has no list above it */
        }
        show_places(installer);
        return MOTECH_OK;
    }
    if (installer->depth == 1) {
        return show_place(installer, installer->place);
    }
    char *parent = copy_text(installer->folder);
    if (parent == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    *strrchr(parent, '/') = '\0'; /* every folder below a place was joined with one */
    installer->depth--;
    return show_folder(installer, parent);
}

int motech_installer_browse_accept(MoTechInstaller *installer, size_t index) {
    if (installer->folder == nullptr) {
        return show_place(installer, index);
    }
    if (index == 0) {
        int status = motech_installer_browse_up(installer);
        return status == MOTECH_ERR_NOT_FOUND ? MOTECH_OK : status;
    }
    const MoTechInstallerEntry *entry = &installer->entries[index - 1];
    char path[PATH_CAP];
    int status = entry_path(installer, entry->name, path);
    if (status != MOTECH_OK) {
        return status;
    }
    if (entry->folder) {
        char *folder = copy_text(path);
        if (folder == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        installer->depth++;
        return show_folder(installer, folder);
    }
    size_t marked = motech_installer_find(installer, path);
    if (marked == installer->file_count) {
        return mark_file(installer, path);
    }
    clear_file(installer, marked);
    return MOTECH_OK;
}

/** Marks or clears every file of the folder and counts those that changed. */
static int sweep(MoTechInstaller *installer, bool mark, size_t *changed) {
    *changed = 0;
    int status = MOTECH_OK;
    for (size_t i = 0; status == MOTECH_OK && i < installer->entry_count; i++) {
        char path[PATH_CAP];
        const MoTechInstallerEntry *entry = &installer->entries[i];
        if (entry->folder || entry_path(installer, entry->name, path) != MOTECH_OK) {
            continue;
        }
        size_t at = motech_installer_find(installer, path);
        bool marked = at < installer->file_count;
        if (marked == mark) {
            continue;
        }
        (*changed)++;
        if (mark) {
            status = mark_file(installer, path);
        } else {
            clear_file(installer, at);
        }
    }
    return status;
}

int motech_installer_browse_all(MoTechInstaller *installer) {
    size_t changed = 0;
    int status = sweep(installer, true, &changed);
    if (status == MOTECH_OK && changed == 0) {
        status = sweep(installer, false, &changed);
    }
    return status;
}
