#include <stdlib.h>
#include <string.h>

#include "gd_code.h"
#include "gd_docs.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Widths of the docblock delimiters. */
enum { GD_BLOCK_OPEN = 3, GD_BLOCK_CLOSE = 2 };

/** The section of a docblock that the next plain line belongs to. */
typedef enum GdSection {
    GD_SEC_SUMMARY,
    GD_SEC_BEHAVIOR,
    GD_SEC_INVARIANT,
    GD_SEC_HAZARD,
    GD_SEC_AUTHENTICITY,
    GD_SEC_OTHER
} GdSection;

/** The text of one docblock split into its sections. */
typedef struct GdBlock {
    GdBuf summary;
    GdBuf behavior;
    GdBuf invariant;
    GdBuf hazard;
    GdBuf module;
    GdVec auth;
    bool is_module;
} GdBlock;

/** The tag that states the authenticity class of a symbol. */
static const char *const GD_AUTH_TAG = "@authenticity";

/** The word of each canonical kind in a tag and the class it stands for, in kind order. */
static const struct {
    const char *word;
    const char *label;
} GD_AUTH_KINDS[] = {{"port_bug", "Port Bug"},
                     {"hardware_artifact", "Hardware or Engine Artifact"},
                     {"original_bug", "Original Cartridge Bug"},
                     {"original_quirk", "Original Gameplay Quirk"},
                     {"original_timing", "Original Timing Assumption"}};

/** Appends a piece of text to a buffer, separated from what is there by one blank. */
static void gd_part_add(GdBuf *buf, GdSpan text) {
    if (text.len == 0) {
        return;
    }
    if (buf->len > 0) {
        gd_buf_puts(buf, " ");
    }
    gd_buf_add(buf, text.ptr, text.len);
}

/** Reduces a docblock line to its text without the leading star. */
static GdSpan gd_block_line(GdSpan line) {
    line = gd_span_trim(line);
    if (line.len > 0 && line.ptr[0] == '*') {
        line.ptr++;
        line.len--;
    }
    return gd_span_trim(line);
}

/** True when the line starts with the tag, and then gives the text after it. */
static bool gd_tag_rest(GdSpan line, const char *tag, GdSpan *rest) {
    if (!gd_span_starts(line, tag)) {
        return false;
    }
    size_t len = strlen(tag);
    *rest = gd_span_trim((GdSpan){.ptr = line.ptr + len, .len = line.len - len});
    return true;
}

/** Picks the buffer of a section. */
static GdBuf *gd_section_buf(GdBlock *blk, GdSection section) {
    switch (section) {
    case GD_SEC_SUMMARY:
        return &blk->summary;
    case GD_SEC_BEHAVIOR:
        return &blk->behavior;
    case GD_SEC_INVARIANT:
        return &blk->invariant;
    case GD_SEC_HAZARD:
        return &blk->hazard;
    case GD_SEC_AUTHENTICITY:
        return &((GdAuthTag *)gd_vec_at(&blk->auth, blk->auth.count - 1))->reason;
    case GD_SEC_OTHER:
        break;
    }
    return nullptr;
}

/** Returns the kind that a word names, or the unknown mark. */
static GdAuthKind gd_auth_kind(GdSpan word) {
    for (size_t i = 0; i < sizeof GD_AUTH_KINDS / sizeof GD_AUTH_KINDS[0]; i++) {
        if (gd_span_is(word, GD_AUTH_KINDS[i].word)) {
            return (GdAuthKind)i;
        }
    }
    return GD_AUTH_UNKNOWN;
}

/** Records the authenticity tag that this line of a docblock starts. */
static void gd_auth_add(GdBlock *blk, GdSpan line, int number) {
    size_t len = strlen(GD_AUTH_TAG);
    GdSpan rest = {.ptr = line.ptr + len, .len = line.len - len};
    const char *colon = memchr(rest.ptr, ':', rest.len);
    size_t head = colon != nullptr ? (size_t)(colon - rest.ptr) : rest.len;
    GdSpan word = gd_span_trim((GdSpan){.ptr = rest.ptr, .len = head});
    GdAuthTag *tag = gd_vec_push(&blk->auth);
    tag->line = number;
    tag->shaped = colon != nullptr && gd_is_space(rest.ptr[0]);
    tag->kind = gd_auth_kind(word);
    size_t n = word.len < sizeof tag->word - 1 ? word.len : sizeof tag->word - 1;
    memcpy(tag->word, word.ptr, n);
    tag->word[n] = '\0';
    if (colon != nullptr) {
        GdSpan reason = {.ptr = colon + 1, .len = rest.len - head - 1};
        gd_part_add(&tag->reason, gd_span_trim(reason));
    }
}

/** Applies one tag line of a docblock and returns the section it switches to. */
static GdSection gd_apply_tag(GdBlock *blk, GdSpan line, int number) {
    static const struct {
        const char *tag;
        GdSection section;
    } tags[] = {{"@behavior", GD_SEC_BEHAVIOR},
                {"@invariant", GD_SEC_INVARIANT},
                {"@hazard", GD_SEC_HAZARD}};
    GdSpan rest;
    if (gd_span_starts(line, GD_AUTH_TAG)) {
        gd_auth_add(blk, line, number);
        return GD_SEC_AUTHENTICITY;
    }
    if (gd_tag_rest(line, "@module", &rest)) {
        blk->is_module = true;
        gd_part_add(&blk->module, rest);
        return GD_SEC_OTHER;
    }
    for (size_t i = 0; i < sizeof tags / sizeof tags[0]; i++) {
        if (gd_tag_rest(line, tags[i].tag, &rest)) {
            gd_part_add(gd_section_buf(blk, tags[i].section), rest);
            return tags[i].section;
        }
    }
    return GD_SEC_OTHER;
}

/** Adds one plain line to its section and to the module text, which holds no reason. */
static void gd_plain_line(GdBlock *blk, GdSection section, GdSpan line) {
    if (section != GD_SEC_AUTHENTICITY) {
        gd_part_add(&blk->module, line);
    }
    GdBuf *target = gd_section_buf(blk, section);
    if (target != nullptr) {
        gd_part_add(target, line);
    }
}

/** Splits the interior of one docblock into its sections. */
static void gd_block_read(const char *text, const GdComment *comment, const GdLines *lines,
                          GdBlock *blk) {
    size_t len = comment->end - comment->begin;
    if (len < GD_BLOCK_OPEN + GD_BLOCK_CLOSE) {
        return;
    }
    const char *body = text + comment->begin + GD_BLOCK_OPEN;
    size_t inner = len - GD_BLOCK_OPEN - GD_BLOCK_CLOSE;
    GdSection section = GD_SEC_SUMMARY;
    size_t pos = 0;
    GdSpan raw;
    while (gd_next_line(body, inner, &pos, &raw)) {
        GdSpan line = gd_block_line(raw);
        if (line.len == 0) {
            /* A reason ends with its paragraph, so later prose is no part of it. */
            section = section == GD_SEC_AUTHENTICITY ? GD_SEC_OTHER : section;
        } else if (line.ptr[0] == '@') {
            section = gd_apply_tag(blk, line, gd_lines_of(lines, (size_t)(line.ptr - text)));
        } else {
            gd_plain_line(blk, section, line);
        }
    }
}

/** Reads one docblock into a new block. */
static GdBlock gd_block_make(const char *text, const GdComment *comment, const GdLines *lines) {
    GdBlock blk;
    memset(&blk, 0, sizeof blk);
    blk.auth = gd_vec_make(sizeof(GdAuthTag));
    gd_block_read(text, comment, lines, &blk);
    return blk;
}

/** Frees the buffers of a block. */
static void gd_block_free(GdBlock *blk) {
    gd_buf_free(&blk->summary);
    gd_buf_free(&blk->behavior);
    gd_buf_free(&blk->invariant);
    gd_buf_free(&blk->hazard);
    gd_buf_free(&blk->module);
    gd_auth_free(&blk->auth);
}

bool gd_auth_valid(const GdAuthTag *tag) {
    return tag->shaped && tag->kind != GD_AUTH_UNKNOWN && tag->reason.len > 0;
}

const char *gd_auth_label(GdAuthKind kind) {
    return kind < GD_AUTH_UNKNOWN ? GD_AUTH_KINDS[kind].label : "";
}

void gd_auth_free(GdVec *tags) {
    for (size_t i = 0; i < tags->count; i++) {
        GdAuthTag *tag = gd_vec_at(tags, i);
        gd_buf_free(&tag->reason);
    }
    gd_vec_free(tags);
}

void gd_parse_authenticity(const GdFile *file, GdVec *tags) {
    GdLines lines = gd_lines_build(file->text, file->len);
    size_t pos = 0;
    GdComment comment;
    while (gd_next_comment(file->text, file->len, &pos, &comment)) {
        if (!comment.doc) {
            continue;
        }
        GdBlock blk = gd_block_make(file->text, &comment, &lines);
        for (size_t i = 0; i < blk.auth.count; i++) {
            /* The tag moves to the list, which now owns its reason. */
            GdAuthTag *from = gd_vec_at(&blk.auth, i);
            *(GdAuthTag *)gd_vec_push(tags) = *from;
            from->reason = (GdBuf){.data = nullptr, .len = 0, .cap = 0};
        }
        gd_block_free(&blk);
    }
    gd_lines_free(&lines);
}

/** Collects the declaration that follows a docblock, joined by blanks. */
static void gd_decl_after(const char *text, size_t len, size_t from, GdBuf *decl) {
    size_t pos = from;
    GdSpan raw;
    while (gd_next_line(text, len, &pos, &raw)) {
        GdSpan line = gd_span_trim(raw);
        if (line.len == 0) {
            if (decl->len > 0) {
                return;
            }
            continue;
        }
        gd_part_add(decl, line);
        if (memchr(line.ptr, ';', line.len) != nullptr ||
            memchr(line.ptr, '{', line.len) != nullptr ||
            memchr(line.ptr, ')', line.len) != nullptr) {
            return;
        }
    }
}

/** Reads the identifier that starts at pos in the span, returning an empty span when none does. */
static GdSpan gd_ident_at(GdSpan text, size_t pos) {
    size_t end = pos;
    if (pos < text.len && gd_is_digit(text.ptr[pos])) {
        return (GdSpan){.ptr = text.ptr + pos, .len = 0};
    }
    while (end < text.len && gd_is_word(text.ptr[end])) {
        end++;
    }
    return (GdSpan){.ptr = text.ptr + pos, .len = end - pos};
}

/** Skips blanks from pos and returns the new position. */
static size_t gd_blanks(GdSpan text, size_t pos) {
    while (pos < text.len && gd_is_space(text.ptr[pos])) {
        pos++;
    }
    return pos;
}

char *gd_code_mask(const char *text, size_t len) {
    char *mask = gd_strip_comments(text, len);
    gd_blank_literals(mask, len);
    return mask;
}

/** Words of an attribute that takes its arguments in parentheses. */
static const char *const GD_ATTRIBUTE_WORDS[] = {"__attribute__", "__declspec", "alignas",
                                                 "_Alignas"};

/** Returns the position after the bracket group that opens at open, or open when it never closes.
 */
static size_t gd_group_end(const char *mask, size_t len, size_t open) {
    char left = mask[open];
    char right = left == '(' ? ')' : ']';
    int depth = 0;
    for (size_t i = open; i < len; i++) {
        depth += mask[i] == left ? 1 : 0;
        depth -= mask[i] == right ? 1 : 0;
        if (depth == 0) {
            return i + 1;
        }
    }
    return open;
}

/** Returns the end of the group that an attribute word at pos opens, or pos for another word. */
static size_t gd_word_group_end(const char *mask, size_t len, size_t pos, GdSpan word) {
    size_t open = gd_blanks((GdSpan){.ptr = mask, .len = len}, pos + word.len);
    if (open >= len || mask[open] != '(') {
        return pos;
    }
    for (size_t i = 0; i < sizeof GD_ATTRIBUTE_WORDS / sizeof GD_ATTRIBUTE_WORDS[0]; i++) {
        if (gd_span_is(word, GD_ATTRIBUTE_WORDS[i])) {
            size_t close = gd_group_end(mask, len, open);
            return close == open ? pos : close;
        }
    }
    return pos;
}

/**
 * Returns the position after the attribute, null mark or template parameter list that starts at
 * pos, or pos when none does.
 */
static size_t gd_attribute_end(const char *mask, size_t len, size_t pos) {
    if (mask[pos] == '[' && pos + 1 < len && mask[pos + 1] == '[') {
        return gd_group_end(mask, len, pos);
    }
    bool inside_word = pos > 0 && gd_is_word(mask[pos - 1]);
    if (!gd_is_word(mask[pos]) || inside_word) {
        return pos;
    }
    size_t after = gd_template_end(mask, len, pos);
    if (after != pos) {
        return after;
    }
    GdSpan rest = {.ptr = mask, .len = len};
    GdSpan word = gd_ident_at(rest, pos);
    size_t mark = gd_null_mark_end(rest, pos);
    return mark != pos ? mark : gd_word_group_end(mask, len, pos, word);
}

void gd_blank_attributes(char *out, const char *mask, size_t len) {
    size_t i = 0;
    while (i < len) {
        size_t end = gd_attribute_end(mask, len, i);
        if (end == i) {
            i++;
            continue;
        }
        size_t start = i;
        while (start > 0 && gd_is_space(out[start - 1])) {
            start--;
        }
        memset(out + start, ' ', end - start);
        i = end;
    }
}

/** Returns a copy of the file text in which no declaration carries an attribute. */
static char *gd_bare_text(const GdFile *file) {
    char *mask = gd_code_mask(file->text, file->len);
    char *bare = gd_xalloc(file->len + 1);
    memcpy(bare, file->text, file->len);
    bare[file->len] = '\0';
    gd_blank_attributes(bare, mask, file->len);
    free(mask);
    return bare;
}

/** Reads a function pointer typedef name written as an open paren, a star and the name. */
static bool gd_pointer_typedef(GdSpan decl, GdSpan *name) {
    for (size_t i = 0; i < decl.len; i++) {
        if (decl.ptr[i] != '(') {
            continue;
        }
        size_t at = gd_blanks(decl, i + 1);
        if (at < decl.len && decl.ptr[at] == '*') {
            *name = gd_ident_at(decl, gd_blanks(decl, at + 1));
            return name->len > 0;
        }
    }
    return false;
}

/** Reads the identifier after a keyword word at the start of the span, or an empty span. */
static GdSpan gd_after_keyword(GdSpan decl, const char *keyword) {
    GdSpan word = gd_ident_at(decl, 0);
    if (!gd_span_is(word, keyword)) {
        return (GdSpan){.ptr = decl.ptr, .len = 0};
    }
    size_t at = gd_blanks(decl, word.len);
    return at > word.len ? gd_ident_at(decl, at) : (GdSpan){.ptr = decl.ptr, .len = 0};
}

/** Finds the first identifier that is directly followed by an open paren. */
static GdSpan gd_first_call_name(GdSpan decl) {
    size_t i = 0;
    while (i < decl.len) {
        GdSpan word = gd_ident_at(decl, i);
        if (word.len == 0) {
            i++;
            continue;
        }
        size_t at = gd_blanks(decl, i + word.len);
        if (at < decl.len && decl.ptr[at] == '(') {
            return word;
        }
        i += word.len;
    }
    return (GdSpan){.ptr = decl.ptr, .len = 0};
}

/** Keywords that introduce a type. A scoped enum may say one of the first two before its name. */
static const char *const GD_TYPE_WORDS[] = {"struct", "class", "union"};

/** Reads the name of an enum, also of a scoped one. */
static GdSpan gd_enum_name(GdSpan decl) {
    GdSpan word = gd_after_keyword(decl, "enum");
    for (size_t i = 0; i < sizeof GD_TYPE_WORDS / sizeof GD_TYPE_WORDS[0]; i++) {
        if (gd_span_is(word, GD_TYPE_WORDS[i])) {
            GdSpan rest = {.ptr = word.ptr, .len = decl.len - (size_t)(word.ptr - decl.ptr)};
            return gd_after_keyword(rest, GD_TYPE_WORDS[i]);
        }
    }
    return word;
}

/** Names the type a declaration starting with an aggregate keyword introduces, or returns false. */
static bool gd_tagged_symbol(GdSpan decl, GdSpan *name, GdSymKind *kind) {
    *name = gd_enum_name(decl);
    *kind = GD_SYM_ENUM;
    size_t count = sizeof GD_TYPE_WORDS / sizeof GD_TYPE_WORDS[0];
    for (size_t i = 0; name->len == 0 && i < count; i++) {
        *name = gd_after_keyword(decl, GD_TYPE_WORDS[i]);
        *kind = GD_SYM_TYPE;
    }
    return name->len > 0;
}

/** Names the type a typedef introduces, or returns false. */
static bool gd_typedef_symbol(GdSpan decl, GdSpan *name, GdSymKind *kind) {
    size_t skip = gd_blanks(decl, strlen("typedef"));
    GdSpan rest = {.ptr = decl.ptr + skip, .len = decl.len - skip};
    if (gd_tagged_symbol(rest, name, kind)) {
        return true;
    }
    *kind = GD_SYM_TYPEDEF;
    return gd_pointer_typedef(decl, name);
}

/** Names the symbol a declaration introduces and its kind, or returns false. */
static bool gd_decl_symbol(GdSpan decl, GdSpan *name, GdSymKind *kind) {
    if (decl.len == 0) {
        return false;
    }
    if (gd_span_starts(decl, "typedef")) {
        return gd_typedef_symbol(decl, name, kind);
    }
    if (memchr(decl.ptr, '(', decl.len) == nullptr && gd_tagged_symbol(decl, name, kind)) {
        return true;
    }
    *kind = GD_SYM_FUNCTION;
    *name = decl.ptr[0] != '#' ? gd_first_call_name(decl) : (GdSpan){.ptr = decl.ptr, .len = 0};
    return name->len > 0;
}

/** Copies one text buffer, which may be empty, into another. */
static void gd_buf_copy(GdBuf *dst, const GdBuf *src) {
    if (src->len > 0) {
        gd_buf_add(dst, src->data, src->len);
    }
}

/** Stores the symbol a docblock documents, when its declaration names one. */
static void gd_symbol_store(GdBlock *blk, GdSpan name, GdSymKind kind, int line, GdVec *syms) {
    GdDocSym *sym = gd_vec_push(syms);
    size_t n = name.len < sizeof sym->name - 1 ? name.len : sizeof sym->name - 1;
    memcpy(sym->name, name.ptr, n);
    sym->name[n] = '\0';
    sym->kind = kind;
    sym->line = line;
    gd_buf_copy(&sym->summary, &blk->summary);
    gd_buf_copy(&sym->behavior, &blk->behavior);
    gd_buf_copy(&sym->invariant, &blk->invariant);
    gd_buf_copy(&sym->hazard, &blk->hazard);
    /* The symbol takes the tags over, and the block is left with none to free. */
    sym->auth = blk->auth;
    blk->auth = gd_vec_make(sizeof(GdAuthTag));
}

void gd_parse_docblocks(const GdFile *file, GdBuf *module_desc, GdVec *syms) {
    GdLines lines = gd_lines_build(file->text, file->len);
    char *bare = gd_bare_text(file);
    size_t pos = 0;
    GdComment comment;
    while (gd_next_comment(file->text, file->len, &pos, &comment)) {
        if (!comment.doc) {
            continue;
        }
        GdBlock blk = gd_block_make(file->text, &comment, &lines);
        if (blk.is_module) {
            module_desc->len = 0;
            gd_buf_copy(module_desc, &blk.module);
        } else {
            GdBuf decl = {.data = nullptr, .len = 0, .cap = 0};
            gd_decl_after(bare, file->len, comment.end, &decl);
            GdSpan name;
            GdSymKind kind;
            if (decl.len > 0 &&
                gd_decl_symbol((GdSpan){.ptr = decl.data, .len = decl.len}, &name, &kind)) {
                gd_symbol_store(&blk, name, kind, gd_lines_of(&lines, comment.end), syms);
            }
            gd_buf_free(&decl);
        }
        gd_block_free(&blk);
    }
    free(bare);
    gd_lines_free(&lines);
}

void gd_docsym_free(GdDocSym *sym) {
    gd_buf_free(&sym->summary);
    gd_buf_free(&sym->behavior);
    gd_buf_free(&sym->invariant);
    gd_buf_free(&sym->hazard);
    gd_auth_free(&sym->auth);
}
