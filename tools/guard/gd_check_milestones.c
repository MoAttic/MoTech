#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_code.h"
#include "gd_parse.h"
#include "gd_paths.h"
#include "gd_text.h"

/** One source file of the port, parsed once. The code keeps its preprocessor lines. */
typedef struct GdUnit {
    const char *path;
    char *code;
    size_t len;
    GdParsed parsed;
} GdUnit;

/** The port under judgement: its units, without the two declared tests, and the config. */
typedef struct GdPort {
    const GdCtx *ctx;
    GdVec units;
    GdVec *out;
} GdPort;

/** Rule ids of the gates. */
static const char *const GD_SOURCES = "milestone.sources";
static const char *const GD_OWNER = "milestone.owner";
static const char *const GD_STRAY = "milestone.stray";
static const char *const GD_UNREACHED = "milestone.unreached";
static const char *const GD_UNTESTED = "milestone.untested";

/** Returns unit number index of the port. */
static const GdUnit *gd_unit_at(const GdPort *port, size_t index) {
    return gd_vec_at(&port->units, index);
}

/** True for a C or C++ file of the active profile. */
static bool gd_is_unit(const GdPort *port, const char *path) {
    return gd_is_source_ext(path, gd_cfg_cpp(port->ctx->cfg));
}

/** Parses one file into a unit. */
static void gd_unit_make(GdUnit *unit, const GdFile *file) {
    unit->path = file->path;
    unit->len = file->len;
    unit->code = gd_strip_code(file->text, file->len);
    gd_parse(&unit->parsed, file->path, file->text, file->len);
}

/** Frees one unit. */
static void gd_unit_free(GdUnit *unit) {
    free(unit->code);
    gd_parsed_free(&unit->parsed);
}

/** Returns the unit of a path among the sources, or null. */
static const GdUnit *gd_unit_find(const GdPort *port, const char *path) {
    for (size_t i = 0; i < port->units.count; i++) {
        if (strcmp(gd_unit_at(port, i)->path, path) == 0) {
            return gd_unit_at(port, i);
        }
    }
    return nullptr;
}

/** True when the path is one of the declared tests, which are not game code. */
static bool gd_is_declared_test(const GdConfig *cfg, const char *path) {
    const char *rng = gd_cfg_one(cfg, GD_KEY_RNG_TEST);
    const char *timing = gd_cfg_one(cfg, GD_KEY_TIMING_TEST);
    bool seeded = rng != nullptr && strcmp(rng, path) == 0;
    bool clocked = timing != nullptr && strcmp(timing, path) == 0;
    return seeded || clocked;
}

/** Loads the units of one source folder and reports a folder that holds none. */
static void gd_load_dir(GdPort *port, const char *dir) {
    const GdConfig *cfg = port->ctx->cfg;
    const GdVec *skip = gd_cfg_list(cfg, GD_KEY_SKIP_DIRS);
    size_t found = 0;
    for (size_t i = 0; i < port->ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(port->ctx->tree, i);
        bool wanted = gd_path_in_dir(file->path, dir) && gd_is_unit(port, file->path) &&
                      !gd_is_skipped(file->path, skip);
        found += wanted ? 1 : 0;
        if (wanted && !gd_is_declared_test(cfg, file->path) &&
            gd_unit_find(port, file->path) == nullptr) {
            gd_unit_make(gd_vec_push(&port->units), file);
        }
    }
    if (found == 0) {
        gd_report(port->out, (GdSite){.rule = GD_SOURCES, .path = dir, .line = 0},
                  "milestone_dirs names a folder with no C or C++ file");
    }
}

/** True when the position lies inside the body of a function. */
static bool gd_in_body(const GdUnit *unit, size_t at) {
    for (size_t i = 0; i < unit->parsed.funcs.count; i++) {
        const GdFunc *func = gd_vec_at(&unit->parsed.funcs, i);
        if (at > func->body_off && at < func->end_off) {
            return true;
        }
    }
    return false;
}

/** Returns the position after the parenthesis that closes the one at open, or the length. */
static size_t gd_after_paren(GdSpan code, size_t open) {
    int depth = 0;
    for (size_t i = open; i < code.len; i++) {
        depth += code.ptr[i] == '(' ? 1 : 0;
        depth -= code.ptr[i] == ')' ? 1 : 0;
        if (depth == 0) {
            return i + 1;
        }
    }
    return code.len;
}

/** True when a type word or a pointer star stands before the position. */
static bool gd_is_typed(GdSpan code, size_t at) {
    while (at > 0 && gd_is_space(code.ptr[at - 1])) {
        at--;
    }
    if (at == 0) {
        return false;
    }
    return gd_is_word(code.ptr[at - 1]) || code.ptr[at - 1] == '*';
}

/**
 * True when the name at this position is declared here: a definition or a prototype at file
 * scope, with a type before the name. A declaration is not a use.
 */
static bool gd_is_declaration(const GdUnit *unit, size_t at, size_t name_len) {
    GdSpan code = {.ptr = unit->parsed.code, .len = unit->len};
    if (code.ptr[at] != unit->code[at] || gd_in_body(unit, at)) {
        return false; /* a preprocessor line is blank in the parsed code */
    }
    size_t open = gd_code_skip_blank(code, at + name_len);
    bool opens = open < code.len && code.ptr[open] == '(';
    if (!opens || !gd_is_typed(code, at)) {
        return false;
    }
    size_t tail = gd_code_skip_blank(code, gd_after_paren(code, open));
    if (tail >= code.len) {
        return false;
    }
    return code.ptr[tail] == ';' || code.ptr[tail] == '{';
}

/** Finds the next use of a name in a unit at or after pos. */
static bool gd_next_use(const GdUnit *unit, size_t *pos, const char *name, size_t *at) {
    GdSpan code = {.ptr = unit->code, .len = unit->len};
    while (gd_next_whole_word(code, pos, name, at)) {
        if (!gd_is_declaration(unit, *at, strlen(name))) {
            return true;
        }
    }
    return false;
}

/** True when the unit uses any of the names. */
static bool gd_uses_any(const GdUnit *unit, const GdVec *names) {
    bool used = false;
    for (size_t i = 0; !used && i < names->count; i++) {
        size_t pos = 0;
        size_t at = 0;
        used = gd_next_use(unit, &pos, gd_list_get(names, i), &at);
    }
    return used;
}

/** Reports every use of one symbol in one unit, which is not its owner. */
static void gd_stray_uses(GdPort *port, const GdUnit *unit, const char *symbol, const char *owner) {
    size_t pos = 0;
    size_t at = 0;
    while (gd_next_use(unit, &pos, symbol, &at)) {
        int line = gd_lines_of(&unit->parsed.lines, at);
        gd_report(port->out, (GdSite){.rule = GD_STRAY, .path = unit->path, .line = line},
                  "%s belongs to %s alone", symbol, owner);
    }
}

/** Reports a missing owner and each use of a listed symbol outside the owner. */
static void gd_check_owner(GdPort *port, const char *owner, GdKey symbols) {
    if (gd_unit_find(port, owner) == nullptr) {
        gd_report(port->out, (GdSite){.rule = GD_OWNER, .path = owner, .line = 0},
                  "the owner is not a C or C++ file under milestone_dirs");
    }
    const GdVec *names = gd_cfg_list(port->ctx->cfg, symbols);
    for (size_t i = 0; i < port->units.count; i++) {
        const GdUnit *unit = gd_unit_at(port, i);
        for (size_t s = 0; strcmp(unit->path, owner) != 0 && s < names->count; s++) {
            gd_stray_uses(port, unit, gd_list_get(names, s), owner);
        }
    }
}

/** Lists the public functions that the owner defines. */
static GdVec gd_exports(const GdPort *port, const char *owner) {
    GdVec names = gd_list_make();
    const GdUnit *unit = gd_unit_find(port, owner);
    for (size_t i = 0; unit != nullptr && i < unit->parsed.funcs.count; i++) {
        const GdFunc *func = gd_vec_at(&unit->parsed.funcs, i);
        if (!func->is_static) {
            gd_list_add(&names, func->name);
        }
    }
    return names;
}

/** Reports a declared test that is no source file or uses none of the wanted functions. */
static void gd_check_test(GdPort *port, const char *test, const GdVec *wanted, const char *what) {
    GdSite site = {.rule = GD_UNTESTED, .path = test, .line = 0};
    const GdFile *file = gd_tree_find(port->ctx->tree, test);
    if (file == nullptr || !gd_is_unit(port, test)) {
        gd_report(port->out, site, "the test is not a C or C++ file of the tree");
        return;
    }
    GdUnit unit;
    gd_unit_make(&unit, file);
    if (!gd_uses_any(&unit, wanted)) {
        gd_report(port->out, site, "the test calls no %s", what);
    }
    gd_unit_free(&unit);
}

/** True when some unit other than the owner uses one of the names. */
static bool gd_reached(const GdPort *port, const char *owner, const GdVec *names) {
    for (size_t i = 0; i < port->units.count; i++) {
        const GdUnit *unit = gd_unit_at(port, i);
        if (strcmp(unit->path, owner) != 0 && gd_uses_any(unit, names)) {
            return true;
        }
    }
    return false;
}

/** The seedable random seam: one owner of the generator, a public seed that is called and tested.
 */
static void gd_gate_rng(GdPort *port) {
    const GdConfig *cfg = port->ctx->cfg;
    const char *owner = gd_cfg_one(cfg, GD_KEY_RNG_OWNER);
    const char *seed = gd_cfg_one(cfg, GD_KEY_RNG_SEED);
    gd_check_owner(port, owner, GD_KEY_RNG_GENERATOR);
    GdVec exports = gd_exports(port, owner);
    if (!gd_list_has(&exports, seed)) {
        gd_report(port->out, (GdSite){.rule = "milestone.entry", .path = owner, .line = 0},
                  "defines no public function %s", seed);
    }
    gd_list_free(&exports);
    const GdVec *seeds = gd_cfg_list(cfg, GD_KEY_RNG_SEED);
    if (!gd_reached(port, owner, seeds)) {
        gd_report(port->out, (GdSite){.rule = GD_UNREACHED, .path = owner, .line = 0},
                  "no game code calls %s", seed);
    }
    gd_check_test(port, gd_cfg_one(cfg, GD_KEY_RNG_TEST), seeds, seed);
}

/** Reports a loop file that calls no function of the timing module. */
static void gd_check_loop(GdPort *port, GdKey key, const char *loop, const GdVec *exports) {
    const char *owner = gd_cfg_one(port->ctx->cfg, GD_KEY_TIMING_OWNER);
    const char *path = gd_cfg_one(port->ctx->cfg, key);
    const GdUnit *unit = gd_unit_find(port, path);
    if (unit == nullptr || strcmp(path, owner) == 0 || !gd_uses_any(unit, exports)) {
        gd_report(port->out, (GdSite){.rule = GD_UNREACHED, .path = path, .line = 0},
                  "the %s loop calls no function of %s", loop, owner);
    }
}

/** The one timing module: it alone paces, and both loops and the clock test call it. */
static void gd_gate_timing(GdPort *port) {
    const GdConfig *cfg = port->ctx->cfg;
    const char *owner = gd_cfg_one(cfg, GD_KEY_TIMING_OWNER);
    gd_check_owner(port, owner, GD_KEY_TIMING_PACERS);
    GdVec exports = gd_exports(port, owner);
    gd_check_loop(port, GD_KEY_TIMING_MENU, "menu", &exports);
    gd_check_loop(port, GD_KEY_TIMING_GAMEPLAY, "gameplay", &exports);
    gd_check_test(port, gd_cfg_one(cfg, GD_KEY_TIMING_TEST), &exports, "function of the owner");
    gd_list_free(&exports);
}

void gd_check_milestones(const GdCtx *ctx, GdVec *out) {
    GdPort port = {.ctx = ctx, .units = gd_vec_make(sizeof(GdUnit)), .out = out};
    const GdVec *dirs = gd_cfg_list(ctx->cfg, GD_KEY_MILESTONE_DIRS);
    for (size_t i = 0; i < dirs->count; i++) {
        gd_load_dir(&port, gd_list_get(dirs, i));
    }
    gd_gate_rng(&port);
    if (gd_cfg_runs(ctx->cfg, GD_CHECK_TIMING_GATE)) {
        gd_gate_timing(&port);
    }
    for (size_t i = 0; i < port.units.count; i++) {
        gd_unit_free(gd_vec_at(&port.units, i));
    }
    gd_vec_free(&port.units);
}
