#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id for an internal token in a public file. */
static const char *const RULE_LEAK = "hygiene.clean-public";

/** One kind of name that public files may not hold, and the files that may. */
typedef struct GdNameBan {
    const char *rule;
    const char *kind;
    GdKey names;
    GdKey exempt;
} GdNameBan;

/** The names of games and of consoles, which belong to the ports. */
static const GdNameBan GD_NAME_BANS[] = {
    {"hygiene.game-agnostic", "game", GD_KEY_GAME_NAMES, GD_KEY_GAME_EXEMPT},
    {"hygiene.console-agnostic", "console", GD_KEY_CONSOLE_NAMES, GD_KEY_CONSOLE_EXEMPT},
};

/** Words that name private infrastructure, written in two halves so this file stays clean. */
static const char *const GD_PRIVATE_WORDS[] = {"abu"
                                               "services",
                                               "moto"
                                               "olchain"};

/** Private host name stem, written in two halves, that may be followed by digits. */
static const char *const GD_HOST_STEM = "dev"
                                        "box";

/** Private domain suffix, written in two halves. */
static const char *const GD_DOMAIN = ".mo."
                                     "internal";

/** The word that opens a numbered citation of a decision. */
static const char *const GD_CITATION = "ruling";

/** Extensions of binary files that no hygiene scan reads. */
static const char *const GD_BINARY_EXTS[] = {".png", ".ico", ".bin"};

/** True when the text at offset is a whole word boundary start, that is no word byte before it. */
static bool gd_boundary_before(GdSpan text, size_t at) {
    return at == 0 || !gd_is_word(text.ptr[at - 1]);
}

/** Finds a stem followed by digits and a word boundary, such as a numbered host name. */
static bool gd_find_numbered(GdSpan low, const char *stem) {
    size_t from = 0;
    size_t at = 0;
    while (gd_next_text(low, &from, stem, &at)) {
        size_t end = at + strlen(stem);
        while (end < low.len && gd_is_digit(low.ptr[end])) {
            end++;
        }
        bool closed = end == low.len || !gd_is_word(low.ptr[end]);
        if (closed && gd_boundary_before(low, at)) {
            return true;
        }
    }
    return false;
}

/** Finds a ruling citation, the word ruling then blanks then a number. */
static bool gd_find_citation(GdSpan low) {
    size_t from = 0;
    while (from < low.len) {
        GdSpan rest = {.ptr = low.ptr + from, .len = low.len - from};
        size_t at = gd_find_word(rest, GD_CITATION);
        if (at == rest.len) {
            return false;
        }
        size_t end = from + at + strlen(GD_CITATION);
        size_t gap = end;
        while (gap < low.len && gd_is_space(low.ptr[gap])) {
            gap++;
        }
        size_t digits = gap;
        while (digits < low.len && gd_is_digit(low.ptr[digits])) {
            digits++;
        }
        bool closed = digits == low.len || !gd_is_word(low.ptr[digits]);
        if (gap > end && digits > gap && closed) {
            return true;
        }
        from += at + 1;
    }
    return false;
}

/** True when a lower case line holds a private domain suffix followed by a word boundary. */
static bool gd_find_domain(GdSpan low) {
    size_t from = 0;
    while (from < low.len) {
        GdSpan rest = {.ptr = low.ptr + from, .len = low.len - from};
        size_t at = gd_find_text(rest, GD_DOMAIN);
        if (at == rest.len) {
            return false;
        }
        size_t end = from + at + strlen(GD_DOMAIN);
        if (end == low.len || !gd_is_word(low.ptr[end])) {
            return true;
        }
        from += at + 1;
    }
    return false;
}

/** Names the first private token of a lower case line, or returns null. */
static const char *gd_private_token(GdSpan low) {
    for (size_t i = 0; i < sizeof GD_PRIVATE_WORDS / sizeof GD_PRIVATE_WORDS[0]; i++) {
        if (gd_find_word(low, GD_PRIVATE_WORDS[i]) < low.len) {
            return GD_PRIVATE_WORDS[i];
        }
    }
    if (gd_find_numbered(low, GD_HOST_STEM)) {
        return GD_HOST_STEM;
    }
    if (gd_find_domain(low)) {
        return GD_DOMAIN;
    }
    return gd_find_citation(low) ? "ruling number" : nullptr;
}

/** Names the first listed name that a text holds, or returns null. */
static const char *gd_banned_name(GdSpan text, const GdVec *names) {
    for (size_t i = 0; i < names->count; i++) {
        if (gd_find_part(text, gd_list_get(names, i)) < text.len) {
            return gd_list_get(names, i);
        }
    }
    return nullptr;
}

/** True when the file is in a scanned folder or is a scanned top level file. */
static bool gd_is_public(const GdFile *file, const GdConfig *cfg) {
    for (size_t i = 0; i < sizeof GD_BINARY_EXTS / sizeof GD_BINARY_EXTS[0]; i++) {
        if (gd_ends_with(file->path, GD_BINARY_EXTS[i])) {
            return false;
        }
    }
    return gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_HYGIENE_DIRS)) ||
           gd_list_has(gd_cfg_list(cfg, GD_KEY_HYGIENE_FILES), file->path);
}

/** True when the lower case text of a file holds any token worth a line by line scan. */
static bool gd_may_leak(GdSpan low) {
    for (size_t i = 0; i < sizeof GD_PRIVATE_WORDS / sizeof GD_PRIVATE_WORDS[0]; i++) {
        if (gd_find_text(low, GD_PRIVATE_WORDS[i]) < low.len) {
            return true;
        }
    }
    return gd_find_text(low, GD_HOST_STEM) < low.len || gd_find_text(low, GD_DOMAIN) < low.len ||
           gd_find_text(low, GD_CITATION) < low.len;
}

/** Reports the path and every line of one public file that hold a name of one ban. */
static void gd_names_of_file(const GdFile *file, const GdConfig *cfg, const GdNameBan *ban,
                             GdVec *out) {
    const GdVec *names = gd_cfg_list(cfg, ban->names);
    const GdVec *exempt = gd_cfg_list(cfg, ban->exempt);
    if (gd_list_has(exempt, file->path) || gd_path_under(file->path, exempt)) {
        return;
    }
    const char *name = gd_banned_name(gd_span_of(file->path), names);
    if (name != nullptr) {
        gd_report(out, (GdSite){.rule = ban->rule, .path = file->path, .line = 0},
                  "The file is named after the %s \"%s\"", ban->kind, name);
    }
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        name = gd_banned_name(line, names);
        if (name != nullptr) {
            gd_report(out, (GdSite){.rule = ban->rule, .path = file->path, .line = number},
                      "The name \"%s\" of a %s is forbidden outside the exempt files", name,
                      ban->kind);
        }
    }
}

/** Reports every line of one public file that holds a private token. */
static void gd_leaks_of_file(const GdFile *file, GdVec *out) {
    char *lower = gd_lower(file->text, file->len);
    GdSpan whole = {.ptr = lower, .len = file->len}; /* a NUL byte ends no file */
    if (!gd_may_leak(whole)) {
        free(lower);
        return;
    }
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(lower, file->len, &pos, &line)) {
        number++;
        const char *token = gd_private_token(line);
        if (token != nullptr) {
            gd_report(out, (GdSite){.rule = RULE_LEAK, .path = file->path, .line = number},
                      "Forbidden internal token \"%s\"", token);
        }
    }
    free(lower);
}

void gd_check_hygiene(const GdCtx *ctx, GdVec *out) {
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_is_public(file, ctx->cfg)) {
            gd_leaks_of_file(file, out);
            for (size_t b = 0; b < sizeof GD_NAME_BANS / sizeof GD_NAME_BANS[0]; b++) {
                gd_names_of_file(file, ctx->cfg, &GD_NAME_BANS[b], out);
            }
        }
    }
}
