#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for a feature of one game inside the engine. */
static const char *const RULE_FEATURE = "boundary.game-feature";

/** Finds the first listed feature that is a part of the text, or returns null. */
static const char *gd_feature_in(GdSpan text, const GdVec *features) {
    for (size_t i = 0; i < features->count; i++) {
        const char *feature = gd_list_get(features, i);
        if (gd_find_part(text, feature) < text.len) {
            return feature;
        }
    }
    return nullptr;
}

/** Finds the next run of word bytes at or after pos and moves pos past it. */
static bool gd_next_identifier(GdSpan code, size_t *pos, GdSpan *word) {
    size_t begin = *pos;
    while (begin < code.len && !gd_is_word(code.ptr[begin])) {
        begin++;
    }
    size_t end = begin;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    *pos = end;
    *word = (GdSpan){.ptr = code.ptr + begin, .len = end - begin};
    return end > begin;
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

/** Reports each different identifier of the code once, at the line where it first stands. */
static void gd_feature_code(const GdCleanFile *file, GdSpan code, GdVec *out) {
    GdVec seen = gd_list_make();
    size_t pos = 0;
    GdSpan word;
    while (gd_next_identifier(code, &pos, &word)) {
        const char *feature = gd_feature_in(word, file->features);
        if (feature == nullptr || !gd_first_seen(&seen, word)) {
            continue;
        }
        int line = gd_lines_of(&file->parsed->lines, (size_t)(word.ptr - code.ptr));
        gd_report(out, (GdSite){.rule = RULE_FEATURE, .path = file->parsed->path, .line = line},
                  "\"%.*s\" names \"%s\", a feature of one game, move it to that game",
                  (int)word.len, word.ptr, feature);
    }
    gd_list_free(&seen);
}

void gd_judge_game_feature(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    const char *feature = gd_feature_in(gd_span_of(parsed->path), file->features);
    if (feature != nullptr) {
        gd_report(out, (GdSite){.rule = RULE_FEATURE, .path = parsed->path, .line = 0},
                  "the file is named after \"%s\", a feature of one game, move it to that game",
                  feature);
    }
    char *text = file->cmake ? gd_strip_cmake_comments(parsed->raw, parsed->len)
                             : gd_strip_comments(parsed->raw, parsed->len);
    gd_feature_code(file, (GdSpan){.ptr = text, .len = parsed->len}, out);
    free(text);
}
