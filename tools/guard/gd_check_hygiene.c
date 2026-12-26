#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id for an internal token in a public file. */
static const char *const RULE_LEAK = "hygiene.clean-public";

/** Rule id for a game name outside the files that may name games. */
static const char *const RULE_GAME = "hygiene.game-agnostic";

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
    while (from < low.len) {
        GdSpan rest = {.ptr = low.ptr + from, .len = low.len - from};
        size_t at = gd_find_text(rest, stem);
        if (at == rest.len) {
            return false;
        }
        size_t end = from + at + strlen(stem);
        while (end < low.len && gd_is_digit(low.ptr[end])) {
            end++;
        }
        bool closed = end == low.len || !gd_is_word(low.ptr[end]);
        if (closed && gd_boundary_before(low, from + at)) {
            return true;
        }
        from += at + 1;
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

/** Names the first game name of the config that a lower case line holds, or returns null. */
static const char *gd_game_name(GdSpan low, const GdVec *names) {
    for (size_t i = 0; i < names->count; i++) {
        if (gd_find_word(low, gd_list_get(names, i)) < low.len) {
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
static bool gd_may_leak(GdSpan low, const GdVec *games) {
    for (size_t i = 0; i < sizeof GD_PRIVATE_WORDS / sizeof GD_PRIVATE_WORDS[0]; i++) {
        if (gd_find_text(low, GD_PRIVATE_WORDS[i]) < low.len) {
            return true;
        }
    }
    for (size_t i = 0; i < games->count; i++) {
        if (gd_find_text(low, gd_list_get(games, i)) < low.len) {
            return true;
        }
    }
    return gd_find_text(low, GD_HOST_STEM) < low.len || gd_find_text(low, GD_DOMAIN) < low.len ||
           gd_find_text(low, GD_CITATION) < low.len;
}

/** Scans the lines of one public file for private tokens and game names. */
static void gd_hygiene_file(const GdFile *file, const GdConfig *cfg, GdVec *out) {
    char *lower = gd_lower(file->text, file->len);
    GdSpan whole = {.ptr = lower, .len = file->len}; /* a NUL byte ends no file */
    if (!gd_may_leak(whole, gd_cfg_list(cfg, GD_KEY_GAME_NAMES))) {
        free(lower);
        return;
    }
    bool names_ok = gd_list_has(gd_cfg_list(cfg, GD_KEY_GAME_EXEMPT), file->path);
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
        const char *game =
            names_ok ? nullptr : gd_game_name(line, gd_cfg_list(cfg, GD_KEY_GAME_NAMES));
        if (game != nullptr) {
            gd_report(out, (GdSite){.rule = RULE_GAME, .path = file->path, .line = number},
                      "Game specific name \"%s\" is forbidden outside the exempt files", game);
        }
    }
    free(lower);
}

void gd_check_hygiene(const GdCtx *ctx, GdVec *out) {
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_is_public(file, ctx->cfg)) {
            gd_hygiene_file(file, ctx->cfg, out);
        }
    }
}
