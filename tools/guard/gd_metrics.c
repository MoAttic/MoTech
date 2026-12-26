#include "gd_parse.h"

#include <string.h>

/** Depth limits of the brace and parenthesis stacks the measurement keeps. */
enum { GD_BRACE_CAP = 64, GD_PAREN_CAP = 32 };

/** What a word means to the complexity counters. */
typedef enum GdWordKind {
    GD_WORD_OTHER,
    GD_WORD_IF,
    GD_WORD_ELSE,
    GD_WORD_LOOP,
    GD_WORD_SWITCH,
    GD_WORD_CASE,
    GD_WORD_DO
} GdWordKind;

/** Running state while one function body is measured. */
typedef struct GdMeasure {
    GdMetrics out;
    size_t depth;
    size_t deepest;
    int control;
    int paren;
    bool pending;
    bool prev_else;
    bool block_control[GD_BRACE_CAP];
    char last_op[GD_PAREN_CAP];
} GdMeasure;

/** Classifies a word as a branch keyword or as something else. */
static GdWordKind gd_word_kind(GdSpan word) {
    static const struct {
        const char *text;
        GdWordKind kind;
    } table[] = {{"if", GD_WORD_IF},      {"else", GD_WORD_ELSE},     {"for", GD_WORD_LOOP},
                 {"while", GD_WORD_LOOP}, {"switch", GD_WORD_SWITCH}, {"case", GD_WORD_CASE},
                 {"do", GD_WORD_DO}};
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (gd_span_is(word, table[i].text)) {
            return table[i].kind;
        }
    }
    return GD_WORD_OTHER;
}

/** Scores a nesting aware cognitive increment: one plus the control blocks around it. */
static void gd_score_nested(GdMeasure *state) {
    state->out.cognitive += 1 + state->control;
}

/** Applies one branch keyword to the counters. */
static void gd_on_keyword(GdMeasure *state, GdWordKind kind) {
    bool after_else = state->prev_else;
    state->prev_else = false;
    switch (kind) {
    case GD_WORD_IF:
        state->out.complexity++;
        state->out.cognitive += after_else ? 1 : 1 + state->control;
        state->pending = true;
        break;
    case GD_WORD_ELSE:
        state->out.cognitive++;
        state->pending = true;
        state->prev_else = true;
        break;
    case GD_WORD_LOOP:
        state->out.complexity++;
        gd_score_nested(state);
        state->pending = true;
        break;
    case GD_WORD_SWITCH:
        gd_score_nested(state);
        state->pending = true;
        break;
    case GD_WORD_CASE:
        state->out.complexity++;
        break;
    case GD_WORD_DO:
        state->pending = true;
        break;
    case GD_WORD_OTHER:
        break;
    }
}

/** Opens a brace and remembers whether it opens a control block. */
static void gd_on_open(GdMeasure *state) {
    bool control = state->pending && state->depth < GD_BRACE_CAP;
    if (state->depth < GD_BRACE_CAP) {
        state->block_control[state->depth] = control;
    }
    if (control) {
        state->control++;
    }
    state->pending = false;
    state->depth++;
    if (state->depth > state->deepest) {
        state->deepest = state->depth;
    }
}

/** Closes a brace and leaves the control block it opened, if any. */
static void gd_on_close(GdMeasure *state) {
    if (state->depth > 0) {
        state->depth--;
    }
    if (state->depth < GD_BRACE_CAP && state->block_control[state->depth]) {
        state->control--;
        state->block_control[state->depth] = false;
    }
}

/** Counts a boolean operator, scoring a new cognitive step when the operator changes. */
static void gd_on_bool(GdMeasure *state, char op) {
    state->out.complexity++;
    if (state->last_op[state->paren] != op) {
        state->out.cognitive++;
        state->last_op[state->paren] = op;
    }
}

/** Handles braces and semicolons and tells whether the character was one of them. */
static bool gd_on_structure(GdMeasure *state, char ch) {
    if (ch == '{') {
        state->last_op[state->paren] = '\0';
        gd_on_open(state);
        return true;
    }
    if (ch == '}') {
        state->last_op[state->paren] = '\0';
        gd_on_close(state);
        return true;
    }
    if (ch == ';') {
        state->out.statements++;
        state->pending = state->paren > 0 && state->pending;
        state->last_op[state->paren] = '\0';
        return true;
    }
    return false;
}

/** Handles parentheses and tells whether the character was one of them. */
static bool gd_on_paren(GdMeasure *state, char ch) {
    if (ch == '(' && state->paren < GD_PAREN_CAP - 1) {
        state->paren++;
        state->last_op[state->paren] = '\0';
        return true;
    }
    if (ch == ')' && state->paren > 0) {
        state->paren--;
        return true;
    }
    return false;
}

/** Handles one punctuation character and returns how many characters it used. */
static size_t gd_on_punct(GdMeasure *state, const char *body, size_t len, size_t i) {
    char ch = body[i];
    state->prev_else = false;
    if (gd_on_structure(state, ch) || gd_on_paren(state, ch)) {
        return 1;
    }
    if (ch == '?') {
        state->out.complexity++;
        gd_score_nested(state);
        return 1;
    }
    bool logical = ch == '&' || ch == '|';
    if (logical && i + 1 < len && body[i + 1] == ch) {
        gd_on_bool(state, ch);
        return 2;
    }
    return 1;
}

/** Handles the word at index i and returns the index after it. */
static size_t gd_on_word(GdMeasure *state, const char *body, size_t len, size_t i) {
    size_t end = i;
    while (end < len && gd_is_word(body[end])) {
        end++;
    }
    GdSpan word = {.ptr = body + i, .len = end - i};
    gd_on_keyword(state, gd_word_kind(word));
    return end;
}

GdMetrics gd_measure_body(const char *body, size_t len) {
    GdMeasure state;
    memset(&state, 0, sizeof state);
    state.out.complexity = 1;
    size_t i = 0;
    while (i < len) {
        if (gd_is_word(body[i])) {
            i = gd_on_word(&state, body, len, i);
        } else if (gd_is_space(body[i])) {
            i++;
        } else {
            i += gd_on_punct(&state, body, len, i);
        }
    }
    size_t floor_depth = state.deepest < 1 ? 1 : state.deepest;
    state.out.nesting = (int)(floor_depth - 1);
    return state.out;
}
