#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_text.h"

/*
 * The reachability of the libraries of a build. cmake/MoTechReach.cmake writes one line per target:
 * its kind, its name, its folder from the project root and then every target it links. A library
 * that no shipping target reaches is code that only tests or benchmarks run, or nothing at all.
 */

/** Rule id of a config that names no shipping target. */
static const char *const RULE_NO_SHIP = "reach.no-ship";

/** Rule id of a link graph that cannot be read. */
static const char *const RULE_GRAPH = "reach.graph";

/** Rule id of a shipping target that the build does not have. */
static const char *const RULE_UNKNOWN_SHIP = "reach.unknown-ship";

/** Rule id of a library that no shipping target links. */
static const char *const RULE_UNSHIPPED = "reach.unshipped-library";

/** Rule id of an allowed library that a shipping target links after all. */
static const char *const RULE_STALE = "reach.stale-allow";

/** The words of a graph line before its links: the kind, the name and the folder. */
enum { GD_TARGET_WORDS = 3 };

/** One target of the build: its name, what it links and whether the lint judges it. */
typedef struct GdTarget {
    char name[GD_NAME_CAP];
    GdVec links;
    bool judged;
    bool shipped;
} GdTarget;

/** True when a folder of the path is one that the config skips. */
static bool gd_is_skipped(const char *folder, const GdVec *skip) {
    for (const char *part = folder; part != nullptr;) {
        const char *slash = strchr(part, '/');
        size_t len = slash != nullptr ? (size_t)(slash - part) : strlen(part);
        for (size_t i = 0; i < skip->count; i++) {
            if (gd_span_is((GdSpan){.ptr = part, .len = len}, gd_list_get(skip, i))) {
                return true;
            }
        }
        part = slash != nullptr ? slash + 1 : nullptr;
    }
    return false;
}

/** Returns the target of a name, or null. */
static GdTarget *gd_target_of(const GdVec *targets, const char *name) {
    for (size_t i = 0; i < targets->count; i++) {
        GdTarget *target = gd_vec_at(targets, i);
        if (strcmp(target->name, name) == 0) {
            return target;
        }
    }
    return nullptr;
}

/** Adds the target of the words of one line, or returns false on a line of another shape. */
static bool gd_add_target(const GdVec *words, const GdVec *skip, GdVec *targets) {
    if (words->count < GD_TARGET_WORDS || strlen(gd_list_get(words, 1)) >= GD_NAME_CAP) {
        return false;
    }
    const char *kind = gd_list_get(words, 0);
    bool library = strcmp(kind, "library") == 0;
    if (!library && strcmp(kind, "binary") != 0) {
        return false;
    }
    GdTarget *target = gd_vec_push(targets);
    gd_copy(target->name, sizeof target->name, gd_list_get(words, 1));
    target->judged = library && !gd_is_skipped(gd_list_get(words, 2), skip);
    target->links = gd_list_make();
    for (size_t i = GD_TARGET_WORDS; i < words->count; i++) {
        gd_list_add(&target->links, gd_list_get(words, i));
    }
    return true;
}

/** Reads every line of the graph, reports each line it cannot read. */
static void gd_load_targets(const GdConfig *cfg, const char *path, const char *graph,
                            GdVec *targets, GdVec *out) {
    size_t pos = 0;
    size_t len = strlen(graph);
    GdSpan line;
    int number = 0;
    while (gd_next_line(graph, len, &pos, &line)) {
        number++;
        char *text = gd_xalloc(line.len + 1);
        memcpy(text, line.ptr, line.len);
        text[line.len] = '\0';
        GdVec words = gd_list_make();
        gd_split_words(text, &words);
        if (words.count > 0 &&
            !gd_add_target(&words, gd_cfg_list(cfg, GD_KEY_SKIP_DIRS), targets)) {
            gd_report(out, (GdSite){.rule = RULE_GRAPH, .path = path, .line = number},
                      "expected library or binary, a name, a folder and the links");
        }
        gd_list_free(&words);
        free(text);
    }
    if (targets->count == 0) {
        gd_report(out, (GdSite){.rule = RULE_GRAPH, .path = path, .line = 0},
                  "the link graph has no target");
    }
}

/** Marks a target and everything it links as shipped. */
static void gd_ship(const GdVec *targets, GdTarget *target) {
    if (target->shipped) {
        return;
    }
    target->shipped = true;
    for (size_t i = 0; i < target->links.count; i++) {
        GdTarget *next = gd_target_of(targets, gd_list_get(&target->links, i));
        if (next != nullptr) {
            gd_ship(targets, next);
        }
    }
}

/** Ships from every shipping target of the config. */
static void gd_ship_roots(const GdConfig *cfg, const GdVec *targets, GdVec *out) {
    GdSite site = {.rule = RULE_NO_SHIP, .path = cfg->path, .line = 0};
    const GdVec *ship = gd_cfg_list(cfg, GD_KEY_REACH_SHIP);
    if (ship->count == 0) {
        gd_report(out, site, "the reach lint needs reach_ship, the targets that ship");
    }
    site.rule = RULE_UNKNOWN_SHIP;
    for (size_t i = 0; i < ship->count; i++) {
        GdTarget *root = gd_target_of(targets, gd_list_get(ship, i));
        if (root != nullptr) {
            gd_ship(targets, root);
        } else {
            gd_report(out, site, "reach_ship names %s, which the build does not have",
                      gd_list_get(ship, i));
        }
    }
}

/** Reports every judged library that is not shipped and every allowed one that is. */
static void gd_judge_targets(const GdConfig *cfg, const char *path, const GdVec *targets,
                             GdVec *out) {
    const GdVec *allow = gd_cfg_list(cfg, GD_KEY_REACH_ALLOW);
    for (size_t i = 0; i < targets->count; i++) {
        const GdTarget *target = gd_vec_at(targets, i);
        bool allowed = gd_list_has(allow, target->name);
        if (allowed && target->shipped) {
            gd_report(out, (GdSite){.rule = RULE_STALE, .path = cfg->path, .line = 0},
                      "reach_allow names %s, which a shipping target links. Remove it",
                      target->name);
        } else if (!allowed && !target->shipped && target->judged) {
            gd_report(out, (GdSite){.rule = RULE_UNSHIPPED, .path = path, .line = 0},
                      "library %s is linked into no shipping target. Link it, delete it or name "
                      "it in reach_allow",
                      target->name);
        }
    }
}

void gd_check_reach(const GdConfig *cfg, const char *path, const char *graph, GdVec *out) {
    GdVec targets = gd_vec_make(sizeof(GdTarget));
    gd_load_targets(cfg, path, graph, &targets, out);
    if (targets.count > 0) {
        gd_ship_roots(cfg, &targets, out);
    }
    /* Without a root every library would look unshipped, which hides the cause. */
    bool rooted = out->count == 0;
    if (rooted) {
        gd_judge_targets(cfg, path, &targets, out);
    }
    for (size_t i = 0; i < targets.count; i++) {
        GdTarget *target = gd_vec_at(&targets, i);
        gd_list_free(&target->links);
    }
    gd_vec_free(&targets);
}
