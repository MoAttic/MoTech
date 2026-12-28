#include "gd_clones.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gd_code.h"
#include "gd_text.h"

/** Rule id for a block of code that stands in two places. */
static const char *const RULE_DUPLICATE = "clean.duplicate-code";

/** Start value and factor of the 64 bit FNV-1a hash. */
static constexpr uint64_t GD_HASH_START = 0xcbf29ce484222325U;
static constexpr uint64_t GD_HASH_FACTOR = 0x100000001b3U;

/** One token of a body. A copy matches when text and back agree for every token. */
typedef struct GdCloneToken {
    uint64_t text; /* hash of the token, zero for a name that a copy may rename */
    size_t back;   /* tokens since the last use of that name in the body, zero at the first */
    int line;
    bool starts; /* begins a statement */
    bool ends;   /* ends a statement or a block */
} GdCloneToken;

/** The tokens of one function body, from first up to stop. */
typedef struct GdCloneBody {
    const char *path;
    size_t first;
    size_t stop;
} GdCloneBody;

/** One statement start, the hash of the tokens after it and its longest copy. */
typedef struct GdCloneStart {
    uint64_t hash;
    size_t at;
    const GdCloneBody *body;
    const struct GdCloneStart *twin;
    size_t size;
} GdCloneStart;

/** One use of a name that a copy may rename. */
typedef struct GdCloneUse {
    uint64_t name;
    size_t at;
} GdCloneUse;

/** The form of one statement and its length in tokens. */
typedef struct GdCloneForm {
    uint64_t hash;
    size_t size;
} GdCloneForm;

/** Words of C and C++ that a copy cannot rename. */
static const char *const GD_KEYWORDS[] = {
    "auto",     "bool",   "break",    "case",     "char",   "const",   "constexpr", "continue",
    "default",  "delete", "do",       "double",   "else",   "enum",    "extern",    "false",
    "float",    "for",    "goto",     "if",       "inline", "int",     "long",      "new",
    "nullptr",  "return", "short",    "signed",   "sizeof", "static",  "struct",    "switch",
    "template", "this",   "true",     "typedef",  "typeof", "union",   "unsigned",  "using",
    "void",     "while",  "volatile", "register", "class",  "typename"};

/** Operators of two characters. */
static const char *const GD_PAIRS[] = {"->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&",
                                       "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "::"};

/** Mixes one value into a hash. */
static uint64_t gd_hash_mix(uint64_t hash, uint64_t value) {
    return (hash ^ value) * GD_HASH_FACTOR;
}

/** Hashes a token text. The result is never zero, which marks a name that may change. */
static uint64_t gd_hash_text(GdSpan text) {
    uint64_t hash = GD_HASH_START;
    for (size_t i = 0; i < text.len; i++) {
        hash = gd_hash_mix(hash, (unsigned char)text.ptr[i]);
    }
    return hash != 0 ? hash : 1;
}

/** True when the word is in upper case, as a constant or a macro is. */
static bool gd_is_upper(GdSpan word) {
    for (size_t i = 0; i < word.len; i++) {
        if (word.ptr[i] >= 'a' && word.ptr[i] <= 'z') {
            return false;
        }
    }
    return true;
}

/** True when the word is a keyword. */
static bool gd_is_keyword(GdSpan word) {
    for (size_t i = 0; i < sizeof GD_KEYWORDS / sizeof GD_KEYWORDS[0]; i++) {
        if (gd_span_is(word, GD_KEYWORDS[i])) {
            return true;
        }
    }
    return false;
}

/** True when a copy may rename the word: no keyword, constant, call or member. */
static bool gd_may_rename(GdSpan code, GdSpan word) {
    if (gd_is_upper(word) || gd_is_keyword(word)) {
        return false;
    }
    size_t before = (size_t)(word.ptr - code.ptr);
    size_t after = before + word.len;
    if (gd_code_take(code, &after, "(")) {
        return false;
    }
    return !gd_code_take_back(code, &before, ".") && !gd_code_take_back(code, &before, "->");
}

/** Returns the length of the operator that starts the code. */
static size_t gd_operator_length(GdSpan code) {
    for (size_t i = 0; i < sizeof GD_PAIRS / sizeof GD_PAIRS[0]; i++) {
        if (gd_span_starts(code, GD_PAIRS[i])) {
            return 2;
        }
    }
    return 1;
}

/** Reads the token at the position, giving every literal of a kind the same short text. */
static GdSpan gd_clone_read(GdSpan code, size_t *at) {
    size_t from = *at;
    char ch = code.ptr[from];
    GdSpan token = {.ptr = code.ptr + from, .len = 1};
    if (gd_is_digit(ch)) {
        (void)gd_next_number(code, at, &token);
        return gd_span_of("0");
    }
    if (gd_is_word(ch)) {
        return gd_code_take_word(code, at);
    }
    bool closed = false;
    if (ch == '"' || ch == '\'') {
        size_t end = gd_quote_end(code.ptr, code.len, from, &closed);
        *at = closed ? end : from + 1;
        return token;
    }
    token.len = gd_operator_length((GdSpan){.ptr = token.ptr, .len = code.len - from});
    *at = from + token.len;
    return token;
}

/** Orders two uses by name and then by place. */
static int gd_use_order(const void *left, const void *right) {
    const GdCloneUse *a = left;
    const GdCloneUse *b = right;
    if (a->name != b->name) {
        return a->name < b->name ? -1 : 1;
    }
    return (a->at > b->at) - (a->at < b->at);
}

/** Links each use of a name to the use before it. */
static void gd_link_uses(GdClones *clones, GdVec *uses) {
    if (uses->count < 2) {
        return;
    }
    qsort(uses->data, uses->count, sizeof(GdCloneUse), gd_use_order);
    for (size_t i = 1; i < uses->count; i++) {
        const GdCloneUse *last = gd_vec_at(uses, i - 1);
        const GdCloneUse *use = gd_vec_at(uses, i);
        if (use->name == last->name) {
            GdCloneToken *token = gd_vec_at(&clones->tokens, use->at);
            token->back = use->at - last->at;
        }
    }
}

/** Marks where statements start and end. A semicolon inside parentheses ends none. */
static void gd_mark_statements(GdClones *clones, const GdCloneBody *body) {
    const uint64_t open = gd_hash_text(gd_span_of("("));
    const uint64_t close = gd_hash_text(gd_span_of(")"));
    const uint64_t stops[] = {gd_hash_text(gd_span_of(";")), gd_hash_text(gd_span_of("{")),
                              gd_hash_text(gd_span_of("}"))};
    int depth = 0;
    bool fresh = true;
    for (size_t i = body->first; i < body->stop; i++) {
        GdCloneToken *token = gd_vec_at(&clones->tokens, i);
        depth += (token->text == open) - (token->text == close);
        bool stop = token->text == stops[0] || token->text == stops[1] || token->text == stops[2];
        token->ends = stop && depth <= 0;
        token->starts = fresh && !stop;
        fresh = token->ends;
    }
}

/** Adds the tokens between the braces of one function. */
static void gd_add_body(GdClones *clones, const GdParsed *parsed, const GdFunc *func) {
    GdSpan code = {.ptr = parsed->code, .len = func->end_off};
    GdCloneBody body = {.path = parsed->path, .first = clones->tokens.count};
    GdVec uses = gd_vec_make(sizeof(GdCloneUse));
    size_t at = gd_code_skip_blank(code, func->body_off + 1);
    while (at < code.len) {
        size_t from = at;
        GdSpan text = gd_clone_read(code, &at);
        GdCloneToken token = {.text = gd_hash_text(text),
                              .line = gd_lines_of(&parsed->lines, from)};
        bool named = gd_is_word(text.ptr[0]) && !gd_is_digit(text.ptr[0]);
        if (named && gd_may_rename(code, text)) {
            GdCloneUse *use = gd_vec_push(&uses);
            use->name = token.text;
            use->at = clones->tokens.count;
            token.text = 0;
        }
        *(GdCloneToken *)gd_vec_push(&clones->tokens) = token;
        at = gd_code_skip_blank(code, at);
    }
    body.stop = clones->tokens.count;
    gd_link_uses(clones, &uses);
    gd_mark_statements(clones, &body);
    *(GdCloneBody *)gd_vec_push(&clones->bodies) = body;
    gd_vec_free(&uses);
}

GdClones gd_clones_make(void) {
    return (GdClones){.tokens = gd_vec_make(sizeof(GdCloneToken)),
                      .bodies = gd_vec_make(sizeof(GdCloneBody))};
}

void gd_clones_add(GdClones *clones, const GdParsed *parsed) {
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        gd_add_body(clones, parsed, gd_vec_at(&parsed->funcs, i));
    }
}

void gd_clones_free(GdClones *clones) {
    gd_vec_free(&clones->tokens);
    gd_vec_free(&clones->bodies);
}

/** Returns token number index of the set. */
static const GdCloneToken *gd_token_at(const GdClones *clones, size_t index) {
    return gd_vec_at(&clones->tokens, index);
}

/** Returns what a token looks like from a block start that lies depth tokens before it. */
static uint64_t gd_token_seen(const GdCloneToken *token, size_t depth) {
    if (token->text != 0) {
        return token->text;
    }
    return token->back <= depth ? token->back : 0;
}

/** Collects every statement start that has at least the wanted tokens after it. */
static GdVec gd_collect_starts(const GdClones *clones, size_t least) {
    GdVec starts = gd_vec_make(sizeof(GdCloneStart));
    for (size_t b = 0; b < clones->bodies.count; b++) {
        const GdCloneBody *body = gd_vec_at(&clones->bodies, b);
        for (size_t at = body->first; at + least <= body->stop; at++) {
            if (!gd_token_at(clones, at)->starts) {
                continue;
            }
            uint64_t hash = GD_HASH_START;
            for (size_t k = 0; k < least; k++) {
                hash = gd_hash_mix(hash, gd_token_seen(gd_token_at(clones, at + k), k));
            }
            *(GdCloneStart *)gd_vec_push(&starts) =
                (GdCloneStart){.hash = hash, .at = at, .body = body};
        }
    }
    return starts;
}

/** Orders two starts by hash and then by place. */
static int gd_start_order(const void *left, const void *right) {
    const GdCloneStart *a = left;
    const GdCloneStart *b = right;
    if (a->hash != b->hash) {
        return a->hash < b->hash ? -1 : 1;
    }
    return (a->at > b->at) - (a->at < b->at);
}

/** Returns how many tokens from two starts agree, cut to whole statements that do not overlap. */
static size_t gd_shared_size(const GdClones *clones, const GdCloneStart *a, const GdCloneStart *b) {
    size_t limit = a->at < b->at ? b->at - a->at : a->at - b->at;
    size_t room_a = a->body->stop - a->at;
    size_t room_b = b->body->stop - b->at;
    limit = room_a < limit ? room_a : limit;
    limit = room_b < limit ? room_b : limit;
    size_t whole = 0;
    for (size_t k = 0; k < limit; k++) {
        const GdCloneToken *token = gd_token_at(clones, a->at + k);
        if (gd_token_seen(token, k) != gd_token_seen(gd_token_at(clones, b->at + k), k)) {
            break;
        }
        whole = token->ends ? k + 1 : whole;
    }
    return whole;
}

/** Orders two statement forms by their hash. */
static int gd_form_order(const void *left, const void *right) {
    const GdCloneForm *a = left;
    const GdCloneForm *b = right;
    return (a->hash > b->hash) - (a->hash < b->hash);
}

/** Counts the tokens of a block where statements of one form count once. */
static size_t gd_distinct_size(const GdClones *clones, const GdCloneStart *start) {
    GdVec forms = gd_vec_make(sizeof(GdCloneForm));
    GdCloneForm form = {.hash = GD_HASH_START, .size = 0};
    for (size_t k = 0; k < start->size; k++) {
        const GdCloneToken *token = gd_token_at(clones, start->at + k);
        form.hash = gd_hash_mix(form.hash, token->text);
        form.size++;
        if (token->ends) {
            *(GdCloneForm *)gd_vec_push(&forms) = form;
            form = (GdCloneForm){.hash = GD_HASH_START, .size = 0};
        }
    }
    if (forms.count > 1) {
        qsort(forms.data, forms.count, sizeof(GdCloneForm), gd_form_order);
    }
    size_t total = 0;
    for (size_t i = 0; i < forms.count; i++) {
        const GdCloneForm *item = gd_vec_at(&forms, i);
        const GdCloneForm *last = i > 0 ? gd_vec_at(&forms, i - 1) : nullptr;
        total += last == nullptr || last->hash != item->hash ? item->size : 0;
    }
    gd_vec_free(&forms);
    return total;
}

/** Orders two starts by place. */
static int gd_place_order(const void *left, const void *right) {
    const GdCloneStart *a = left;
    const GdCloneStart *b = right;
    return (a->at > b->at) - (a->at < b->at);
}

/** Returns the end of the run of sorted starts that have the hash of the one at first. */
static size_t gd_hash_run_end(const GdVec *starts, size_t first) {
    const GdCloneStart *head = gd_vec_at(starts, first);
    size_t end = first + 1;
    while (end < starts->count &&
           ((const GdCloneStart *)gd_vec_at(starts, end))->hash == head->hash) {
        end++;
    }
    return end;
}

/** Returns a start with its longest copy among the starts from first up to end. */
static GdCloneStart gd_longest_copy(const GdClones *clones, const GdVec *starts, size_t index,
                                    size_t first, size_t end) {
    GdCloneStart best = *(const GdCloneStart *)gd_vec_at(starts, index);
    for (size_t i = first; i < end; i++) {
        const GdCloneStart *other = gd_vec_at(starts, i);
        size_t size = i != index ? gd_shared_size(clones, &best, other) : 0;
        if (size > best.size) {
            best.size = size;
            best.twin = other;
        }
    }
    return best;
}

/** Finds the longest copy of each start and drops the starts without one, in order of place. */
static GdVec gd_match_starts(const GdClones *clones, const GdVec *starts) {
    GdVec matched = gd_vec_make(sizeof(GdCloneStart));
    size_t end = 0;
    for (size_t first = 0; first < starts->count; first = end) {
        end = gd_hash_run_end(starts, first);
        for (size_t i = first; i < end; i++) {
            GdCloneStart best = gd_longest_copy(clones, starts, i, first, end);
            if (best.size > 0) {
                *(GdCloneStart *)gd_vec_push(&matched) = best;
            }
        }
    }
    if (matched.count > 1) {
        qsort(matched.data, matched.count, sizeof(GdCloneStart), gd_place_order);
    }
    return matched;
}

void gd_clones_report(const GdClones *clones, size_t least, GdVec *out) {
    GdVec starts = gd_collect_starts(clones, least);
    if (starts.count > 1) {
        qsort(starts.data, starts.count, sizeof(GdCloneStart), gd_start_order);
    }
    GdVec matched = gd_match_starts(clones, &starts);
    size_t covered = 0;
    for (size_t i = 0; i < matched.count; i++) {
        const GdCloneStart *block = gd_vec_at(&matched, i);
        size_t stop = block->at + block->size;
        if (stop <= covered || gd_distinct_size(clones, block) < least) {
            continue;
        }
        int first = gd_token_at(clones, block->at)->line;
        GdSite site = {.rule = RULE_DUPLICATE, .path = block->body->path, .line = first};
        gd_report(out, site,
                  "lines %d to %d repeat %s:%d over %zu tokens, limit %zu, share one function",
                  first, gd_token_at(clones, stop - 1)->line, block->twin->body->path,
                  gd_token_at(clones, block->twin->at)->line, block->size, least);
        gd_weigh(out, (int)(stop - (covered > block->at ? covered : block->at)));
        covered = stop;
    }
    gd_vec_free(&matched);
    gd_vec_free(&starts);
}
