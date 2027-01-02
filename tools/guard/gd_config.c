#include "gd_config.h"

#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_text.h"

/** How a key stores its values. */
typedef enum GdMode { GD_MODE_ONE, GD_MODE_WORDS, GD_MODE_RECORD } GdMode;

/** One row of the key table: the spelling, the slot, the storage mode and whether it is required.
 */
typedef struct GdKeyInfo {
    const char *name;
    GdKey key;
    GdMode mode;
    bool required;
} GdKeyInfo;

/** Rule id used for every problem in the config file itself. */
static const char *const GD_CONFIG_RULE = "config.invalid";

static const GdKeyInfo GD_KEYS[] = {
    {"root", GD_KEY_ROOT, GD_MODE_ONE, true},
    {"profile", GD_KEY_PROFILE, GD_MODE_ONE, true},
    {"boundary_marker", GD_KEY_BOUNDARY, GD_MODE_ONE, true},
    {"baseline", GD_KEY_BASELINE, GD_MODE_ONE, true},
    {"header_dirs", GD_KEY_HEADER_DIRS, GD_MODE_WORDS, false},
    {"source_dirs", GD_KEY_SOURCE_DIRS, GD_MODE_WORDS, false},
    {"suppress_dirs", GD_KEY_SUPPRESS_DIRS, GD_MODE_WORDS, false},
    {"clean_dirs", GD_KEY_CLEAN_DIRS, GD_MODE_WORDS, true},
    {"hygiene_dirs", GD_KEY_HYGIENE_DIRS, GD_MODE_WORDS, false},
    {"hygiene_files", GD_KEY_HYGIENE_FILES, GD_MODE_WORDS, false},
    {"docs_dir", GD_KEY_DOCS_DIR, GD_MODE_ONE, false},
    {"include_root", GD_KEY_INCLUDE_ROOT, GD_MODE_ONE, false},
    {"include_prefix", GD_KEY_INCLUDE_PREFIX, GD_MODE_ONE, false},
    {"symbol_prefix", GD_KEY_SYMBOL_PREFIX, GD_MODE_ONE, false},
    {"guard_prefix", GD_KEY_GUARD_PREFIX, GD_MODE_ONE, false},
    {"cmake_file", GD_KEY_CMAKE_FILE, GD_MODE_ONE, false},
    {"cmake_prefix", GD_KEY_CMAKE_PREFIX, GD_MODE_ONE, false},
    {"os_allow", GD_KEY_OS_ALLOW, GD_MODE_WORDS, false},
    {"stdio_allow", GD_KEY_STDIO_ALLOW, GD_MODE_WORDS, false},
    {"env_allow", GD_KEY_ENV_ALLOW, GD_MODE_WORDS, false},
    {"utf8_owner", GD_KEY_UTF8_OWNER, GD_MODE_WORDS, false},
    {"skip_dirs", GD_KEY_SKIP_DIRS, GD_MODE_WORDS, false},
    {"game_names", GD_KEY_GAME_NAMES, GD_MODE_WORDS, false},
    {"game_exempt", GD_KEY_GAME_EXEMPT, GD_MODE_WORDS, false},
    {"game_features", GD_KEY_GAME_FEATURES, GD_MODE_WORDS, false},
    {"genre_words", GD_KEY_GENRE_WORDS, GD_MODE_WORDS, false},
    {"genre_modules", GD_KEY_GENRE_MODULES, GD_MODE_WORDS, false},
    {"layer", GD_KEY_LAYER, GD_MODE_ONE, false},
    {"console_names", GD_KEY_CONSOLE_NAMES, GD_MODE_WORDS, false},
    {"console_exempt", GD_KEY_CONSOLE_EXEMPT, GD_MODE_WORDS, false},
    {"port_prefixes", GD_KEY_PORT_PREFIXES, GD_MODE_WORDS, false},
    {"engine_prefixes", GD_KEY_ENGINE_PREFIXES, GD_MODE_WORDS, false},
    {"banned_calls", GD_KEY_BANNED_CALLS, GD_MODE_WORDS, false},
    {"banned_includes", GD_KEY_BANNED_INCLUDES, GD_MODE_WORDS, false},
    {"stdio_calls", GD_KEY_STDIO_CALLS, GD_MODE_WORDS, false},
    {"module", GD_KEY_MODULE, GD_MODE_RECORD, false},
    {"header", GD_KEY_HEADER, GD_MODE_RECORD, false},
    {"source", GD_KEY_SOURCE, GD_MODE_RECORD, false},
    {"abi_include", GD_KEY_ABI_INCLUDE, GD_MODE_RECORD, false},
    {"doc_pair", GD_KEY_DOC_PAIR, GD_MODE_RECORD, false},
    {"plugin_dir", GD_KEY_PLUGIN_DIR, GD_MODE_ONE, false},
    {"service_names", GD_KEY_SERVICE_NAMES, GD_MODE_WORDS, false},
    {"colocated_dirs", GD_KEY_COLOCATED_DIRS, GD_MODE_WORDS, false},
    {"checks", GD_KEY_CHECKS, GD_MODE_WORDS, true},
    {"attribute_allow", GD_KEY_ATTRIBUTE_ALLOW, GD_MODE_WORDS, false},
    {"max_complexity", GD_KEY_MAX_COMPLEXITY, GD_MODE_ONE, false},
    {"duplicate_min_tokens", GD_KEY_DUPLICATE_MIN_TOKENS, GD_MODE_ONE, false},
    {"milestone_dirs", GD_KEY_MILESTONE_DIRS, GD_MODE_WORDS, false},
    {"rng_owner", GD_KEY_RNG_OWNER, GD_MODE_ONE, false},
    {"rng_seed", GD_KEY_RNG_SEED, GD_MODE_ONE, false},
    {"rng_generator", GD_KEY_RNG_GENERATOR, GD_MODE_WORDS, false},
    {"rng_test", GD_KEY_RNG_TEST, GD_MODE_ONE, false},
    {"timing_owner", GD_KEY_TIMING_OWNER, GD_MODE_ONE, false},
    {"timing_pacers", GD_KEY_TIMING_PACERS, GD_MODE_WORDS, false},
    {"timing_menu", GD_KEY_TIMING_MENU, GD_MODE_ONE, false},
    {"timing_gameplay", GD_KEY_TIMING_GAMEPLAY, GD_MODE_ONE, false},
    {"timing_test", GD_KEY_TIMING_TEST, GD_MODE_ONE, false},
    {"reach_ship", GD_KEY_REACH_SHIP, GD_MODE_WORDS, false},
    {"reach_allow", GD_KEY_REACH_ALLOW, GD_MODE_WORDS, false},
};

/** Number of rows in the key table. */
static const size_t GD_KEY_ROWS = sizeof GD_KEYS / sizeof GD_KEYS[0];

/** Finds the table row that spells this key name, or null. */
static const GdKeyInfo *gd_key_lookup(GdSpan name) {
    for (size_t i = 0; i < GD_KEY_ROWS; i++) {
        if (gd_span_is(name, GD_KEYS[i].name)) {
            return &GD_KEYS[i];
        }
    }
    return nullptr;
}

/** Keys whose words are names that stand as parts of an identifier in any spelling. */
static const GdKey GD_NAME_KEYS[] = {GD_KEY_GAME_NAMES, GD_KEY_GAME_FEATURES, GD_KEY_CONSOLE_NAMES,
                                     GD_KEY_GENRE_WORDS, GD_KEY_SERVICE_NAMES};

/** Number of keys that hold names. */
static const size_t GD_NAME_KEY_ROWS = sizeof GD_NAME_KEYS / sizeof GD_NAME_KEYS[0];

/** True when the words of the key are names. */
static bool gd_is_name_key(GdKey key) {
    for (size_t i = 0; i < GD_NAME_KEY_ROWS; i++) {
        if (GD_NAME_KEYS[i] == key) {
            return true;
        }
    }
    return false;
}

/** Stores one value according to the storage mode of its key. */
static bool gd_store(GdConfig *cfg, const GdKeyInfo *info, GdSpan value) {
    bool lowered = gd_is_name_key(info->key); /* names are matched in lower case */
    char *text = lowered ? gd_lower(value.ptr, value.len) : gd_xalloc(value.len + 1);
    if (!lowered) {
        memcpy(text, value.ptr, value.len);
        text[value.len] = '\0';
    }
    GdVec *list = &cfg->lists[info->key];
    bool ok = true;
    if (info->mode == GD_MODE_WORDS) {
        gd_split_words(text, list);
    } else {
        bool first = list->count == 0 && value.len > 0;
        ok = info->mode == GD_MODE_RECORD || first;
        if (ok) {
            gd_list_add(list, text);
        }
    }
    free(text);
    return ok;
}

/**
 * Reports a checks line that names nothing, and every name on it that selects no check. The
 * names of this line start at index first.
 */
static bool gd_check_selection(const GdVec *checks, size_t first, GdSite site, GdVec *out) {
    GdVec names = gd_check_names();
    GdBuf valid = {.data = nullptr, .len = 0, .cap = 0};
    for (size_t i = 0; i < names.count; i++) {
        gd_buf_addf(&valid, " %s", gd_list_get(&names, i));
    }
    bool ok = checks->count > first;
    if (!ok) {
        gd_report(out, site, "checks needs a name, valid checks are%s", valid.data);
    }
    for (size_t i = first; i < checks->count; i++) {
        if (!gd_list_has(&names, gd_list_get(checks, i))) {
            gd_report(out, site, "unknown check \"%s\", valid checks are%s", gd_list_get(checks, i),
                      valid.data);
            ok = false;
        }
    }
    gd_buf_free(&valid);
    gd_list_free(&names);
    return ok;
}

/** Parses one non comment line of the form key = value. */
static bool gd_parse_line(GdConfig *cfg, GdSpan line, int number, GdVec *out) {
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = number};
    const char *eq = memchr(line.ptr, '=', line.len);
    if (eq == nullptr) {
        gd_report(out, site, "expected key = value");
        return false;
    }
    GdSpan name = gd_span_trim((GdSpan){.ptr = line.ptr, .len = (size_t)(eq - line.ptr)});
    GdSpan value =
        gd_span_trim((GdSpan){.ptr = eq + 1, .len = line.len - (size_t)(eq - line.ptr) - 1});
    const GdKeyInfo *info = gd_key_lookup(name);
    if (info == nullptr) {
        gd_report(out, site, "unknown key \"%.*s\"", (int)name.len, name.ptr);
        return false;
    }
    size_t before = cfg->lists[info->key].count;
    if (!gd_store(cfg, info, value)) {
        gd_report(out, site, "key %s needs exactly one value and may appear once", info->name);
        return false;
    }
    return info->key != GD_KEY_CHECKS ||
           gd_check_selection(&cfg->lists[info->key], before, site, out);
}

/** A key that only makes sense when another key is present. */
typedef struct GdNeed {
    GdKey when;
    GdKey need;
} GdNeed;

static const GdNeed GD_NEEDS[] = {
    {GD_KEY_HEADER_DIRS, GD_KEY_GUARD_PREFIX},  {GD_KEY_SOURCE_DIRS, GD_KEY_SYMBOL_PREFIX},
    {GD_KEY_MODULE, GD_KEY_INCLUDE_ROOT},       {GD_KEY_MODULE, GD_KEY_INCLUDE_PREFIX},
    {GD_KEY_CMAKE_FILE, GD_KEY_CMAKE_PREFIX},   {GD_KEY_DOCS_DIR, GD_KEY_INCLUDE_ROOT},
    {GD_KEY_PLUGIN_DIR, GD_KEY_INCLUDE_PREFIX}, {GD_KEY_PLUGIN_DIR, GD_KEY_SYMBOL_PREFIX},
    {GD_KEY_PLUGIN_DIR, GD_KEY_HEADER},         {GD_KEY_GENRE_MODULES, GD_KEY_GENRE_WORDS},
    {GD_KEY_GENRE_MODULES, GD_KEY_MODULE},
};

/** Reports every key that its partner key needs but no line set. */
static bool gd_check_needs(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    for (size_t i = 0; i < sizeof GD_NEEDS / sizeof GD_NEEDS[0]; i++) {
        if (cfg->lists[GD_NEEDS[i].when].count > 0 && cfg->lists[GD_NEEDS[i].need].count == 0) {
            gd_report(out, site, "a config with %s also needs %s", GD_KEYS[GD_NEEDS[i].when].name,
                      GD_KEYS[GD_NEEDS[i].need].name);
            ok = false;
        }
    }
    return ok;
}

/** Keys whose values are matched against tree paths as they are written. */
static const GdKey GD_PATH_KEYS[] = {
    GD_KEY_HEADER_DIRS,     GD_KEY_SOURCE_DIRS,    GD_KEY_SUPPRESS_DIRS,  GD_KEY_CLEAN_DIRS,
    GD_KEY_HYGIENE_DIRS,    GD_KEY_COLOCATED_DIRS, GD_KEY_DOCS_DIR,       GD_KEY_INCLUDE_ROOT,
    GD_KEY_PLUGIN_DIR,      GD_KEY_ENV_ALLOW,      GD_KEY_HYGIENE_FILES,  GD_KEY_CMAKE_FILE,
    GD_KEY_ATTRIBUTE_ALLOW, GD_KEY_CONSOLE_EXEMPT, GD_KEY_MILESTONE_DIRS, GD_KEY_RNG_OWNER,
    GD_KEY_RNG_TEST,        GD_KEY_TIMING_OWNER,   GD_KEY_TIMING_MENU,    GD_KEY_TIMING_GAMEPLAY,
    GD_KEY_TIMING_TEST,     GD_KEY_UTF8_OWNER,
};

/** True when a value is written the way tree paths are, so it can match one. */
static bool gd_is_tree_path(const char *value) {
    bool relative = value[0] != '/' && strcmp(value, ".") != 0 && !gd_starts_with(value, "./");
    return relative && !gd_ends_with(value, "/") && value[strcspn(value, " \t")] == '\0';
}

/** Reports every path that could match nothing and so would switch its check off in silence. */
static bool gd_check_paths(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    for (size_t i = 0; i < sizeof GD_PATH_KEYS / sizeof GD_PATH_KEYS[0]; i++) {
        const GdVec *values = &cfg->lists[GD_PATH_KEYS[i]];
        for (size_t v = 0; v < values->count; v++) {
            if (!gd_is_tree_path(gd_list_get(values, v))) {
                gd_report(out, site,
                          "%s needs a path from the root with no blank and no slash at its "
                          "ends, not %s",
                          GD_KEYS[GD_PATH_KEYS[i]].name, gd_list_get(values, v));
                ok = false;
            }
        }
    }
    return ok;
}

/** Reports every name that has more than letters and digits, which matches nothing. */
static bool gd_check_names_plain(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    for (size_t i = 0; i < GD_NAME_KEY_ROWS; i++) {
        const GdVec *words = &cfg->lists[GD_NAME_KEYS[i]];
        for (size_t w = 0; w < words->count; w++) {
            const char *word = gd_list_get(words, w);
            if (word[strspn(word, "abcdefghijklmnopqrstuvwxyz0123456789")] != '\0') {
                gd_report(out, site, "%s needs letters and digits alone, not %s",
                          GD_KEYS[GD_NAME_KEYS[i]].name, word);
                ok = false;
            }
        }
    }
    return ok;
}

/** True when a module record of the config declares this name. */
static bool gd_declares_module(const GdConfig *cfg, const char *name) {
    const GdVec *records = &cfg->lists[GD_KEY_MODULE];
    bool found = false;
    for (size_t i = 0; i < records->count && !found; i++) {
        GdVec words = gd_list_make();
        gd_split_words(gd_list_get(records, i), &words);
        found = words.count > 0 && strcmp(gd_list_get(&words, 0), name) == 0;
        gd_list_free(&words);
    }
    return found;
}

/** Reports every optional module that no module line declares, which would exempt nothing. */
static bool gd_check_genre_modules(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    const GdVec *modules = &cfg->lists[GD_KEY_GENRE_MODULES];
    for (size_t i = 0; i < modules->count; i++) {
        if (!gd_declares_module(cfg, gd_list_get(modules, i))) {
            gd_report(out, site, "genre_modules names %s, which no module line declares",
                      gd_list_get(modules, i));
            ok = false;
        }
    }
    return ok;
}

/** The layer that holds the engine. */
static const char *const GD_ENGINE = "engine";

/** The layer that holds a port of a game. */
static const char *const GD_PORT = "port";

/** The family of the rules between the layers. */
static const char *const GD_BOUNDARY = "boundary";

/** True when the value names one of the two layers that a config can hold. */
static bool gd_is_layer(const char *value) {
    return strcmp(value, GD_ENGINE) == 0 || strcmp(value, GD_PORT) == 0;
}

/** True when the config runs a rule between the layers. */
static bool gd_runs_boundary(const GdConfig *cfg) {
    const GdVec *checks = &cfg->lists[GD_KEY_CHECKS];
    for (size_t i = 0; i < checks->count; i++) {
        if (gd_starts_with(gd_list_get(checks, i), GD_BOUNDARY)) {
            return true;
        }
    }
    return false;
}

/**
 * Reports a config that runs a rule between the layers and does not say which layer it holds, or
 * holds one and lacks the words that its rules read. An empty list would switch a rule off.
 */
static bool gd_check_layer(const GdConfig *cfg, GdVec *out) {
    static const GdKey engine[] = {GD_KEY_GAME_NAMES, GD_KEY_CONSOLE_NAMES, GD_KEY_PORT_PREFIXES,
                                   GD_KEY_GENRE_WORDS};
    static const GdKey port[] = {GD_KEY_ENGINE_PREFIXES};
    if (!gd_runs_boundary(cfg)) {
        return true;
    }
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    const char *layer = gd_cfg_one(cfg, GD_KEY_LAYER);
    if (layer == nullptr || !gd_is_layer(layer)) {
        gd_report(out, site, "a config that runs %s also needs layer = %s or layer = %s",
                  GD_BOUNDARY, GD_ENGINE, GD_PORT);
        return false;
    }
    bool ok = true;
    const bool is_engine = gd_cfg_engine(cfg);
    const GdKey *needs = is_engine ? engine : port;
    size_t count = is_engine ? sizeof engine / sizeof engine[0] : sizeof port / sizeof port[0];
    for (size_t i = 0; i < count; i++) {
        if (cfg->lists[needs[i]].count == 0) {
            gd_report(out, site, "layer = %s also needs %s", layer, GD_KEYS[needs[i]].name);
            ok = false;
        }
    }
    return ok;
}

/** A limit that the config sets: its key, the rule that reads it and the lowest value. */
typedef struct GdLimit {
    GdKey key;
    const char *rule;
    int least;
} GdLimit;

/** The lowest limits a config may set. A block of fewer tokens is an idiom and no copy. */
enum { GD_LEAST_COMPLEXITY = 1, GD_LEAST_TOKENS = 20 };

static const GdLimit GD_LIMITS[] = {
    {GD_KEY_MAX_COMPLEXITY, "clean.function-complexity", GD_LEAST_COMPLEXITY},
    {GD_KEY_DUPLICATE_MIN_TOKENS, "clean.duplicate-code", GD_LEAST_TOKENS},
};

/** Reports every limit that a rule of this config needs but lacks, and every one that is no
 * number or too low. */
static bool gd_check_limits(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    for (size_t i = 0; i < sizeof GD_LIMITS / sizeof GD_LIMITS[0]; i++) {
        const GdLimit *limit = &GD_LIMITS[i];
        const char *name = GD_KEYS[limit->key].name;
        const char *text = gd_cfg_one(cfg, limit->key);
        if (text == nullptr && gd_cfg_runs(cfg, limit->rule)) {
            gd_report(out, site, "a config that runs %s also needs %s", limit->rule, name);
            ok = false;
        } else if (text != nullptr && gd_parse_count(text) < limit->least) {
            gd_report(out, site, "%s needs a whole number of at least %d, not %s", name,
                      limit->least, text);
            ok = false;
        }
    }
    return ok;
}

/** A key that a milestone gate reads. A gate has no default for any of them. */
typedef struct GdGateKey {
    const char *gate;
    GdKey key;
} GdGateKey;

static const GdGateKey GD_GATE_KEYS[] = {
    {GD_CHECK_RNG_GATE, GD_KEY_MILESTONE_DIRS},     {GD_CHECK_RNG_GATE, GD_KEY_RNG_OWNER},
    {GD_CHECK_RNG_GATE, GD_KEY_RNG_SEED},           {GD_CHECK_RNG_GATE, GD_KEY_RNG_GENERATOR},
    {GD_CHECK_RNG_GATE, GD_KEY_RNG_TEST},           {GD_CHECK_TIMING_GATE, GD_KEY_TIMING_OWNER},
    {GD_CHECK_TIMING_GATE, GD_KEY_TIMING_PACERS},   {GD_CHECK_TIMING_GATE, GD_KEY_TIMING_MENU},
    {GD_CHECK_TIMING_GATE, GD_KEY_TIMING_GAMEPLAY}, {GD_CHECK_TIMING_GATE, GD_KEY_TIMING_TEST},
};

/** Keys whose words are C symbols. */
static const GdKey GD_SYMBOL_KEYS[] = {GD_KEY_RNG_SEED, GD_KEY_RNG_GENERATOR, GD_KEY_TIMING_PACERS};

/** True when the word is spelled as a C identifier. */
static bool gd_is_symbol(const char *word) {
    size_t i = 0;
    while (gd_is_word(word[i])) {
        i++;
    }
    return i > 0 && word[i] == '\0' && !gd_is_digit(word[0]);
}

/** Reports every word of a symbol key that is no C name. */
static bool gd_check_symbols(const GdConfig *cfg, GdKey key, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    const GdVec *words = &cfg->lists[key];
    for (size_t w = 0; w < words->count; w++) {
        if (!gd_is_symbol(gd_list_get(words, w))) {
            gd_report(out, site, "%s needs C symbols, not %s", GD_KEYS[key].name,
                      gd_list_get(words, w));
            ok = false;
        }
    }
    return ok;
}

/** Reports every gate key that a selected gate lacks and every symbol that is no C name. The
 * timing gate runs the random seam gate, so it needs the keys of both. */
static bool gd_check_gates(const GdConfig *cfg, GdVec *out) {
    bool ok = true;
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    bool timing = gd_cfg_runs(cfg, GD_CHECK_TIMING_GATE);
    bool rng = timing || gd_cfg_runs(cfg, GD_CHECK_RNG_GATE);
    for (size_t i = 0; i < sizeof GD_GATE_KEYS / sizeof GD_GATE_KEYS[0]; i++) {
        const GdGateKey *need = &GD_GATE_KEYS[i];
        bool runs = strcmp(need->gate, GD_CHECK_RNG_GATE) == 0 ? rng : timing;
        if (runs && cfg->lists[need->key].count == 0) {
            gd_report(out, site, "a config that runs %s also needs %s", need->gate,
                      GD_KEYS[need->key].name);
            ok = false;
        }
    }
    for (size_t i = 0; i < sizeof GD_SYMBOL_KEYS / sizeof GD_SYMBOL_KEYS[0]; i++) {
        ok = gd_check_symbols(cfg, GD_SYMBOL_KEYS[i], out) && ok;
    }
    return ok;
}

/** Reports every required key that no line set. */
static bool gd_check_required(const GdConfig *cfg, GdVec *out) {
    bool ok = gd_check_needs(cfg, out);
    GdSite site = {.rule = GD_CONFIG_RULE, .path = cfg->path, .line = 0};
    for (size_t i = 0; i < GD_KEY_ROWS; i++) {
        if (GD_KEYS[i].required && cfg->lists[GD_KEYS[i].key].count == 0) {
            gd_report(out, site, "missing required key %s", GD_KEYS[i].name);
            ok = false;
        }
    }
    const char *profile = gd_cfg_one(cfg, GD_KEY_PROFILE);
    if (profile != nullptr && strcmp(profile, "c23") != 0 && strcmp(profile, "cpp") != 0) {
        gd_report(out, site, "profile must be c23 or cpp, not %s", profile);
        ok = false;
    }
    return gd_check_gates(cfg, out) && ok;
}

bool gd_config_parse(GdConfig *cfg, const char *path, const char *text, GdVec *out) {
    memset(cfg, 0, sizeof *cfg);
    gd_copy(cfg->path, sizeof cfg->path, path);
    for (size_t i = 0; i < GD_KEY_COUNT; i++) {
        cfg->lists[i] = gd_list_make();
    }
    bool ok = true;
    size_t pos = 0;
    size_t len = strlen(text);
    GdSpan line;
    int number = 0;
    while (gd_next_line(text, len, &pos, &line)) {
        number++;
        GdSpan body = gd_span_trim(line);
        if (body.len == 0 || body.ptr[0] == '#') {
            continue;
        }
        ok = gd_parse_line(cfg, body, number, out) && ok;
    }
    ok = gd_check_paths(cfg, out) && ok;
    ok = gd_check_names_plain(cfg, out) && ok;
    ok = gd_check_genre_modules(cfg, out) && ok;
    ok = gd_check_layer(cfg, out) && ok;
    ok = gd_check_limits(cfg, out) && ok;
    return gd_check_required(cfg, out) && ok;
}

void gd_config_free(GdConfig *cfg) {
    for (size_t i = 0; i < GD_KEY_COUNT; i++) {
        gd_list_free(&cfg->lists[i]);
    }
}

const GdVec *gd_cfg_list(const GdConfig *cfg, GdKey key) {
    return &cfg->lists[key];
}

const char *gd_cfg_one(const GdConfig *cfg, GdKey key) {
    const GdVec *list = &cfg->lists[key];
    return list->count > 0 ? gd_list_get(list, 0) : nullptr;
}

int gd_cfg_count(const GdConfig *cfg, GdKey key) {
    const char *text = gd_cfg_one(cfg, key);
    return text != nullptr ? gd_parse_count(text) : 0;
}

bool gd_cfg_runs(const GdConfig *cfg, const char *id) {
    char family[GD_NAME_CAP];
    gd_copy(family, sizeof family, id);
    family[strcspn(family, ".")] = '\0';
    const GdVec *checks = gd_cfg_list(cfg, GD_KEY_CHECKS);
    return gd_list_has(checks, id) || gd_list_has(checks, family);
}

bool gd_cfg_pair(const GdConfig *cfg, GdKey key, const char *first, char *out, size_t cap) {
    const GdVec *records = &cfg->lists[key];
    bool found = false;
    for (size_t i = 0; i < records->count && !found; i++) {
        GdVec words = gd_list_make();
        gd_split_words(gd_list_get(records, i), &words);
        if (words.count >= 2 && strcmp(gd_list_get(&words, 0), first) == 0) {
            gd_copy(out, cap, gd_list_get(&words, 1));
            found = true;
        }
        gd_list_free(&words);
    }
    return found;
}

bool gd_cfg_cpp(const GdConfig *cfg) {
    const char *profile = gd_cfg_one(cfg, GD_KEY_PROFILE);
    return profile != nullptr && strcmp(profile, "cpp") == 0;
}

bool gd_cfg_engine(const GdConfig *cfg) {
    const char *layer = gd_cfg_one(cfg, GD_KEY_LAYER);
    return layer != nullptr && strcmp(layer, GD_ENGINE) == 0;
}
