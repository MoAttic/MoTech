#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"
#include "gd_paths.h"

/** Rule id for a statement that holds more than one ternary. */
static const char *const RULE_TERNARY = "clean.ternary";

/** Rule id for a boolean expression that is too long or mixes its two operators. */
static const char *const RULE_BOOLEAN = "clean.boolean-chain";

/** The most ternaries of one statement, the most operators of one kind and an operator length. */
enum { GD_MAX_TERNARIES = 1, GD_MAX_BOOLEAN_OPS = 2, GD_OPERATOR_LEN = 2 };

/** The word that returns, which may stand before a grouped expression or a compound literal. */
static const char GD_RETURN[] = "return";

/** Words whose parenthesis groups an expression of their own and calls nothing. */
static const char *const GD_GROUPING_WORDS[] = {"if",      "while", "for",   "switch",
                                                GD_RETURN, "case",  "sizeof"};

/** One open bracket level and the operators of the expression being read on it. */
typedef struct GdFrame {
    int ands;
    int ors;
    size_t at;
    bool call;
    bool init;
} GdFrame;

/** The state of one rule while it walks the code of a file. */
typedef struct GdWalk {
    const GdParsed *parsed;
    GdSpan code;
    GdVec frames;
    GdVec *out;
    const char *rule;
    int ternaries;
    bool references;
} GdWalk;

/** Records one finding when the walking rule is the one that found it. */
static void gd_walk_report(const GdWalk *walk, const char *rule, size_t at, const char *message) {
    if (strcmp(walk->rule, rule) != 0) {
        return;
    }
    GdSite site = {
        .rule = rule, .path = walk->parsed->path, .line = gd_lines_of(&walk->parsed->lines, at)};
    gd_report(walk->out, site, "%s", message);
}

/** Returns the innermost open level. */
static GdFrame *gd_top(const GdWalk *walk) {
    return gd_vec_at(&walk->frames, walk->frames.count - 1);
}

/** Ends the expression of the innermost level and judges its operators. */
static void gd_flush(GdWalk *walk) {
    GdFrame *frame = gd_top(walk);
    bool mixed = frame->ands > 0 && frame->ors > 0;
    bool longer = frame->ands > GD_MAX_BOOLEAN_OPS || frame->ors > GD_MAX_BOOLEAN_OPS;
    if (mixed) {
        gd_walk_report(walk, RULE_BOOLEAN, frame->at,
                       "&& and || mixed in one expression, name a bool for each part");
    } else if (longer) {
        gd_walk_report(
            walk, RULE_BOOLEAN, frame->at,
            "more than 2 boolean operators in one expression, build it from named bools");
    }
    frame->ands = 0;
    frame->ors = 0;
}

/** True when the word is one of those that group an expression. */
static bool gd_is_grouping_word(GdSpan word) {
    for (size_t i = 0; i < sizeof GD_GROUPING_WORDS / sizeof GD_GROUPING_WORDS[0]; i++) {
        if (gd_span_is(word, GD_GROUPING_WORDS[i])) {
            return true;
        }
    }
    return false;
}

/** True when the parenthesis at the position holds the arguments of a call. */
static bool gd_is_call(GdSpan code, size_t open) {
    size_t at = open;
    if (gd_code_take_back(code, &at, "]")) {
        return true;
    }
    GdSpan word = gd_code_word_before(code, &at);
    return word.len > 0 && !gd_is_grouping_word(word);
}

/** True when the parenthesis closed at the position starts the type of a compound literal. */
static bool gd_closes_literal_type(GdSpan code, size_t close) {
    size_t at = close;
    int depth = 1;
    while (at > 0 && depth > 0) {
        at--;
        depth += code.ptr[at] == ')';
        depth -= code.ptr[at] == '(';
    }
    GdSpan word = gd_code_word_before(code, &at);
    return word.len == 0 || gd_span_is(word, GD_RETURN);
}

/** True when the brace at the position opens an initializer and no block. */
static bool gd_is_initializer(GdSpan code, size_t brace, bool inside) {
    static const char *const before[] = {"=", ",", "(", "?", "["};
    for (size_t i = 0; i < sizeof before / sizeof before[0]; i++) {
        size_t at = brace;
        if (gd_code_take_back(code, &at, before[i])) {
            return true;
        }
    }
    size_t at = brace;
    if (gd_code_take_back(code, &at, "{")) {
        return inside;
    }
    if (gd_code_take_back(code, &at, ")")) {
        return gd_closes_literal_type(code, at);
    }
    return gd_span_is(gd_code_word_before(code, &at), GD_RETURN);
}

/** Opens a level for a parenthesis or a square bracket. */
static void gd_open_group(GdWalk *walk, size_t at) {
    bool call = walk->code.ptr[at] == '(' && gd_is_call(walk->code, at);
    bool init = gd_top(walk)->init;
    GdFrame *frame = gd_vec_push(&walk->frames);
    frame->call = call;
    frame->init = init;
}

/** Closes a level, handing the operators of a plain group to the expression around it. */
static void gd_close_group(GdWalk *walk) {
    if (walk->frames.count < 2) {
        return;
    }
    if (gd_top(walk)->call) {
        gd_flush(walk);
    }
    GdFrame group = *gd_top(walk);
    walk->frames.count--;
    GdFrame *parent = gd_top(walk);
    if (parent->ands == 0 && parent->ors == 0) {
        parent->at = group.at;
    }
    parent->ands += group.ands;
    parent->ors += group.ors;
}

/** Opens a level for a brace, which ends the statement when it opens a block. */
static void gd_open_brace(GdWalk *walk, size_t at) {
    bool init = gd_is_initializer(walk->code, at, gd_top(walk)->init);
    if (!init) {
        gd_flush(walk);
        walk->ternaries = 0;
    }
    GdFrame *frame = gd_vec_push(&walk->frames);
    frame->init = init;
}

/** Closes the level of a brace. */
static void gd_close_brace(GdWalk *walk) {
    gd_flush(walk);
    if (!gd_top(walk)->init) {
        walk->ternaries = 0;
    }
    if (walk->frames.count > 1) {
        walk->frames.count--;
    }
}

/** True when the two ampersands at the position declare a C++ reference. */
static bool gd_is_reference(GdSpan code, size_t at) {
    size_t after = at + GD_OPERATOR_LEN;
    bool named = after < code.len && gd_is_word(code.ptr[after]);
    if (named && at > 0 && gd_is_space(code.ptr[at - 1])) {
        return true;
    }
    static const char *const follows[] = {")", ">", ",", ";", "{", "..."};
    for (size_t i = 0; i < sizeof follows / sizeof follows[0]; i++) {
        size_t next = after;
        if (gd_code_take(code, &next, follows[i])) {
            return true;
        }
    }
    size_t before = at;
    GdSpan word = gd_code_word_before(code, &before);
    return gd_span_is(word, "auto") || gd_span_is(word, "operator");
}

/** Counts the boolean operator at the position. */
static void gd_count_operator(GdWalk *walk, size_t at) {
    bool both = walk->code.ptr[at] == '&';
    if (both && walk->references && gd_is_reference(walk->code, at)) {
        return;
    }
    GdFrame *frame = gd_top(walk);
    if (frame->ands == 0 && frame->ors == 0) {
        frame->at = at;
    }
    frame->ands += both;
    frame->ors += !both;
}

/** Counts a ternary and reports the first one over the limit of its statement. */
static void gd_count_ternary(GdWalk *walk, size_t at) {
    gd_flush(walk);
    walk->ternaries++;
    if (walk->ternaries == GD_MAX_TERNARIES + 1) {
        gd_walk_report(walk, RULE_TERNARY, at,
                       "more than 1 ternary in one statement, split it into named values or ifs");
    }
}

/** Opens or closes a level when the byte is a bracket or a brace. */
static void gd_walk_bracket(GdWalk *walk, size_t at) {
    char ch = walk->code.ptr[at];
    if (ch == '(' || ch == '[') {
        gd_open_group(walk, at);
    } else if (ch == ')' || ch == ']') {
        gd_close_group(walk);
    } else if (ch == '{') {
        gd_open_brace(walk, at);
    } else if (ch == '}') {
        gd_close_brace(walk);
    }
}

/** Reads the byte at the position and returns the position of the next one. */
static size_t gd_walk_byte(GdWalk *walk, size_t at) {
    char ch = walk->code.ptr[at];
    bool doubled = at + 1 < walk->code.len && walk->code.ptr[at + 1] == ch;
    bool logical = ch == '&' || ch == '|';
    if (doubled && logical) {
        gd_count_operator(walk, at);
        return at + GD_OPERATOR_LEN;
    }
    if (doubled && ch == ':') {
        return at + GD_OPERATOR_LEN; /* a C++ scope sign ends no expression */
    }
    if (ch == '?') {
        gd_count_ternary(walk, at);
    } else if (ch == ':' || ch == ',') {
        gd_flush(walk);
    } else if (ch == ';') {
        gd_flush(walk);
        walk->ternaries = 0;
    } else {
        gd_walk_bracket(walk, at);
    }
    return at + 1;
}

/** Walks one range of the code as a text of its own. */
static void gd_walk_range(GdWalk *walk, size_t begin, size_t end) {
    walk->frames.count = 0;
    walk->ternaries = 0;
    (void)gd_vec_push(&walk->frames);
    for (size_t at = begin; at < end;) {
        at = gd_walk_byte(walk, at);
    }
    while (walk->frames.count > 1) {
        gd_close_group(walk);
    }
    gd_flush(walk);
}

/** Judges each preprocessor line on its own, then blanks it so no statement runs through it. */
static void gd_walk_directives(GdWalk *walk, char *text) {
    size_t pos = 0;
    size_t begin = 0;
    bool open = false;
    GdSpan line;
    while (gd_next_line(text, walk->code.len, &pos, &line)) {
        size_t at = (size_t)(line.ptr - text);
        GdSpan body = gd_span_trim(line);
        bool plain = body.len == 0 || body.ptr[0] != '#';
        if (!open && plain) {
            continue;
        }
        begin = open ? begin : at;
        open = body.len > 0 && body.ptr[body.len - 1] == '\\';
        if (!open) {
            gd_walk_range(walk, begin, at + line.len);
            memset(text + begin, ' ', at + line.len - begin);
        }
    }
}

/** Walks a whole file for one rule. */
static void gd_walk_file(const GdCleanFile *file, const char *rule, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdWalk walk = {.parsed = parsed,
                   .code = {.ptr = text, .len = parsed->len},
                   .frames = gd_vec_make(sizeof(GdFrame)),
                   .out = out,
                   .rule = rule,
                   .references = !gd_ends_with(parsed->path, ".c")};
    gd_walk_directives(&walk, text);
    gd_walk_range(&walk, 0, parsed->len);
    gd_vec_free(&walk.frames);
    free(text);
}

void gd_judge_ternary(const GdCleanFile *file, GdVec *out) {
    gd_walk_file(file, RULE_TERNARY, out);
}

void gd_judge_boolean_chain(const GdCleanFile *file, GdVec *out) {
    gd_walk_file(file, RULE_BOOLEAN, out);
}
