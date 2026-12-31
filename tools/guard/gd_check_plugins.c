#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of a plugin that includes a header of the engine outside the public list. */
static const char *const RULE_PRIVATE = "plugin.public-headers-only";

/** Rule id of a plugin include that leaves the folder of the plugin. */
static const char *const RULE_SCOPE = "plugin.own-folder";

/** Rule id of an engine file that names a plugin. */
static const char *const RULE_NAMED = "plugin.engine-names-plugin";

/** Rule id of an engine file that names a service of a plugin. */
static const char *const RULE_SERVICE = "plugin.engine-names-service";

/** Rule id of a plugin folder that cannot build alone. */
static const char *const RULE_ALONE = "plugin.builds-alone";

/** Rule id of a plugin whose build does not take the lint profile. */
static const char *const RULE_PROFILE = "plugin.lint-profile";

/** The build file every plugin folder holds. */
static const char *const GD_BUILD_FILE = "CMakeLists.txt";

/** The only input a plugin build takes. */
static const char *const GD_BUILD_INPUT = "MOTECH_SOURCE_DIR";

/** The command that puts the warnings and the bounds traps into a target. */
static const char *const GD_BUILD_PROFILE = "motech_lint_profile";

/** The plugin folder of the config with its name length, and the list of public headers. */
typedef struct GdPlugins {
    const GdCtx *ctx;
    const char *dir;
    const char *prefix;
} GdPlugins;

/** Copies the folder of the plugin that owns a path, such as plugins/name, or returns false. */
static bool gd_plugin_root(const GdPlugins *p, const char *path, char *out, size_t cap) {
    if (!gd_path_in_dir(path, p->dir)) {
        return false;
    }
    const char *name = path + strlen(p->dir) + 1;
    const char *slash = strchr(name, '/');
    if (slash == nullptr) {
        return false;
    }
    gd_copy(out, cap, path);
    out[slash - path] = '\0';
    return true;
}

/** Reads the name of an include line in quotes or angle brackets, or returns false. */
static bool gd_included(GdSpan line, char *out, size_t cap, bool *quoted) {
    GdSpan word;
    GdSpan rest;
    bool include = gd_directive(line, &word, &rest) && gd_span_is(word, "include");
    if (!include || rest.len < 2) {
        return false;
    }
    if (rest.ptr[0] != '"' && rest.ptr[0] != '<') {
        return false;
    }
    *quoted = rest.ptr[0] == '"';
    char close = *quoted ? '"' : '>';
    size_t len = 0;
    while (1 + len < rest.len && rest.ptr[1 + len] != close && len + 1 < cap) {
        out[len] = rest.ptr[1 + len];
        len++;
    }
    out[len] = '\0';
    return len > 0;
}

/** True when the config declares this public header. */
static bool gd_is_declared(const GdPlugins *p, const char *header) {
    char module[GD_NAME_CAP];
    return gd_cfg_pair(p->ctx->cfg, GD_KEY_HEADER, header, module, sizeof module);
}

/** True when a file of the plugin ends in the included path. */
static bool gd_in_plugin(const GdPlugins *p, const char *root, const char *included) {
    char tail[GD_PATH_CAP];
    gd_join("", included, tail, sizeof tail);
    size_t want = strlen(tail);
    for (size_t i = 0; i < p->ctx->tree->files.count; i++) {
        const char *path = gd_tree_at(p->ctx->tree, i)->path;
        size_t len = strlen(path);
        bool nested = gd_path_in_dir(path, root) && len > want && path[len - want - 1] == '/';
        if (nested && strcmp(path + len - want, tail) == 0) {
            return true;
        }
    }
    return false;
}

/** One include line of a plugin file. */
typedef struct GdPluginInclude {
    const char *root;
    const char *name;
    bool quoted;
} GdPluginInclude;

/** Checks one include of a plugin file. */
static void gd_plugin_include(const GdPlugins *p, const GdPluginInclude *inc, GdSite site,
                              GdVec *out) {
    if (gd_starts_with(inc->name, p->prefix)) {
        if (!gd_is_declared(p, inc->name)) {
            site.rule = RULE_PRIVATE;
            gd_report(out, site, "\"%s\" is not a public header of the engine", inc->name);
        }
        return;
    }
    bool climbs =
        inc->name[0] == '/' || gd_find_text(gd_span_of(inc->name), "..") < strlen(inc->name);
    bool strays = !climbs && inc->quoted && !gd_in_plugin(p, inc->root, inc->name);
    if (climbs || strays) {
        site.rule = RULE_SCOPE;
        gd_report(out, site,
                  "\"%s\" is no file of this plugin. Outside code uses angle brackets and "
                  "comes from the build file",
                  inc->name);
    }
}

/** Checks every include of one plugin file, with comments blanked so none hides a directive. */
static void gd_plugin_file(const GdPlugins *p, const char *root, const GdFile *file, GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    GdSite site = {.path = file->path, .line = 0};
    while (gd_next_line(code, file->len, &pos, &line)) {
        char name[GD_PATH_CAP];
        bool quoted = false;
        site.line++;
        if (gd_included(line, name, sizeof name, &quoted)) {
            GdPluginInclude inc = {.root = root, .name = name, .quoted = quoted};
            gd_plugin_include(p, &inc, site, out);
        }
    }
    free(code);
}

/** Returns the part of a build file line before its comment. */
static GdSpan gd_build_code(GdSpan line) {
    const char *comment = memchr(line.ptr, '#', line.len);
    if (comment != nullptr) {
        line.len = (size_t)(comment - line.ptr);
    }
    return line;
}

/** True when a build file line holds a path part that is two dots, with or without a slash. */
static bool gd_climbs(GdSpan code) {
    for (size_t i = 0; i + 1 < code.len; i++) {
        bool dots = code.ptr[i] == '.' && code.ptr[i + 1] == '.';
        bool opens = i == 0 || strchr("/ \t\"(;=:", code.ptr[i - 1]) != nullptr;
        bool ends = i + 2 >= code.len || strchr("/ \t\r\")>;:", code.ptr[i + 2]) != nullptr;
        if (dots && opens && ends) {
            return true;
        }
    }
    return false;
}

/** Checks that a plugin build takes the engine and the lint profile and stays in its folder. */
static void gd_plugin_build(const GdFile *build, GdSite site, GdVec *out) {
    bool takes_input = false;
    bool takes_profile = false;
    bool reaches_out = false;
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(build->text, build->len, &pos, &line)) {
        GdSpan code = gd_build_code(line);
        takes_input = takes_input || gd_find_word(code, GD_BUILD_INPUT) < code.len;
        takes_profile = takes_profile || gd_find_word(code, GD_BUILD_PROFILE) < code.len;
        reaches_out = reaches_out || gd_climbs(code);
    }
    if (!takes_input) {
        gd_report(out, site, "the build file must take the engine from %s", GD_BUILD_INPUT);
    }
    if (reaches_out) {
        gd_report(out, site, "the build file must not reach outside its folder");
    }
    if (!takes_profile) {
        site.rule = RULE_PROFILE;
        gd_report(out, site,
                  "the build file must call %s, or a bad index in the plugin stops no player build",
                  GD_BUILD_PROFILE);
    }
}

/** Writes the public header that a plugin folder must hold, such as include/motech_name.h. */
static void gd_plugin_header(const GdPlugins *p, const char *root, GdBuf *out) {
    gd_buf_addf(out, "%s/include/%s%s.h", root, gd_cfg_one(p->ctx->cfg, GD_KEY_SYMBOL_PREFIX),
                gd_basename(root));
}

/** Checks that a plugin folder holds its build file and its public header. */
static void gd_plugin_folder(const GdPlugins *p, const char *root, GdVec *out) {
    char path[GD_PATH_CAP];
    gd_join(root, GD_BUILD_FILE, path, sizeof path);
    GdSite site = {.rule = RULE_ALONE, .path = root, .line = 1};
    const GdFile *build = gd_tree_find(p->ctx->tree, path);
    if (build == nullptr) {
        gd_report(out, site, "a plugin folder needs its own %s", GD_BUILD_FILE);
    } else {
        gd_plugin_build(build, site, out);
    }
    GdBuf header = {.data = nullptr, .len = 0, .cap = 0};
    gd_plugin_header(p, root, &header);
    if (gd_tree_find(p->ctx->tree, header.data) == nullptr) {
        gd_report(out, site, "the public header %s is missing", header.data);
    }
    gd_buf_free(&header);
}

/** True when an included name is the public header of any plugin. */
static bool gd_is_plugin_header(const GdPlugins *p, const char *name) {
    for (size_t i = 0; i < p->ctx->tree->files.count; i++) {
        const char *path = gd_tree_at(p->ctx->tree, i)->path;
        char root[GD_PATH_CAP];
        char include[GD_PATH_CAP];
        if (gd_plugin_root(p, path, root, sizeof root)) {
            gd_join(root, "include", include, sizeof include);
            if (gd_path_in_dir(path, include) && strcmp(path + strlen(include) + 1, name) == 0) {
                return true;
            }
        }
    }
    return false;
}

/** True when an included name leads into the plugin folder, also after it climbs out first. */
static bool gd_enters_plugins(const GdPlugins *p, const char *name) {
    char plain[GD_PATH_CAP];
    gd_normpath(name, plain, sizeof plain);
    const char *at = plain;
    while (gd_starts_with(at, "../")) {
        at += strlen("../");
    }
    return gd_path_in_dir(at, p->dir);
}

/** True when an included name leads into the plugin tree or names a header of a plugin. */
static bool gd_reaches_plugin(const GdPlugins *p, const char *name) {
    return gd_enters_plugins(p, name) || gd_is_plugin_header(p, name);
}

/** Checks that an engine file includes no header of a plugin. */
static void gd_engine_file(const GdPlugins *p, const GdFile *file, GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    GdSite site = {.rule = RULE_NAMED, .path = file->path, .line = 0};
    while (gd_next_line(code, file->len, &pos, &line)) {
        char name[GD_PATH_CAP];
        bool quoted = false;
        site.line++;
        bool included = gd_included(line, name, sizeof name, &quoted);
        if (included && gd_reaches_plugin(p, name)) {
            gd_report(out, site, "the engine must not include the plugin header \"%s\"", name);
        }
    }
    free(code);
}

/** Checks one text of an engine file, its path or a line, for the names of services. */
static void gd_service_text(const GdPlugins *p, GdSpan text, GdSite site, GdVec *out) {
    const GdVec *names = gd_cfg_list(p->ctx->cfg, GD_KEY_SERVICE_NAMES);
    for (size_t i = 0; i < names->count; i++) {
        const char *name = *(const char *const *)gd_vec_at(names, i);
        if (gd_find_part(text, name) < text.len) {
            gd_report(out, site, "the engine must not name the service \"%s\"", name);
        }
    }
}

/** Checks the path and every line of an engine file, comments too, for the names of services. */
static void gd_service_file(const GdPlugins *p, const GdFile *file, GdVec *out) {
    GdSite site = {.rule = RULE_SERVICE, .path = file->path, .line = 1};
    gd_service_text(p, gd_span_of(file->path), site, out);
    size_t pos = 0;
    GdSpan line;
    site.line = 0;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        site.line++;
        gd_service_text(p, line, site, out);
    }
}

/** Checks that no code line of the engine build file names the plugin folder. */
static void gd_engine_build(const GdPlugins *p, GdVec *out) {
    const char *name = gd_cfg_one(p->ctx->cfg, GD_KEY_CMAKE_FILE);
    const GdFile *file = name != nullptr ? gd_tree_find(p->ctx->tree, name) : nullptr;
    if (file == nullptr) {
        return;
    }
    gd_service_file(p, file, out);
    size_t pos = 0;
    GdSpan line;
    GdSite site = {.rule = RULE_NAMED, .path = file->path, .line = 0};
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        site.line++;
        GdSpan code = gd_build_code(line);
        if (gd_find_word(code, p->dir) < code.len) {
            gd_report(out, site, "the engine build must not name the folder \"%s\"", p->dir);
        }
    }
}

void gd_check_plugins(const GdCtx *ctx, GdVec *out) {
    GdPlugins p = {.ctx = ctx,
                   .dir = gd_cfg_one(ctx->cfg, GD_KEY_PLUGIN_DIR),
                   .prefix = gd_cfg_one(ctx->cfg, GD_KEY_INCLUDE_PREFIX)};
    if (p.dir == nullptr) {
        return;
    }
    char last[GD_PATH_CAP] = "";
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        char root[GD_PATH_CAP];
        if (gd_plugin_root(&p, file->path, root, sizeof root)) {
            if (strcmp(root, last) != 0) { /* the tree is sorted, so a folder comes up once */
                gd_plugin_folder(&p, root, out);
                gd_copy(last, sizeof last, root);
            }
            if (gd_is_source_ext(file->path, true)) {
                gd_plugin_file(&p, root, file, out);
            }
        } else if (gd_path_under(file->path, gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS)) ||
                   gd_path_under(file->path, gd_cfg_list(ctx->cfg, GD_KEY_SOURCE_DIRS))) {
            gd_engine_file(&p, file, out);
            gd_service_file(&p, file, out);
        }
    }
    gd_engine_build(&p, out);
}
