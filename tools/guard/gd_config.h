#ifndef GD_CONFIG_H
#define GD_CONFIG_H

#include "gd_base.h"

/** Every key a guard config file may carry, one list per key. */
typedef enum GdKey {
    GD_KEY_ROOT,
    GD_KEY_PROFILE,
    GD_KEY_BOUNDARY,
    GD_KEY_BASELINE,
    GD_KEY_HEADER_DIRS,
    GD_KEY_SOURCE_DIRS,
    GD_KEY_SUPPRESS_DIRS,
    GD_KEY_CLEAN_DIRS,
    GD_KEY_HYGIENE_DIRS,
    GD_KEY_HYGIENE_FILES,
    GD_KEY_DOCS_DIR,
    GD_KEY_INCLUDE_ROOT,
    GD_KEY_INCLUDE_PREFIX,
    GD_KEY_SYMBOL_PREFIX,
    GD_KEY_GUARD_PREFIX,
    GD_KEY_CMAKE_FILE,
    GD_KEY_CMAKE_PREFIX,
    GD_KEY_OS_ALLOW,
    GD_KEY_STDIO_ALLOW,
    GD_KEY_ENV_ALLOW,
    GD_KEY_UTF8_OWNER,
    GD_KEY_SKIP_DIRS,
    GD_KEY_GAME_NAMES,
    GD_KEY_GAME_EXEMPT,
    GD_KEY_GAME_FEATURES,
    GD_KEY_GENRE_WORDS,
    GD_KEY_GENRE_MODULES,
    GD_KEY_LAYER,
    GD_KEY_CONSOLE_NAMES,
    GD_KEY_CONSOLE_EXEMPT,
    GD_KEY_PORT_PREFIXES,
    GD_KEY_ENGINE_PREFIXES,
    GD_KEY_BANNED_CALLS,
    GD_KEY_BANNED_INCLUDES,
    GD_KEY_STDIO_CALLS,
    GD_KEY_MODULE,
    GD_KEY_HEADER,
    GD_KEY_SOURCE,
    GD_KEY_ABI_INCLUDE,
    GD_KEY_DOC_PAIR,
    GD_KEY_PLUGIN_DIR,
    GD_KEY_SERVICE_NAMES,
    GD_KEY_COLOCATED_DIRS,
    GD_KEY_CHECKS,
    GD_KEY_ATTRIBUTE_ALLOW,
    GD_KEY_MAX_COMPLEXITY,
    GD_KEY_DUPLICATE_MIN_TOKENS,
    GD_KEY_MILESTONE_DIRS,
    GD_KEY_RNG_OWNER,
    GD_KEY_RNG_SEED,
    GD_KEY_RNG_GENERATOR,
    GD_KEY_RNG_TEST,
    GD_KEY_TIMING_OWNER,
    GD_KEY_TIMING_PACERS,
    GD_KEY_TIMING_MENU,
    GD_KEY_TIMING_GAMEPLAY,
    GD_KEY_TIMING_TEST,
    GD_KEY_REACH_SHIP,
    GD_KEY_REACH_ALLOW,
    GD_KEY_COUNT
} GdKey;

/** The two milestone gates of a port. The timing gate runs the random seam gate too. */
#define GD_CHECK_RNG_GATE "milestone.rng"
#define GD_CHECK_TIMING_GATE "milestone.timing"

/** A parsed guard config: the file it came from and one value list per key. */
typedef struct GdConfig {
    char path[GD_PATH_CAP];
    GdVec lists[GD_KEY_COUNT];
} GdConfig;

/** Parses config text, reports every problem as a finding and returns false on any. */
bool gd_config_parse(GdConfig *cfg, const char *path, const char *text, GdVec *out);

/** Frees every list of a config. */
void gd_config_free(GdConfig *cfg);

/** Returns the value list of a key, empty when the key is absent. */
const GdVec *gd_cfg_list(const GdConfig *cfg, GdKey key);

/** Returns the single value of a scalar key, or null when the key is absent. */
const char *gd_cfg_one(const GdConfig *cfg, GdKey key);

/** Returns the whole number that a scalar key holds, or zero when the key is absent. */
int gd_cfg_count(const GdConfig *cfg, GdKey key);

/** True when the config runs a check or a rule, by its own name or by its family. */
bool gd_cfg_runs(const GdConfig *cfg, const char *id);

/** Looks a record of a key up by its first word and copies its second word, false when absent. */
bool gd_cfg_pair(const GdConfig *cfg, GdKey key, const char *first, char *out, size_t cap);

/** True when the config selects the C++ profile. */
bool gd_cfg_cpp(const GdConfig *cfg);

/** True when the config holds the engine, so the rules of a port do not apply. */
bool gd_cfg_engine(const GdConfig *cfg);

#endif
