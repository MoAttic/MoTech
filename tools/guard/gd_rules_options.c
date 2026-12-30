#include <stdlib.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for an options menu of a port that the host opens past the Options of the game. */
static const char *const RULE_OPTIONS = "boundary.canonical-options";

/** Starts of the names that the host library gives its keys, buttons and their events. */
static const char *const GD_INPUT_STARTS[] = {"SDL_SCANCODE_", "SDLK_", "SDL_GAMEPAD_BUTTON_",
                                              "SDL_EVENT_KEY_", "SDL_EVENT_GAMEPAD_BUTTON_"};

/** The member or verb that opens a menu. */
static const char GD_OPEN[] = "open";

/** The member or verb that opens a closed menu and closes an open one. */
static const char GD_TOGGLE[] = "toggle";

/** Parts of a name that say it stands for the options of a game. */
static const char *const GD_MENU_PARTS[] = {"menu", "option"};

/** Parts of a name that say it brings something up. */
static const char *const GD_OPEN_PARTS[] = {GD_OPEN, GD_TOGGLE, "show"};

/** True when a part of the word, in any spelling, is one of the parts. */
static bool gd_has_part(GdSpan word, const char *const *parts, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_find_part(word, parts[i]) < word.len) {
            return true;
        }
    }
    return false;
}

/** True when the word names the options menu. */
static bool gd_names_menu(GdSpan word) {
    return gd_has_part(word, GD_MENU_PARTS, sizeof GD_MENU_PARTS / sizeof GD_MENU_PARTS[0]);
}

/** True when the word names a function that brings the options up, such as menu_opens. */
static bool gd_names_opener(GdSpan word) {
    size_t count = sizeof GD_OPEN_PARTS / sizeof GD_OPEN_PARTS[0];
    return gd_names_menu(word) && gd_has_part(word, GD_OPEN_PARTS, count);
}

/** True when the word asks whether an input opens the menu. */
static bool gd_asks_opens(GdSpan word) {
    return gd_names_menu(word) && gd_find_part(word, "opens") < word.len;
}

/** True when the word is a key or a button of the host, or asks whether one opens the menu. */
static bool gd_reads_host(GdSpan word) {
    for (size_t i = 0; i < sizeof GD_INPUT_STARTS / sizeof GD_INPUT_STARTS[0]; i++) {
        if (gd_span_starts(word, GD_INPUT_STARTS[i])) {
            return true;
        }
    }
    return gd_asks_opens(word);
}

/** Returns the object whose member the word is, which is empty for a free name. */
static GdSpan gd_receiver(GdSpan code, GdSpan word) {
    size_t at = (size_t)(word.ptr - code.ptr);
    bool member = gd_code_take_back(code, &at, ".") || gd_code_take_back(code, &at, "->");
    return member ? gd_code_word_before(code, &at) : (GdSpan){.ptr = word.ptr, .len = 0};
}

/** True when a free call of this name brings the menu up, such as open_options. */
static bool gd_is_free_opener(GdSpan word) {
    bool leads = gd_find_part(word, GD_OPEN) == 0 || gd_find_part(word, GD_TOGGLE) == 0;
    return leads && !gd_asks_opens(word) && gd_names_menu(word);
}

/**
 * True when the word calls up the options menu: menu.open(context), overlay.toggle() or a free
 * call such as open_options(). A bare menu.open() only asks whether the menu is open.
 */
static bool gd_opens_menu(GdSpan code, GdSpan word) {
    size_t at = (size_t)(word.ptr - code.ptr) + word.len;
    if (!gd_code_take(code, &at, "(")) {
        return false;
    }
    GdSpan receiver = gd_receiver(code, word);
    if (receiver.len == 0) {
        return gd_is_free_opener(word);
    }
    bool target = gd_names_menu(receiver) || gd_find_part(receiver, "overlay") < receiver.len;
    bool opens = gd_span_is(word, GD_OPEN) && !gd_code_take(code, &at, ")");
    bool calls = opens || gd_span_is(word, GD_TOGGLE);
    return target && calls;
}

/** Judges one function, which may neither ask a host input for the menu nor open it on one. */
static void gd_judge_opener(const GdParsed *parsed, GdSpan code, const GdFunc *func, GdVec *out) {
    GdSpan range = {.ptr = code.ptr, .len = func->end_off + 1};
    size_t pos = func->head_off;
    GdSpan word;
    bool host = false;
    bool opens = gd_names_opener(gd_span_of(func->name));
    while (gd_next_identifier(range, &pos, &word)) {
        host = host || gd_reads_host(word);
        bool inside = (size_t)(word.ptr - code.ptr) > func->body_off;
        bool called = inside && gd_opens_menu(range, word);
        opens = opens || called;
    }
    if (host && opens) {
        GdSite site = {.rule = RULE_OPTIONS, .path = parsed->path, .line = func->line};
        gd_report(out, site,
                  "\"%s\" opens the options from a host key or button, open them only from the "
                  "Main Options and Pause Options hooks of the game",
                  func->name);
    }
}

void gd_judge_canonical_options(const GdCleanFile *file, GdVec *out) {
    if (file->engine) {
        return;
    }
    const GdParsed *parsed = file->parsed;
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        gd_judge_opener(parsed, code, gd_vec_at(&parsed->funcs, i), out);
    }
    free(text);
}
