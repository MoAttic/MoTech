#include "gd_clean.h"

#include <stdlib.h>
#include <string.h>

#include "gd_code.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id for a baseline line that no longer matches the real debt. */
static const char *const RULE_STALE = "clean.baseline-stale";

/** Rule id for a baseline line or file that cannot be used. */
static const char *const RULE_BASELINE = "clean.baseline-invalid";

/** Number of words in one baseline line: rule, path and count. */
enum { GD_BASELINE_WORDS = 3 };

void gd_judge_each_word(const GdParsed *parsed, const char *word, GdWordFn judge, GdVec *out) {
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t from = 0;
    size_t at = 0;
    while (gd_next_whole_word(code, &from, word, &at)) {
        judge(parsed, code, at, out);
    }
    free(text);
}

GdVec gd_registry_make(void) {
    return gd_vec_make(sizeof(GdRule));
}

bool gd_registry_add(GdVec *registry, GdRule rule) {
    for (size_t i = 0; i < registry->count; i++) {
        const GdRule *held = gd_vec_at(registry, i);
        if (strcmp(held->id, rule.id) == 0) {
            return false;
        }
    }
    *(GdRule *)gd_vec_push(registry) = rule;
    return true;
}

GdVec gd_registry_default(void) {
    static const GdRule builtin[] = {
        {"clean.function-size", gd_judge_function_size, GD_REACH_CLEAN},
        {"clean.undocumented", gd_judge_undocumented, GD_REACH_CLEAN},
        {"clean.doc-signature", gd_judge_doc_signature, GD_REACH_CLEAN},
        {"clean.function-complexity", gd_judge_complexity, GD_REACH_CLEAN},
        {"clean.nesting", gd_judge_nesting, GD_REACH_CLEAN},
        {"clean.duplicate-code", gd_judge_duplicate, GD_REACH_CLEAN},
        {"clean.cognitive-complexity", gd_judge_cognitive, GD_REACH_CLEAN},
        {"clean.parameters", gd_judge_parameters, GD_REACH_CLEAN},
        {"clean.repeated-literal", gd_judge_repeated_literal, GD_REACH_CLEAN},
        {"clean.magic-number", gd_judge_magic_number, GD_REACH_CLEAN},
        {"clean.env-forbidden", gd_judge_env, GD_REACH_CLEAN},
        {"clean.commented-code", gd_judge_commented_code, GD_REACH_CLEAN},
        {"clean.ternary", gd_judge_ternary, GD_REACH_CLEAN},
        {"clean.boolean-chain", gd_judge_boolean_chain, GD_REACH_CLEAN},
        {"clean.no-void-error-discard", gd_judge_void_discard, GD_REACH_WIDE},
        {"clean.no-local-extern", gd_judge_local_extern, GD_REACH_WIDE},
        {"clean.no-bare-long", gd_judge_bare_long, GD_REACH_WIDE},
        {"clean.no-pointer-punning", gd_judge_pointer_punning, GD_REACH_BUILD},
        {"safety.unchecked-allocation", gd_judge_unchecked_allocation, GD_REACH_WIDE},
        {"boundary.game-feature", gd_judge_game_feature, GD_REACH_ALL},
        {"boundary.genre-word", gd_judge_genre_word, GD_REACH_SCHEMA},
        {"boundary.utf8-passthrough", gd_judge_utf8_passthrough, GD_REACH_WIDE},
        {"boundary.port-identifier", gd_judge_port_identifier, GD_REACH_ALL},
        {"boundary.engine-alias", gd_judge_engine_alias, GD_REACH_CLEAN},
        {"boundary.engine-definition", gd_judge_engine_definition, GD_REACH_CLEAN},
        {"boundary.canonical-options", gd_judge_canonical_options, GD_REACH_CLEAN},
    };
    GdVec registry = gd_registry_make();
    for (size_t i = 0; i < sizeof builtin / sizeof builtin[0]; i++) {
        (void)gd_registry_add(&registry, builtin[i]);
    }
    return registry;
}

/** Records the function a docblocked prototype declares, if the text before the stop is one. */
static void gd_declared_from(const GdFile *file, size_t from, GdVec *names) {
    const char *rest = file->text + from;
    size_t room = file->len - from;
    size_t stop = 0;
    while (stop < room && rest[stop] != ';' && rest[stop] != '{') {
        stop++;
    }
    GdSpan decl = gd_span_trim((GdSpan){.ptr = rest, .len = stop});
    bool callable = memchr(decl.ptr, '(', decl.len) != nullptr;
    if (callable && !gd_span_starts(decl, "typedef") && !gd_span_starts(decl, "#")) {
        char name[GD_NAME_CAP];
        gd_function_name(decl, name, sizeof name);
        if (name[0] != '\0') {
            gd_list_add(names, name);
        }
    }
}

void gd_collect_declared(const GdTree *tree, const GdConfig *cfg, GdVec *names) {
    const GdVec *clean = gd_cfg_list(cfg, GD_KEY_CLEAN_DIRS);
    const GdVec *headers = gd_cfg_list(cfg, GD_KEY_HEADER_DIRS);
    for (size_t i = 0; i < tree->files.count; i++) {
        const GdFile *file = gd_tree_at(tree, i);
        bool inside = gd_path_under(file->path, clean) || gd_path_under(file->path, headers);
        if (!inside || !gd_is_header(file->path)) {
            continue;
        }
        size_t pos = 0;
        GdComment comment;
        while (gd_next_comment(file->text, file->len, &pos, &comment)) {
            if (comment.doc) {
                gd_declared_from(file, comment.end, names);
            }
        }
    }
}

/**
 * Parses one file and runs the rules that reach it, returning the function count of a clean
 * file and zero for a file that only the wide rules read.
 */
static size_t gd_judge_file(const GdFile *file, const GdCleanFile *shared, const GdVec *registry,
                            GdVec *out) {
    GdParsed parsed;
    gd_parse(&parsed, file->path, file->text, file->len);
    GdCleanFile clean = *shared;
    clean.parsed = &parsed;
    for (size_t i = 0; i < registry->count; i++) {
        const GdRule *rule = gd_vec_at(registry, i);
        if (shared->clean || rule->reach != GD_REACH_CLEAN) {
            rule->judge(&clean, out);
        }
    }
    size_t judged = shared->clean ? parsed.funcs.count : 0;
    gd_parsed_free(&parsed);
    return judged;
}

/** The narrowest reach a rule needs to read a file that is never parsed as C. */
static GdReach gd_text_reach(const GdCleanFile *file) {
    if (file->schema) {
        return GD_REACH_SCHEMA;
    }
    if (file->cmake) {
        return GD_REACH_BUILD;
    }
    return GD_REACH_ALL;
}

/** Runs the rules that reach a file which is read as text and never parsed as C. */
static void gd_judge_text(const GdFile *file, const GdCleanFile *shared, const GdVec *registry,
                          GdVec *out) {
    GdParsed parsed = {.path = file->path, .raw = file->text, .len = file->len};
    parsed.lines = gd_lines_build(file->text, file->len);
    GdCleanFile clean = *shared;
    clean.parsed = &parsed;
    GdReach least = gd_text_reach(shared);
    for (size_t i = 0; i < registry->count; i++) {
        const GdRule *rule = gd_vec_at(registry, i);
        if (rule->reach >= least) {
            rule->judge(&clean, out);
        }
    }
    gd_parsed_free(&parsed);
}

/** True for a shader and for a C++ file, which a C profile does not parse. */
static bool gd_is_text_code(const char *path) {
    return gd_ends_with(path, ".glsl") || gd_is_source_ext(path, true);
}

/** True when a header or a source line of the config gives the file to an optional module. */
static bool gd_in_genre_module(const GdConfig *cfg, const char *path) {
    char module[GD_NAME_CAP];
    bool found = gd_cfg_pair(cfg, GD_KEY_SOURCE, path, module, sizeof module);
    const char *root = gd_cfg_one(cfg, GD_KEY_INCLUDE_ROOT);
    bool under_root = !found && root != nullptr && gd_starts_with(path, root);
    if (under_root && path[strlen(root)] == '/') {
        found = gd_cfg_pair(cfg, GD_KEY_HEADER, path + strlen(root) + 1, module, sizeof module);
    }
    return found && gd_list_has(gd_cfg_list(cfg, GD_KEY_GENRE_MODULES), module);
}

size_t gd_run_clean(const GdTree *tree, const GdConfig *cfg, const GdVec *registry, GdVec *out) {
    GdVec declared = gd_list_make();
    gd_collect_declared(tree, cfg, &declared);
    const GdVec *dirs = gd_cfg_list(cfg, GD_KEY_CLEAN_DIRS);
    const GdVec *wide = gd_cfg_list(cfg, GD_KEY_SUPPRESS_DIRS);
    bool cpp = gd_cfg_cpp(cfg);
    GdClones clones = gd_clones_make();
    size_t judged = 0;
    for (size_t i = 0; i < tree->files.count; i++) {
        const GdFile *file = gd_tree_at(tree, i);
        bool inside = gd_path_under(file->path, dirs);
        bool read = inside || gd_path_under(file->path, wide);
        GdCleanFile shared = {.parsed = nullptr,
                              .declared = &declared,
                              .features = gd_cfg_list(cfg, GD_KEY_GAME_FEATURES),
                              .genre_words = gd_cfg_list(cfg, GD_KEY_GENRE_WORDS),
                              .port_prefixes = gd_cfg_list(cfg, GD_KEY_PORT_PREFIXES),
                              .engine_prefixes = gd_cfg_list(cfg, GD_KEY_ENGINE_PREFIXES),
                              .engine = gd_cfg_engine(cfg),
                              .clones = &clones,
                              .max_complexity = gd_cfg_count(cfg, GD_KEY_MAX_COMPLEXITY),
                              .env_allowed =
                                  gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_ENV_ALLOW)),
                              .clean = inside && !gd_is_fixture(file->path),
                              .cmake = gd_is_cmake(file->path),
                              .schema = gd_ends_with(file->path, ".schema.json"),
                              .optional_module = gd_in_genre_module(cfg, file->path),
                              .utf8_owner = gd_list_has(gd_cfg_list(cfg, GD_KEY_UTF8_OWNER),
                                                        file->path)};
        bool parsed = read && gd_is_source_ext(file->path, cpp);
        bool text = read && gd_is_text_code(file->path);
        if (parsed) {
            judged += gd_judge_file(file, &shared, registry, out);
        } else if (shared.cmake || shared.schema || text) {
            gd_judge_text(file, &shared, registry, out);
        }
    }
    gd_clones_report(&clones, (size_t)gd_cfg_count(cfg, GD_KEY_DUPLICATE_MIN_TOKENS), out);
    gd_clones_free(&clones);
    gd_list_free(&declared);
    return judged;
}

/** Reads one baseline line into an entry, reporting it when it is malformed. */
static bool gd_baseline_line(GdSpan line, GdBaseEntry *entry) {
    char *text = gd_xalloc(line.len + 1);
    memcpy(text, line.ptr, line.len);
    text[line.len] = '\0';
    GdVec words = gd_list_make();
    gd_split_words(text, &words);
    int count = words.count == GD_BASELINE_WORDS ? gd_parse_count(gd_list_get(&words, 2)) : -1;
    if (count >= 0) {
        gd_copy(entry->rule, sizeof entry->rule, gd_list_get(&words, 0));
        gd_copy(entry->path, sizeof entry->path, gd_list_get(&words, 1));
        entry->count = count;
    }
    gd_list_free(&words);
    free(text);
    return count >= 0;
}

bool gd_baseline_load(const GdTree *tree, const GdConfig *cfg, GdVec *entries, GdVec *out) {
    const char *where = gd_cfg_one(cfg, GD_KEY_BASELINE);
    const GdFile *file = gd_tree_find(tree, where);
    if (file == nullptr) {
        gd_report(out, (GdSite){.rule = RULE_BASELINE, .path = where, .line = 0},
                  "the baseline file named by the config does not exist");
        return false;
    }
    bool ok = true;
    size_t pos = 0;
    int number = 0;
    GdSpan line;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        if (gd_span_trim(line).len == 0) {
            continue;
        }
        GdBaseEntry entry;
        if (gd_baseline_line(line, &entry)) {
            *(GdBaseEntry *)gd_vec_push(entries) = entry;
        } else {
            gd_report(out, (GdSite){.rule = RULE_BASELINE, .path = where, .line = number},
                      "expected rule path count");
            ok = false;
        }
    }
    return ok;
}

/** Finds the group of a rule and path, or null. */
static GdBaseEntry *gd_group_find(const GdVec *groups, const char *rule, const char *path) {
    for (size_t i = 0; i < groups->count; i++) {
        GdBaseEntry *group = gd_vec_at(groups, i);
        if (strcmp(group->rule, rule) == 0 && strcmp(group->path, path) == 0) {
            return group;
        }
    }
    return nullptr;
}

/** Orders two groups by rule and then path. */
static int gd_group_order(const void *left, const void *right) {
    const GdBaseEntry *a = left;
    const GdBaseEntry *b = right;
    int by_rule = strcmp(a->rule, b->rule);
    return by_rule != 0 ? by_rule : strcmp(a->path, b->path);
}

/** Adds up the debt of the findings per rule and file into sorted groups. */
static GdVec gd_group_counts(const GdVec *found) {
    GdVec groups = gd_vec_make(sizeof(GdBaseEntry));
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        GdBaseEntry *group = gd_group_find(&groups, item->rule, item->path);
        if (group == nullptr) {
            group = gd_vec_push(&groups);
            gd_copy(group->rule, sizeof group->rule, item->rule);
            gd_copy(group->path, sizeof group->path, item->path);
        }
        group->count += item->debt;
    }
    if (groups.count > 1) {
        qsort(groups.data, groups.count, sizeof(GdBaseEntry), gd_group_order);
    }
    return groups;
}

void gd_baseline_keep(GdVec *entries, GdDebt owner) {
    size_t kept = 0;
    for (size_t i = 0; i < entries->count; i++) {
        GdBaseEntry entry = *(const GdBaseEntry *)gd_vec_at(entries, i);
        bool tidy = gd_starts_with(entry.rule, GD_TIDY_FAMILY);
        if (tidy == (owner == GD_DEBT_TIDY)) {
            *(GdBaseEntry *)gd_vec_at(entries, kept) = entry;
            kept++;
        }
    }
    entries->count = kept;
}

void gd_baseline_excess(const GdVec *found, const GdVec *allowed, GdVec *out) {
    GdVec groups = gd_group_counts(found);
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        const GdBaseEntry *have = gd_group_find(&groups, item->rule, item->path);
        const GdBaseEntry *limit = gd_group_find(allowed, item->rule, item->path);
        if (have->count > (limit != nullptr ? limit->count : 0)) {
            *(GdFinding *)gd_vec_push(out) = *item;
        }
    }
    gd_vec_free(&groups);
}

void gd_baseline_stale(const GdVec *found, const GdVec *allowed, const char *where, GdVec *out) {
    GdVec groups = gd_group_counts(found);
    for (size_t i = 0; i < allowed->count; i++) {
        const GdBaseEntry *limit = gd_vec_at(allowed, i);
        const GdBaseEntry *have = gd_group_find(&groups, limit->rule, limit->path);
        int real = have != nullptr ? have->count : 0;
        if (real < limit->count) {
            gd_report(out, (GdSite){.rule = RULE_STALE, .path = where, .line = 0},
                      "%s %s now has %d, baseline says %d, lower the baseline line", limit->rule,
                      limit->path, real, limit->count);
        }
    }
    gd_vec_free(&groups);
}

void gd_baseline_render(const GdVec *found, GdBuf *out) {
    GdVec groups = gd_group_counts(found);
    for (size_t i = 0; i < groups.count; i++) {
        const GdBaseEntry *group = gd_vec_at(&groups, i);
        gd_buf_addf(out, "%s %s %d\n", group->rule, group->path, group->count);
    }
    gd_vec_free(&groups);
}
