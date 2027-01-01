/* The names of cues and the stack of the cues that wait. */
#include "motech/music_stack.h"

#include "check.h"

static MoTechMusicContext context(const char *cue, const char *path) {
    MoTechMusicContext made = {0};
    test_format(made.cue, sizeof made.cue, "%s", cue);
    test_format(made.path, sizeof made.path, "%s", path);
    return made;
}

/* A copy of the top cue, or an empty one. */
static MoTechMusicContext top_of(const MoTechMusicStack *stack) {
    const MoTechMusicContext *top = motech_music_stack_top(stack);
    CHECK(top != nullptr);
    return top != nullptr ? *top : (MoTechMusicContext){0};
}

static void test_names(void) {
    static const char *const good[] = {"menu", "level/harbor", "a", "a/b/c", "alert/stage_2-b"};
    static const char *const bad[] = {"",     "/",   "/menu", "menu/", "a//b",
                                      "Menu", "a b", "a.b",   "a\\b",  "level/\xc3\xa9"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        CHECK(motech_music_cue_valid(good[i]));
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!motech_music_cue_valid(bad[i]));
    }
    CHECK(!motech_music_cue_valid(nullptr));
    char name[MOTECH_MUSIC_CUE_MAX + 1] = {0};
    memset(name, 'a', MOTECH_MUSIC_CUE_MAX - 1);
    CHECK(motech_music_cue_valid(name));
    name[MOTECH_MUSIC_CUE_MAX - 1] = 'a';
    CHECK(!motech_music_cue_valid(name));
}

static void test_push_and_pop(void) {
    MoTechMusicStack stack = {0};
    CHECK(motech_music_stack_top(&stack) == nullptr);
    const MoTechMusicContext level = context("level/harbor", "music/harbor_2.ogg");
    const MoTechMusicContext alert = context("alert", "music/alert.ogg");
    const MoTechMusicContext finale = context("finale", "");
    CHECK_EQ(motech_music_stack_push(&stack, &level, 999), MOTECH_OK);
    CHECK_EQ(top_of(&stack).start_frame, 0u); /* nothing played before */
    CHECK_EQ(motech_music_stack_push(&stack, &alert, 1234), MOTECH_OK);
    CHECK_EQ(motech_music_stack_push(&stack, &finale, 77), MOTECH_OK);
    CHECK_EQ(stack.depth, 3u);
    CHECK_STR(top_of(&stack).cue, "finale");

    MoTechMusicContext back = {0};
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_STR(back.cue, "alert");
    CHECK_EQ(back.start_frame, 77u);
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_STR(back.cue, "level/harbor");
    CHECK_STR(back.path, "music/harbor_2.ogg");
    CHECK_EQ(back.start_frame, 1234u);
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_STR(back.cue, "");
    CHECK_EQ(stack.depth, 0u);
    back = alert;
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_ERR_NOT_FOUND);
    CHECK_STR(back.cue, "alert");
}

static void test_replace(void) {
    MoTechMusicStack stack = {0};
    const MoTechMusicContext menu = context("menu", "music/menu.ogg");
    const MoTechMusicContext level = context("level", "music/level.ogg");
    const MoTechMusicContext alert = context("alert", "music/alert.ogg");
    CHECK_EQ(motech_music_stack_replace(&stack, &menu), MOTECH_OK);
    CHECK_EQ(stack.depth, 1u);
    CHECK_EQ(motech_music_stack_push(&stack, &level, 50), MOTECH_OK);
    CHECK_EQ(motech_music_stack_replace(&stack, &alert), MOTECH_OK);
    CHECK_EQ(stack.depth, 2u);
    CHECK_STR(top_of(&stack).cue, "alert");
    MoTechMusicContext back = {0};
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_STR(back.cue, "menu");
    CHECK_EQ(back.start_frame, 50u);
}

static void test_bounds(void) {
    MoTechMusicStack stack = {0};
    const MoTechMusicContext cue = context("cue", "music/a.ogg");
    for (size_t i = 0; i < MOTECH_MUSIC_STACK_DEPTH; i++) {
        CHECK_EQ(motech_music_stack_push(&stack, &cue, i), MOTECH_OK);
    }
    const MoTechMusicStack full = stack;
    CHECK_EQ(motech_music_stack_push(&stack, &cue, 5000), MOTECH_ERR_FULL);
    CHECK_EQ(motech_music_stack_replace(&stack, &(MoTechMusicContext){0}), MOTECH_ERR_INVALID);
    MoTechMusicContext endless = cue;
    memset(endless.path, 'a', sizeof endless.path);
    CHECK_EQ(motech_music_stack_replace(&stack, &endless), MOTECH_ERR_INVALID);
    CHECK_EQ(stack.depth, full.depth);
    CHECK_EQ(top_of(&stack).start_frame, top_of(&full).start_frame);
    /* The top of the stack itself can go on top again */
    MoTechMusicContext back = {0};
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_EQ(back.start_frame, MOTECH_MUSIC_STACK_DEPTH - 1);
    CHECK_EQ(motech_music_stack_push(&stack, motech_music_stack_top(&stack), 9), MOTECH_OK);
    CHECK_STR(top_of(&stack).cue, "cue");

    CHECK_EQ(motech_music_stack_push(nullptr, &cue, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_stack_push(&stack, nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_stack_replace(nullptr, &cue), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_stack_pop(nullptr, &back), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_stack_pop(&stack, nullptr), MOTECH_ERR_INVALID);
    CHECK(motech_music_stack_top(nullptr) == nullptr);
}

int main(void) {
    test_begin();
    test_names();
    test_push_and_pop();
    test_replace();
    test_bounds();
    return test_finish();
}
