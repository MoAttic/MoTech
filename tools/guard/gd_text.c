#include "gd_text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

bool gd_is_word(char ch) {
    bool lower = ch >= 'a' && ch <= 'z';
    bool upper = ch >= 'A' && ch <= 'Z';
    bool digit = ch >= '0' && ch <= '9';
    bool letter = lower || upper;
    return letter || digit || ch == '_';
}

bool gd_is_space(char ch) {
    bool blank = gd_is_blank(ch);
    bool newline = ch == '\n' || ch == '\r';
    return blank || newline;
}

bool gd_is_blank(char ch) {
    return ch == ' ' || ch == '\t';
}

bool gd_is_digit(char ch) {
    return ch >= '0' && ch <= '9';
}

bool gd_starts_with(const char *text, const char *prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

bool gd_ends_with(const char *text, const char *suffix) {
    size_t tlen = strlen(text);
    size_t slen = strlen(suffix);
    return tlen >= slen && memcmp(text + tlen - slen, suffix, slen) == 0;
}

GdSpan gd_span_of(const char *text) {
    GdSpan span = {.ptr = text, .len = strlen(text)};
    return span;
}

GdSpan gd_span_trim(GdSpan span) {
    while (span.len > 0 && gd_is_space(span.ptr[0])) {
        span.ptr++;
        span.len--;
    }
    while (span.len > 0 && gd_is_space(span.ptr[span.len - 1])) {
        span.len--;
    }
    return span;
}

bool gd_span_is(GdSpan span, const char *text) {
    return span.len == strlen(text) && memcmp(span.ptr, text, span.len) == 0;
}

bool gd_span_starts(GdSpan span, const char *text) {
    size_t tlen = strlen(text);
    return span.len >= tlen && memcmp(span.ptr, text, tlen) == 0;
}

size_t gd_find_word(GdSpan span, const char *word) {
    size_t wlen = strlen(word);
    for (size_t i = 0; i + wlen <= span.len; i++) {
        if (span.ptr[i] != word[0]) {
            continue;
        }
        bool before = i == 0 || !gd_is_word(span.ptr[i - 1]);
        bool after = i + wlen == span.len || !gd_is_word(span.ptr[i + wlen]);
        if (before && after && memcmp(span.ptr + i, word, wlen) == 0) {
            return i;
        }
    }
    return span.len;
}

/** True for a capital letter. */
static bool gd_is_upper(char ch) {
    return ch >= 'A' && ch <= 'Z';
}

/** True for a small letter. */
static bool gd_is_lower(char ch) {
    return ch >= 'a' && ch <= 'z';
}

/** Returns the lower case form of a letter and any other byte as it is. */
static char gd_to_lower(char ch) {
    return gd_is_upper(ch) ? (char)(ch - 'A' + 'a') : ch;
}

/** True when the byte is no letter, which no part of an identifier runs across. */
static bool gd_separates(char ch) {
    return !gd_is_word(ch) || ch == '_' || gd_is_digit(ch);
}

/** True when a part of an identifier can start at the offset. */
static bool gd_part_starts(GdSpan span, size_t at) {
    if (at == 0 || gd_separates(span.ptr[at - 1])) {
        return true;
    }
    if (!gd_is_upper(span.ptr[at])) {
        return false;
    }
    bool next_lower = at + 1 < span.len && gd_is_lower(span.ptr[at + 1]);
    return !gd_is_upper(span.ptr[at - 1]) || next_lower;
}

/** True when a part of an identifier can end before the offset. */
static bool gd_part_ends(GdSpan span, size_t at) {
    if (at >= span.len || gd_separates(span.ptr[at])) {
        return true;
    }
    return gd_is_upper(span.ptr[at]) && !gd_is_upper(span.ptr[at - 1]);
}

/** True when the name stands at the offset, underscores between its letters aside. */
static bool gd_part_at(GdSpan span, size_t at, const char *name) {
    size_t used = 0;
    while (at < span.len && name[used] != '\0') {
        bool joint = used > 0 && span.ptr[at] == '_';
        if (!joint && gd_to_lower(span.ptr[at]) != name[used]) {
            return false;
        }
        used += joint ? 0 : 1;
        at++;
    }
    if (name[used] != '\0') {
        return false;
    }
    bool s_next = at < span.len && gd_to_lower(span.ptr[at]) == 's';
    bool plural = s_next && gd_part_ends(span, at + 1);
    return plural || gd_part_ends(span, at);
}

size_t gd_find_part(GdSpan span, const char *name) {
    for (size_t i = 0; i < span.len; i++) {
        bool same = gd_to_lower(span.ptr[i]) == name[0];
        if (same && gd_part_starts(span, i) && gd_part_at(span, i, name)) {
            return i;
        }
    }
    return span.len;
}

size_t gd_find_text(GdSpan span, const char *needle) {
    size_t nlen = strlen(needle);
    for (size_t i = 0; i + nlen <= span.len; i++) {
        if (span.ptr[i] == needle[0] && memcmp(span.ptr + i, needle, nlen) == 0) {
            return i;
        }
    }
    return span.len;
}

/** What finds one piece in a span and returns its offset, or the span length. */
typedef size_t (*GdFindFn)(GdSpan span, const char *piece);

/** Finds the next piece at or after pos with the given search and moves pos one past its start. */
static bool gd_next_piece(GdSpan span, size_t *pos, const char *piece, size_t *at, GdFindFn find) {
    if (*pos >= span.len) {
        return false;
    }
    GdSpan rest = {.ptr = span.ptr + *pos, .len = span.len - *pos};
    size_t found = find(rest, piece);
    if (found == rest.len) {
        return false;
    }
    *at = *pos + found;
    *pos = *at + 1;
    return true;
}

bool gd_next_text(GdSpan span, size_t *pos, const char *needle, size_t *at) {
    return gd_next_piece(span, pos, needle, at, gd_find_text);
}

bool gd_next_whole_word(GdSpan span, size_t *pos, const char *word, size_t *at) {
    return gd_next_piece(span, pos, word, at, gd_find_word);
}

size_t gd_find_call(GdSpan span, const char *name) {
    size_t wlen = strlen(name);
    size_t from = 0;
    size_t at = 0;
    while (gd_next_whole_word(span, &from, name, &at)) {
        size_t next = at + wlen;
        while (next < span.len && gd_is_blank(span.ptr[next])) {
            next++;
        }
        if (next < span.len && span.ptr[next] == '(') {
            return at;
        }
    }
    return span.len;
}

bool gd_next_line(const char *text, size_t len, size_t *pos, GdSpan *line) {
    if (*pos >= len) {
        return false;
    }
    size_t start = *pos;
    size_t end = start;
    while (end < len && text[end] != '\n') {
        end++;
    }
    line->ptr = text + start;
    line->len = end - start;
    *pos = end < len ? end + 1 : len;
    return true;
}

int gd_count_lines(const char *text, size_t len) {
    int lines = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') {
            lines++;
        }
    }
    if (len > 0 && text[len - 1] != '\n') {
        lines++;
    }
    return lines;
}

GdLines gd_lines_build(const char *text, size_t len) {
    GdLines lines = {.starts = nullptr, .count = 1};
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') {
            lines.count++;
        }
    }
    lines.starts = gd_xalloc(lines.count * sizeof(size_t));
    lines.starts[0] = 0;
    size_t at = 1;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') {
            lines.starts[at++] = i + 1;
        }
    }
    return lines;
}

int gd_lines_of(const GdLines *lines, size_t offset) {
    size_t low = 0;
    size_t high = lines->count;
    while (high - low > 1) {
        size_t mid = low + (high - low) / 2;
        if (lines->starts[mid] <= offset) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return (int)low + 1;
}

void gd_lines_free(GdLines *lines) {
    free(lines->starts);
    lines->starts = nullptr;
    lines->count = 0;
}

bool gd_directive(GdSpan line, GdSpan *word, GdSpan *rest) {
    line = gd_span_trim(line);
    if (line.len == 0 || line.ptr[0] != '#') {
        return false;
    }
    line = gd_span_trim((GdSpan){.ptr = line.ptr + 1, .len = line.len - 1});
    size_t end = 0;
    while (end < line.len && gd_is_word(line.ptr[end])) {
        end++;
    }
    *word = (GdSpan){.ptr = line.ptr, .len = end};
    *rest = gd_span_trim((GdSpan){.ptr = line.ptr + end, .len = line.len - end});
    return true;
}

size_t gd_quote_end(const char *text, size_t len, size_t open, bool *closed) {
    char quote = text[open];
    size_t i = open + 1;
    *closed = false;
    while (i < len && text[i] != '\n') {
        if (text[i] == '\\' && i + 1 < len) {
            i += 2;
        } else if (text[i] == quote) {
            *closed = i > open + 1 || quote == '"';
            return i + 1;
        } else {
            i++;
        }
    }
    return i;
}

/** True when the word that ends before index i is the encoding prefix of a character literal. */
static bool gd_has_char_prefix(const char *text, size_t i) {
    size_t start = i;
    while (start > 0 && gd_is_word(text[start - 1])) {
        start--;
    }
    GdSpan word = {.ptr = text + start, .len = i - start};
    bool prefix = gd_span_is(word, "L") || gd_span_is(word, "u") || gd_span_is(word, "U");
    return prefix || gd_span_is(word, "u8");
}

/** Tells whether a quote character at index i opens a literal and not a digit separator. */
static bool gd_opens_literal(const char *text, size_t i) {
    if (text[i] == '"') {
        return true;
    }
    if (text[i] != '\'') {
        return false;
    }
    return i == 0 || !gd_is_word(text[i - 1]) || gd_has_char_prefix(text, i);
}

/** Offset of the byte that follows the three bytes of an opening docblock mark. */
enum { GD_EMPTY_BLOCK = 3 };

/** Returns the end of the block comment whose text starts at the index, or the end of the text. */
static size_t gd_block_end(const char *text, size_t len, size_t from) {
    size_t end = from;
    while (end + 1 < len && !(text[end] == '*' && text[end + 1] == '/')) {
        end++;
    }
    return end + 1 < len ? end + 2 : len;
}

/** Measures the comment that starts at index i, or reports that none starts there. */
static bool gd_comment_at(const char *text, size_t len, size_t i, GdComment *out) {
    if (text[i] != '/' || i + 1 >= len) {
        return false;
    }
    size_t end = i + 2;
    if (text[i + 1] == '/') {
        while (end < len && text[end] != '\n') {
            end++;
        }
        *out = (GdComment){.begin = i, .end = end, .block = false, .doc = false};
        return true;
    }
    if (text[i + 1] != '*') {
        return false;
    }
    end = gd_block_end(text, len, end);
    bool empty = i + GD_EMPTY_BLOCK < len && text[i + GD_EMPTY_BLOCK] == '/';
    bool doc = i + 2 < len && text[i + 2] == '*' && !empty;
    *out = (GdComment){.begin = i, .end = end, .block = true, .doc = doc};
    return true;
}

bool gd_next_comment(const char *text, size_t len, size_t *pos, GdComment *out) {
    size_t i = *pos;
    while (i < len) {
        if (gd_opens_literal(text, i)) {
            bool closed = false;
            size_t end = gd_quote_end(text, len, i, &closed);
            i = closed ? end : i + 1;
        } else if (gd_comment_at(text, len, i, out)) {
            *pos = out->end;
            return true;
        } else {
            i++;
        }
    }
    *pos = len;
    return false;
}

char *gd_strip_comments(const char *text, size_t len) {
    char *code = gd_xalloc(len + 1);
    memcpy(code, text, len);
    code[len] = '\0';
    size_t pos = 0;
    GdComment comment;
    while (gd_next_comment(text, len, &pos, &comment)) {
        for (size_t i = comment.begin; i < comment.end; i++) {
            if (code[i] != '\n') {
                code[i] = ' ';
            }
        }
    }
    return code;
}

void gd_blank_literals(char *code, size_t len) {
    size_t i = 0;
    while (i < len) {
        if (!gd_opens_literal(code, i)) {
            i++;
            continue;
        }
        bool closed = false;
        size_t end = gd_quote_end(code, len, i, &closed);
        if (!closed) {
            i++;
            continue;
        }
        memset(code + i + 1, ' ', end - i - 2);
        i = end;
    }
}

/** True when the line ends with a backslash once trailing blanks are ignored. */
static bool gd_line_continues(GdSpan line) {
    GdSpan trimmed = gd_span_trim(line);
    return trimmed.len > 0 && trimmed.ptr[trimmed.len - 1] == '\\';
}

void gd_blank_preprocessor(char *code, size_t len) {
    size_t pos = 0;
    GdSpan line;
    bool continued = false;
    while (gd_next_line(code, len, &pos, &line)) {
        GdSpan head = gd_span_trim(line);
        bool hashed = head.len > 0 && head.ptr[0] == '#';
        bool directive = continued || hashed;
        continued = directive && gd_line_continues(line);
        if (directive) {
            memset(code + (line.ptr - code), ' ', line.len);
        }
    }
}

/** How a character changes the depth of the bracket pair made of open and close. */
static int gd_depth_step(char ch, char open, char close) {
    return (ch == open) - (ch == close);
}

/** Returns where the list of the template keyword at pos opens, or len when none does. */
static size_t gd_template_open(const char *code, size_t len, size_t pos) {
    static const char keyword[] = "template";
    size_t at = pos + sizeof keyword - 1;
    bool glued = pos > 0 && gd_is_word(code[pos - 1]);
    if (at > len || glued) {
        return len;
    }
    if (memcmp(code + pos, keyword, sizeof keyword - 1) != 0) {
        return len;
    }
    while (at < len && gd_is_space(code[at])) {
        at++;
    }
    return at < len && code[at] == '<' ? at : len;
}

size_t gd_template_end(const char *code, size_t len, size_t pos) {
    int angles = 0;
    int parens = 0;
    for (size_t at = gd_template_open(code, len, pos); at < len; at++) {
        parens += gd_depth_step(code[at], '(', ')');
        if (parens > 0) {
            continue; /* a sign in here compares, and opens no list */
        }
        angles += gd_depth_step(code[at], '<', '>');
        if (angles == 0) {
            return at + 1;
        }
        if (code[at] == ';') {
            break; /* the list never closed */
        }
    }
    return pos;
}

bool gd_next_string(const char *text, size_t len, size_t *pos, GdSpan *literal) {
    size_t i = *pos;
    while (i < len) {
        if (!gd_opens_literal(text, i)) {
            i++;
            continue;
        }
        bool closed = false;
        size_t end = gd_quote_end(text, len, i, &closed);
        size_t start = i;
        i = closed ? end : i + 1;
        if (closed && text[start] == '"') {
            *literal = (GdSpan){.ptr = text + start, .len = end - start};
            *pos = end;
            return true;
        }
    }
    *pos = len;
    return false;
}

/** True when a sign at index i continues an exponent such as 1e-5 inside a number token. */
static bool gd_exponent_sign(GdSpan code, size_t start, size_t i) {
    char ch = code.ptr[i];
    bool sign = ch == '+' || ch == '-';
    if (!sign || i <= start) {
        return false;
    }
    return strchr("eEpP", code.ptr[i - 1]) != nullptr;
}

/** True when the quote at index i separates two digits of one number. */
static bool gd_is_separator(const char *text, size_t len, size_t i) {
    bool after_digit = text[i] == '\'' && i > 0 && gd_is_word(text[i - 1]);
    return after_digit && i + 1 < len && gd_is_word(text[i + 1]);
}

/** True when the byte at index i still belongs to the number token that starts at start. */
static bool gd_in_number(GdSpan code, size_t start, size_t i) {
    bool plain = gd_is_word(code.ptr[i]) || code.ptr[i] == '.';
    return plain || gd_exponent_sign(code, start, i) || gd_is_separator(code.ptr, code.len, i);
}

size_t gd_drop_separators(char *code, size_t len) {
    size_t kept = 0;
    for (size_t i = 0; i < len; i++) {
        if (!gd_is_separator(code, len, i)) {
            code[kept++] = code[i];
        }
    }
    code[kept] = '\0';
    return kept;
}

bool gd_next_number(GdSpan code, size_t *pos, GdSpan *token) {
    for (size_t i = *pos; i < code.len; i++) {
        bool boundary = i == 0;
        if (!boundary) {
            boundary = !gd_is_word(code.ptr[i - 1]) && code.ptr[i - 1] != '.';
        }
        if (!gd_is_digit(code.ptr[i]) || !boundary) {
            continue;
        }
        size_t end = i;
        while (end < code.len && gd_in_number(code, i, end)) {
            end++;
        }
        token->ptr = code.ptr + i;
        token->len = end - i;
        *pos = end;
        return true;
    }
    *pos = code.len;
    return false;
}

char *gd_lower(const char *text, size_t len) {
    char *copy = gd_xalloc(len + 1);
    for (size_t i = 0; i < len; i++) {
        char ch = text[i];
        copy[i] = (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
    }
    copy[len] = '\0';
    return copy;
}

/** Base of the numbers in configs and baselines. */
enum { GD_DECIMAL_BASE = 10 };

int gd_parse_count(const char *text) {
    int value = 0;
    if (text[0] == '\0') {
        return -1;
    }
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (!gd_is_digit(text[i])) {
            return -1;
        }
        int digit = text[i] - '0';
        if (value > (INT_MAX - digit) / GD_DECIMAL_BASE) {
            return -1;
        }
        value = value * GD_DECIMAL_BASE + digit;
    }
    return value;
}

void gd_split_words(const char *text, GdVec *words) {
    size_t len = strlen(text);
    size_t i = 0;
    while (i < len) {
        while (i < len && gd_is_space(text[i])) {
            i++;
        }
        size_t start = i;
        while (i < len && !gd_is_space(text[i])) {
            i++;
        }
        if (i > start) {
            char *word = gd_xalloc(i - start + 1);
            memcpy(word, text + start, i - start);
            word[i - start] = '\0';
            gd_list_add(words, word);
            free(word);
        }
    }
}
