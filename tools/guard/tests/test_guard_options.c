#include "gd_fixture.h"

/* A port opens its options only from the Options entries of the game. Every tree is in memory and
 * the names are made up. */

#define RULE "boundary.canonical-options"

static const char *const PORT = FX_CFG_CORE "checks = boundary\n"
                                            "layer = port\n"
                                            "engine_prefixes = eng_ Eng ENG_\n";

/* Counts the findings of one file under a config. */
static int count(const char *cfg, const char *path, const char *code) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(cfg, &tree);
    int hits = fx_count(&found, RULE) + fx_count(&found, "config.invalid");
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

/* Counts the findings of one port source. */
static int port(const char *code) {
    return count(PORT, "src/a.c", code);
}

static void test_a_hotkey_predicate_is_refused(void) {
    CHECK_EQ(
        port("bool menu_opens(SDL_Scancode key) { return key == SDL_SCANCODE_ESCAPE; }\n"
             "bool menu_opens(SDL_GamepadButton b) { return b == SDL_GAMEPAD_BUTTON_BACK; }\n"),
        2);
}

static void test_an_overlay_behind_the_predicate_is_refused(void) {
    CHECK_EQ(port("template <class Host> bool menu_press(Menu &menu, Host pressed) {\n"
                  "    if (menu.open()) {\n        menu.step(menu_key(pressed));\n"
                  "    } else if (menu_opens(pressed)) {\n"
                  "        menu.open(OptionsContext::Pause);\n    }\n    return true;\n}\n"),
             1);
}

static void test_a_function_key_is_refused(void) {
    CHECK_EQ(port("void press(Ui *ui, int key) {\n"
                  "    if (key == SDLK_F1) {\n        ui->options_menu->toggle();\n    }\n}\n"),
             1);
}

static void test_a_shoulder_chord_is_refused(void) {
    CHECK_EQ(port("void chord(Pad *pad) {\n"
                  "    if (held(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) &&\n"
                  "        held(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {\n"
                  "        open_options_menu();\n    }\n}\n"),
             1);
}

static void test_an_overlay_on_any_host_key_is_refused(void) {
    CHECK_EQ(port("void press(const SDL_Event *e) {\n"
                  "    if (e->type == SDL_EVENT_KEY_DOWN) {\n        overlay.open(1);\n    }\n}\n"),
             1);
}

static void test_the_options_hooks_of_the_game_pass(void) {
    CHECK_EQ(port("void on_pause_options(Menu &menu) { menu.open(OptionsContext::Pause); }\n"), 0);
    CHECK_EQ(port("void run(Session &s, Context current) {\n"
                  "    if (s.host.options_page(current)) {\n        s.menu->open(current);\n    }\n"
                  "}\n"),
             0);
}

static void test_keys_that_drive_an_open_menu_pass(void) {
    CHECK_EQ(port("static const Binding keys[] = {{SDL_SCANCODE_ESCAPE, BACK}};\n"
                  "bool drive(Menu &menu, const SDL_Event *e) {\n"
                  "    if (e->type == SDL_EVENT_KEY_DOWN && menu.open()) {\n"
                  "        menu.step(BACK);\n    }\n    return menu_open(e);\n}\n"),
             0);
}

static void test_other_things_that_open_pass(void) {
    CHECK_EQ(port("void press(const SDL_Event *e) {\n"
                  "    if (e->key.scancode == SDL_SCANCODE_M) {\n        speaker.open(2);\n"
                  "    }\n    // menu.open(OptionsContext::Pause)\n}\n"),
             0);
}

static void test_the_engine_and_tests_are_not_judged(void) {
    const char *code = "bool menu_opens(int k) { return k == SDLK_ESCAPE; }\n";
    CHECK_EQ(count(FX_CFG_BASE, "src/a.c", code), 0);
    CHECK_EQ(count(PORT, "src/tests/fake.c", code), 0);
}

int main(void) {
    test_begin();
    test_a_hotkey_predicate_is_refused();
    test_an_overlay_behind_the_predicate_is_refused();
    test_a_function_key_is_refused();
    test_a_shoulder_chord_is_refused();
    test_an_overlay_on_any_host_key_is_refused();
    test_the_options_hooks_of_the_game_pass();
    test_keys_that_drive_an_open_menu_pass();
    test_other_things_that_open_pass();
    test_the_engine_and_tests_are_not_judged();
    return test_finish();
}
