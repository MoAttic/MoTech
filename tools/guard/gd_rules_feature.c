#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for a feature of one game inside the engine. */
static const char *const RULE_FEATURE = "boundary.game-feature";

/** Rule id for a word of one genre outside the optional modules. */
static const char *const RULE_GENRE = "boundary.genre-word";

/** One ban on words: the rule that reports, its advice, its words and the file it reads. */
typedef struct GdBan {
    const char *rule;
    const char *advice;
    const GdVec *words;
    const GdParsed *parsed;
    GdVec *out;
} GdBan;

/** Finds the first listed word that is a part of the text, or returns null. */
static const char *gd_banned_in(GdSpan text, const GdVec *words) {
    for (size_t i = 0; i < words->count; i++) {
        const char *word = gd_list_get(words, i);
        if (gd_find_part(text, word) < text.len) {
            return word;
        }
    }
    return nullptr;
}

/** Records a word and returns true when the list did not hold it yet. */
static bool gd_first_seen(GdVec *seen, GdSpan word) {
    char name[GD_NAME_CAP];
    size_t len = word.len < sizeof name ? word.len : sizeof name - 1;
    memcpy(name, word.ptr, len);
    name[len] = '\0';
    bool first = !gd_list_has(seen, name);
    if (first) {
        gd_list_add(seen, name);
    }
    return first;
}

/** Reports a name at its offset when it holds a banned word and was not reported before. */
static void gd_ban_name(const GdBan *ban, GdSpan name, size_t at, GdVec *seen) {
    const char *word = gd_banned_in(name, ban->words);
    if (word == nullptr || !gd_first_seen(seen, name)) {
        return;
    }
    int line = gd_lines_of(&ban->parsed->lines, at);
    gd_report(ban->out, (GdSite){.rule = ban->rule, .path = ban->parsed->path, .line = line},
              "\"%.*s\" names \"%s\", %s", (int)name.len, name.ptr, word, ban->advice);
}

/** Reports a path that holds a banned word. */
static void gd_ban_path(const GdBan *ban) {
    const char *word = gd_banned_in(gd_span_of(ban->parsed->path), ban->words);
    if (word != nullptr) {
        gd_report(ban->out, (GdSite){.rule = ban->rule, .path = ban->parsed->path, .line = 0},
                  "the file is named after \"%s\", %s", word, ban->advice);
    }
}

/** Reports each different identifier of the code once, at the line where it first stands. */
static void gd_ban_code(const GdBan *ban, bool cmake) {
    const GdParsed *parsed = ban->parsed;
    char *text = cmake ? gd_strip_cmake_comments(parsed->raw, parsed->len)
                       : gd_strip_comments(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    GdVec seen = gd_list_make();
    size_t pos = 0;
    GdSpan word;
    while (gd_next_identifier(code, &pos, &word)) {
        gd_ban_name(ban, word, (size_t)(word.ptr - code.ptr), &seen);
    }
    gd_list_free(&seen);
    free(text);
}

/** Returns the offset of the quote that closes the JSON string whose text starts at from. */
static size_t gd_string_end(GdSpan json, size_t from) {
    size_t at = from;
    while (at < json.len && json.ptr[at] != '"') {
        at += json.ptr[at] == '\\' ? 2 : 1;
    }
    return at;
}

/** True when a colon follows the offset, so the string before it names a member. */
static bool gd_names_member(GdSpan json, size_t at) {
    while (at < json.len && strchr(" \t\r\n", json.ptr[at]) != nullptr) {
        at++;
    }
    return at < json.len && json.ptr[at] == ':';
}

/** Reports each different member name of a JSON schema once. Its texts are prose and stay free. */
static void gd_ban_keys(const GdBan *ban) {
    GdSpan json = {.ptr = ban->parsed->raw, .len = ban->parsed->len};
    GdVec seen = gd_list_make();
    size_t at = 0;
    while (at < json.len) {
        if (json.ptr[at] != '"') {
            at++;
            continue;
        }
        size_t start = at + 1;
        size_t end = gd_string_end(json, start);
        if (end < json.len && gd_names_member(json, end + 1)) {
            gd_ban_name(ban, (GdSpan){.ptr = json.ptr + start, .len = end - start}, start, &seen);
        }
        at = end + 1;
    }
    gd_list_free(&seen);
}

void gd_judge_game_feature(const GdCleanFile *file, GdVec *out) {
    const GdBan ban = {.rule = RULE_FEATURE,
                       .advice = "a feature of one game, move it to that game",
                       .words = file->features,
                       .parsed = file->parsed,
                       .out = out};
    gd_ban_path(&ban);
    gd_ban_code(&ban, file->cmake);
}

void gd_judge_utf8_knowledge(const GdCleanFile *file, GdVec *out) {
    static const char *const words[] = {"glyph", "font", "pak", "save", "accent"};
    GdVec list = gd_list_make();
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        gd_list_add(&list, words[i]);
    }
    const GdBan ban = {.rule = "boundary.utf8-passthrough",
                       .advice = "knowledge of a screen or a save, which stays in the game",
                       .words = &list,
                       .parsed = file->parsed,
                       .out = out};
    gd_ban_path(&ban);
    gd_ban_code(&ban, file->cmake);
    gd_list_free(&list);
}

void gd_judge_genre_word(const GdCleanFile *file, GdVec *out) {
    if (file->optional_module) {
        return;
    }
    const GdBan ban = {.rule = RULE_GENRE,
                       .advice = "a word of one genre, rename it or move it to an optional module",
                       .words = file->genre_words,
                       .parsed = file->parsed,
                       .out = out};
    gd_ban_path(&ban);
    if (file->schema) {
        gd_ban_keys(&ban);
    } else {
        gd_ban_code(&ban, file->cmake);
    }
}
