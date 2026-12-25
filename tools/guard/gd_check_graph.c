#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of a cycle or an unknown node in the module graph. */
static const char *const RULE_CYCLE = "graph.cycle";

/** Rule id of a file that no module claims. */
static const char *const RULE_UNCLASSIFIED = "graph.unclassified";

/** Rule id of an include from one module into a module it may not use. */
static const char *const RULE_EDGE = "graph.forbidden-edge";

/** Rule id of an include path that climbs out of its folder. */
static const char *const RULE_PARENT = "include.no-parent-traversal";

/** Rule id of a public header that includes a private header. */
static const char *const RULE_PRIVATE = "include.private-from-public";

/** Rule id of an include of a public header that is not declared. */
static const char *const RULE_UNKNOWN = "include.unknown-header";

/** Rule id of a CMake link that the module graph forbids. */
static const char *const RULE_LINK = "graph.cmake-forbidden-link";

/** The state of one module during the cycle search. */
typedef enum GdVisit { GD_VISIT_NEW, GD_VISIT_OPEN, GD_VISIT_DONE } GdVisit;

/** One declared module and the modules it may depend on. */
typedef struct GdModuleDef {
    char name[GD_NAME_CAP];
    GdVec deps;
} GdModuleDef;

/** One key to module pair, used for headers and sources. */
typedef struct GdPair {
    char key[GD_PATH_CAP];
    char value[GD_PATH_CAP];
} GdPair;

/** The module graph as declared by the config. */
typedef struct GdGraph {
    GdVec modules;
    GdVec headers;
    GdVec sources;
    GdVec abi;
} GdGraph;

/** Loads one pair record, a key word then a value word, into a pair vector. */
static void gd_load_pairs(const GdVec *records, GdVec *pairs) {
    for (size_t i = 0; i < records->count; i++) {
        GdVec words = gd_list_make();
        gd_split_words(gd_list_get(records, i), &words);
        if (words.count >= 2) {
            GdPair *pair = gd_vec_push(pairs);
            gd_copy(pair->key, sizeof pair->key, gd_list_get(&words, 0));
            gd_copy(pair->value, sizeof pair->value, gd_list_get(&words, 1));
        }
        gd_list_free(&words);
    }
}

/** Loads the module records, a name then its dependencies. */
static void gd_load_modules(const GdVec *records, GdVec *modules) {
    for (size_t i = 0; i < records->count; i++) {
        GdVec words = gd_list_make();
        gd_split_words(gd_list_get(records, i), &words);
        if (words.count >= 1) {
            GdModuleDef *def = gd_vec_push(modules);
            gd_copy(def->name, sizeof def->name, gd_list_get(&words, 0));
            def->deps = gd_list_make();
            for (size_t d = 1; d < words.count; d++) {
                gd_list_add(&def->deps, gd_list_get(&words, d));
            }
        }
        gd_list_free(&words);
    }
}

/** Builds the graph from the config records. */
static GdGraph gd_graph_load(const GdConfig *cfg) {
    GdGraph graph = {.modules = gd_vec_make(sizeof(GdModuleDef)),
                     .headers = gd_vec_make(sizeof(GdPair)),
                     .sources = gd_vec_make(sizeof(GdPair)),
                     .abi = gd_vec_make(sizeof(GdPair))};
    gd_load_modules(gd_cfg_list(cfg, GD_KEY_MODULE), &graph.modules);
    gd_load_pairs(gd_cfg_list(cfg, GD_KEY_HEADER), &graph.headers);
    gd_load_pairs(gd_cfg_list(cfg, GD_KEY_SOURCE), &graph.sources);
    gd_load_pairs(gd_cfg_list(cfg, GD_KEY_ABI_INCLUDE), &graph.abi);
    return graph;
}

/** Frees everything a graph owns. */
static void gd_graph_free(GdGraph *graph) {
    for (size_t i = 0; i < graph->modules.count; i++) {
        GdModuleDef *def = gd_vec_at(&graph->modules, i);
        gd_list_free(&def->deps);
    }
    gd_vec_free(&graph->modules);
    gd_vec_free(&graph->headers);
    gd_vec_free(&graph->sources);
    gd_vec_free(&graph->abi);
}

/** Finds a module by name, or returns null. */
static const GdModuleDef *gd_find_module(const GdGraph *graph, const char *name) {
    for (size_t i = 0; i < graph->modules.count; i++) {
        const GdModuleDef *def = gd_vec_at(&graph->modules, i);
        if (strcmp(def->name, name) == 0) {
            return def;
        }
    }
    return nullptr;
}

/** Looks a key up in a pair vector and returns its value, or null. */
static const char *gd_pair_find(const GdVec *pairs, const char *key) {
    for (size_t i = 0; i < pairs->count; i++) {
        const GdPair *pair = gd_vec_at(pairs, i);
        if (strcmp(pair->key, key) == 0) {
            return pair->value;
        }
    }
    return nullptr;
}

/** True when module from may use module to, which includes itself. */
static bool gd_may_use(const GdGraph *graph, const char *from, const char *to) {
    if (strcmp(from, to) == 0) {
        return true;
    }
    const GdModuleDef *def = gd_find_module(graph, from);
    return def != nullptr && gd_list_has(&def->deps, to);
}

/** Walks the dependencies of one module and returns false on a cycle or an unknown module. */
static bool gd_visit(const GdGraph *graph, size_t index, GdVisit *state) {
    if (state[index] == GD_VISIT_OPEN) {
        return false;
    }
    if (state[index] == GD_VISIT_DONE) {
        return true;
    }
    state[index] = GD_VISIT_OPEN;
    const GdModuleDef *def = gd_vec_at(&graph->modules, index);
    for (size_t d = 0; d < def->deps.count; d++) {
        const char *dep = gd_list_get(&def->deps, d);
        const GdModuleDef *target = gd_find_module(graph, dep);
        if (target == nullptr ||
            !gd_visit(graph, (size_t)(target - (const GdModuleDef *)graph->modules.data), state)) {
            return false;
        }
    }
    state[index] = GD_VISIT_DONE;
    return true;
}

/** Reports a cycle or an unknown dependency in the declared graph. */
static void gd_check_acyclic(const GdCtx *ctx, const GdGraph *graph, GdVec *out) {
    GdVisit *state = gd_xalloc(graph->modules.count * sizeof(GdVisit));
    for (size_t i = 0; i < graph->modules.count; i++) {
        state[i] = GD_VISIT_NEW;
    }
    for (size_t i = 0; i < graph->modules.count; i++) {
        if (!gd_visit(graph, i, state)) {
            const GdModuleDef *def = gd_vec_at(&graph->modules, i);
            gd_report(out, (GdSite){.rule = RULE_CYCLE, .path = ctx->cfg->path, .line = 1},
                      "the module graph has a cycle or an unknown node reachable from \"%s\"",
                      def->name);
            break;
        }
    }
    free(state);
}

/** Finds the module of a file, from the header map or the source map. */
static const char *gd_module_of(const GdCtx *ctx, const GdGraph *graph, const GdFile *file,
                                bool is_public) {
    if (!is_public) {
        return gd_pair_find(&graph->sources, file->path);
    }
    const char *root = gd_cfg_one(ctx->cfg, GD_KEY_INCLUDE_ROOT);
    if (!gd_path_in_dir(file->path, root)) {
        return nullptr;
    }
    return gd_pair_find(&graph->headers, file->path + strlen(root) + 1);
}

/** What one include check needs to know about the file and its module. */
typedef struct GdIncludeUnit {
    const GdCtx *ctx;
    const GdGraph *graph;
    const GdFile *file;
    const char *mine;
    bool is_public;
} GdIncludeUnit;

/** Checks one quoted include of a file against the graph. */
static void gd_check_include(const GdIncludeUnit *unit, const char *inc, int line, GdVec *out) {
    const char *prefix = gd_cfg_one(unit->ctx->cfg, GD_KEY_INCLUDE_PREFIX);
    GdSite site = {.rule = RULE_PARENT, .path = unit->file->path, .line = line};
    if (gd_find_text(gd_span_of(inc), "..") < strlen(inc)) {
        gd_report(out, site, "Cross module relative include \"%s\" is forbidden", inc);
        return;
    }
    if (!gd_starts_with(inc, prefix)) {
        site.rule = RULE_PRIVATE;
        if (unit->is_public) {
            gd_report(out, site, "Public header includes non public \"%s\"", inc);
        }
        return;
    }
    const char *theirs = gd_pair_find(&unit->graph->headers, inc);
    if (theirs == nullptr) {
        site.rule = RULE_UNKNOWN;
        gd_report(out, site, "Unknown public header \"%s\"", inc);
        return;
    }
    const char *abi = gd_pair_find(&unit->graph->abi, unit->file->path);
    bool allowed = abi != nullptr && strcmp(abi, inc) == 0;
    if (!allowed && !gd_may_use(unit->graph, unit->mine, theirs)) {
        site.rule = RULE_EDGE;
        gd_report(out, site, "Module \"%s\" cannot include \"%s\" (module \"%s\")", unit->mine, inc,
                  theirs);
    }
}

/** Reads the quoted name of an include directive, or returns false. */
static bool gd_quoted_include(GdSpan line, GdSpan *name) {
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(line, &word, &rest) || !gd_span_is(word, "include") || rest.len < 2 ||
        rest.ptr[0] != '"') {
        return false;
    }
    size_t end = 1;
    while (end < rest.len && rest.ptr[end] != '"') {
        end++;
    }
    *name = (GdSpan){.ptr = rest.ptr + 1, .len = end - 1};
    return end < rest.len;
}

/** Checks every include of one file. */
static void gd_check_file_includes(const GdCtx *ctx, const GdGraph *graph, const GdFile *file,
                                   bool is_public, GdVec *out) {
    const char *mine = gd_module_of(ctx, graph, file, is_public);
    if (mine == nullptr) {
        gd_report(out, (GdSite){.rule = RULE_UNCLASSIFIED, .path = file->path, .line = 1},
                  "file is not assigned to a module in the guard config");
        return;
    }
    GdIncludeUnit unit = {
        .ctx = ctx, .graph = graph, .file = file, .mine = mine, .is_public = is_public};
    size_t pos = 0;
    int number = 0;
    GdSpan line;
    GdSpan name;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        if (gd_quoted_include(line, &name)) {
            char inc[GD_PATH_CAP];
            size_t n = name.len < sizeof inc - 1 ? name.len : sizeof inc - 1;
            memcpy(inc, name.ptr, n);
            inc[n] = '\0';
            gd_check_include(&unit, inc, number, out);
        }
    }
}

/** One CMake link line: the target, what it links and where the line is. */
typedef struct GdLink {
    GdSpan target;
    GdSpan libs;
    int line;
} GdLink;

/**
 * Reads the CMake link call that opens on a line into the target and the libraries it links, or
 * returns false. The call may close on a later line, so stop is the end of the whole text.
 */
static bool gd_link_line(GdSpan line, const char *stop, const char *prefix, GdLink *link) {
    GdSpan text = gd_span_trim(line);
    static const char call[] = "target_link_libraries(";
    if (!gd_span_starts(text, call)) {
        return false;
    }
    const char *open = text.ptr + sizeof call - 1;
    text = gd_span_trim((GdSpan){.ptr = open, .len = (size_t)(stop - open)});
    size_t end = 0;
    while (end < text.len && !gd_is_space(text.ptr[end]) && text.ptr[end] != ')') {
        end++;
    }
    link->target = (GdSpan){.ptr = text.ptr, .len = end};
    GdSpan rest = gd_span_trim((GdSpan){.ptr = text.ptr + end, .len = text.len - end});
    bool scoped = gd_span_starts(rest, "PUBLIC") || gd_span_starts(rest, "PRIVATE") ||
                  gd_span_starts(rest, "INTERFACE");
    const char *close = memchr(rest.ptr, ')', rest.len);
    if (!scoped || close == nullptr || !gd_span_starts(link->target, prefix)) {
        return false;
    }
    link->libs = (GdSpan){.ptr = rest.ptr, .len = (size_t)(close - rest.ptr)};
    return true;
}

/** Returns a copy of a CMake text with every comment blanked, so no word of one counts. */
static char *gd_blank_cmake_comments(const char *text, size_t len) {
    char *code = gd_xalloc(len + 1);
    bool comment = false;
    for (size_t i = 0; i < len; i++) {
        comment = text[i] != '\n' && (comment || text[i] == '#');
        code[i] = comment ? ' ' : text[i];
    }
    code[len] = '\0';
    return code;
}

/** Checks one link line against the module graph. */
static void gd_check_link(const GdCtx *ctx, const GdGraph *graph, const GdLink *link, GdVec *out) {
    GdSpan target = link->target;
    GdSpan libs = link->libs;
    int line = link->line;
    const char *prefix = gd_cfg_one(ctx->cfg, GD_KEY_CMAKE_PREFIX);
    char from[GD_NAME_CAP];
    size_t n = target.len - strlen(prefix);
    n = n < sizeof from - 1 ? n : sizeof from - 1;
    memcpy(from, target.ptr + strlen(prefix), n);
    from[n] = '\0';
    if (gd_find_module(graph, from) == nullptr) {
        return;
    }
    GdVec words = gd_list_make();
    char *text = gd_xalloc(libs.len + 1);
    memcpy(text, libs.ptr, libs.len);
    text[libs.len] = '\0';
    gd_split_words(text, &words);
    for (size_t i = 1; i < words.count; i++) {
        const char *dep = gd_list_get(&words, i);
        if (!gd_starts_with(dep, prefix)) {
            continue;
        }
        const char *name = dep + strlen(prefix);
        if (gd_find_module(graph, name) != nullptr && !gd_may_use(graph, from, name)) {
            gd_report(out,
                      (GdSite){.rule = RULE_LINK,
                               .path = gd_cfg_one(ctx->cfg, GD_KEY_CMAKE_FILE),
                               .line = line},
                      "Target %.*s cannot link %s, the module graph forbids it", (int)target.len,
                      target.ptr, dep);
        }
    }
    free(text);
    gd_list_free(&words);
}

/** Checks the link lines of the CMake file named by the config. */
static void gd_check_cmake(const GdCtx *ctx, const GdGraph *graph, GdVec *out) {
    const char *name = gd_cfg_one(ctx->cfg, GD_KEY_CMAKE_FILE);
    const GdFile *file = name != nullptr ? gd_tree_find(ctx->tree, name) : nullptr;
    if (file == nullptr) {
        return;
    }
    const char *prefix = gd_cfg_one(ctx->cfg, GD_KEY_CMAKE_PREFIX);
    char *code = gd_blank_cmake_comments(file->text, file->len);
    size_t pos = 0;
    int number = 0;
    GdSpan line;
    GdLink link = {.line = 0};
    while (gd_next_line(code, file->len, &pos, &line)) {
        number++;
        link.line = number;
        if (gd_link_line(line, code + file->len, prefix, &link)) {
            gd_check_link(ctx, graph, &link, out);
        }
    }
    free(code);
}

void gd_check_graph(const GdCtx *ctx, GdVec *out) {
    GdGraph graph = gd_graph_load(ctx->cfg);
    if (graph.modules.count > 0) {
        gd_check_acyclic(ctx, &graph, out);
        const GdConfig *cfg = ctx->cfg;
        for (size_t i = 0; i < ctx->tree->files.count; i++) {
            const GdFile *file = gd_tree_at(ctx->tree, i);
            bool header = gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_HEADER_DIRS)) &&
                          gd_ends_with(file->path, ".h");
            bool source = gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_SOURCE_DIRS)) &&
                          gd_is_source_ext(file->path, gd_cfg_cpp(cfg));
            if (header || source) {
                gd_check_file_includes(ctx, &graph, file, header, out);
            }
        }
        gd_check_cmake(ctx, &graph, out);
    }
    gd_graph_free(&graph);
}
