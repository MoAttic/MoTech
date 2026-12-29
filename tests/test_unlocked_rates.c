#include "fake_game.h"
#include "motech/rom_screen.h"

/*
 * An unlocked picture on a fake clock. The argument is the refresh rate. The same quarter second of
 * play runs at 60 Hz and at that rate, and the game must not tell them apart: ticks, physics,
 * inputs, events and audio frames are equal, the drawn position advances by exactly one frame of
 * time and a hitch never runs away.
 */

constexpr double SIM_HZ = 60.0;
constexpr unsigned BASE_HZ = 60;
constexpr unsigned SIM_QUARTER = 4;  /* one quarter second is played */
constexpr double BOOTED_FOR = 1.0e6; /* a machine that has run for days */
constexpr uint64_t AUDIO_HZ = 48000;
constexpr size_t AUDIO_CHUNK = 1024;
constexpr double HITCH_SECONDS = 10.0;
constexpr int STEP_CAP = 8;             /* the default max steps of a frame */
constexpr double POSITION_SLACK = 1e-3; /* of a tick, far below one frame at 2000 Hz */
enum { SCRIPTED = 4 };

/* The tick at whose middle each scripted key event happens. */
static const unsigned EVENT_TICKS[SCRIPTED] = {2, 4, 7, 9};

typedef struct Run {
    uint64_t parts[3]; /* digests of game, input and physics */
    uint64_t ticks;
    uint64_t pulled; /* audio frames */
    int shots;
    int inputs;
    int events;
    uint64_t input_tick[SCRIPTED];
    uint64_t event_tick[SCRIPTED];
} Run;

static double g_now;
static Run *g_run;

static double fake_clock(void *user) {
    (void)user;
    return g_now;
}

static void watched_input(void *self, const MoTechInputEvent *event) {
    const Game *g = (const Game *)self;
    if (g_run->inputs < SCRIPTED) {
        g_run->input_tick[g_run->inputs] = g->host->tick(g->host);
    }
    g_run->inputs++;
    game_input(self, event);
}

static void watched_event(void *self, const MoTechTickEvent *event) {
    if (g_run->events < SCRIPTED) {
        g_run->event_tick[g_run->events] = event->tick;
    }
    g_run->events++;
    game_event(self, event);
}

/* Only the alpha matters here. Drawing 2000 pictures a second would spend the budget on pixels. */
static void watched_render(void *self, double alpha) {
    Game *g = (Game *)self;
    g->renders++;
    g->alpha = alpha;
}

/* The sound device asks for exactly the frames that the clock has passed, in integers. */
static void pull_audio(Env *env, uint64_t frame, unsigned hz, Run *run) {
    static int16_t block[AUDIO_CHUNK * 2];
    const MoTechAudioApi *audio = motech_soft_mixer_api(env->mixer);
    uint64_t due = frame * AUDIO_HZ / hz;
    while (run->pulled < due) {
        uint64_t left = due - run->pulled;
        size_t count = left < AUDIO_CHUNK ? (size_t)left : AUDIO_CHUNK;
        CHECK_EQ(audio->mix_frames(audio->self, block, count), (int)count);
        run->pulled += count;
    }
}

/* Keys that have happened by now wait in the input plugin. */
static void feed_due(Env *env, double played) {
    int due = 0;
    while (due < SCRIPTED && ((double)EVENT_TICKS[due] + 0.5) / SIM_HZ <= played) {
        due++;
    }
    env->feed.count = due;
}

/* One frame of the picture, and the position that a game would draw for a thing in motion. */
static double play_frame(Env *env, uint64_t frame, unsigned hz, Run *run) {
    double played = (double)frame / (double)hz;
    g_now = BOOTED_FOR + played;
    feed_due(env, played);
    CHECK(motech_engine_pump_input(env->engine) >= 0);
    int steps = motech_engine_frame(env->engine);
    CHECK(steps >= 0 && steps <= 1);
    pull_audio(env, frame, hz, run);
    return (double)env->game.ticks - 1.0 + env->game.alpha;
}

static void check_hitch(Env *env, unsigned hz) {
    g_now += HITCH_SECONDS;
    CHECK_EQ(motech_engine_frame(env->engine), STEP_CAP);
    CHECK_EQ(motech_engine_alpha(env->engine), 0.0);
    g_now += 1.0 / (double)hz;
    int after = motech_engine_frame(env->engine);
    CHECK(after >= 0 && after <= 1);
}

static Run play(unsigned hz) {
    Run run = {0};
    g_run = &run;
    g_now = BOOTED_FOR;
    Env env;
    const Setup setup = {
        .fixed_hz = SIM_HZ, .side = SMALL_SIDE, .physics = true, .clock = fake_clock};
    MoTechEngine *e = build(&env, &setup);
    env.mod.on_input = watched_input;
    env.mod.on_event = watched_event;
    env.mod.render = watched_render;
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    for (int i = 0; i < SCRIPTED; i++) {
        env.feed.events[i] = (MoTechInputEvent){.type = MOTECH_INPUT_BUTTON,
                                                .device = MOTECH_DEVICE_KEYBOARD,
                                                .code = KEY_FIRE,
                                                .value = i % 2 == 0 ? 1.0f : 0.0f};
    }
    env.feed.count = 0;
    bool smooth = true;
    for (uint64_t frame = 0; frame <= hz / SIM_QUARTER; frame++) {
        double position = play_frame(&env, frame, hz, &run);
        double want = (double)frame * SIM_HZ / (double)hz - 1.0;
        smooth = smooth && (env.game.ticks == 0 || fabs(position - want) <= POSITION_SLACK);
    }
    CHECK(smooth);
    run.ticks = motech_engine_tick_count(e);
    run.shots = env.game.shots;
    MoTechStateSet state = {0};
    CHECK_EQ(motech_engine_state(e, &state), MOTECH_OK);
    static MoTechStateHash digest;
    CHECK_EQ(motech_state_hash(&state, &digest), MOTECH_OK);
    /* part 0 is the engine with the boot seed of this run, the rest is game, input and physics */
    CHECK_EQ(digest.count, 4u);
    for (uint32_t i = 1; i < digest.count; i++) {
        run.parts[i - 1] = digest.parts[i];
    }
    check_hitch(&env, hz);
    teardown(&env);
    g_run = nullptr;
    return run;
}

static void check_equal(const Run *base, const Run *run) {
    CHECK_EQ(run->ticks, base->ticks);
    for (size_t i = 0; i < 3; i++) {
        CHECK_EQ(run->parts[i], base->parts[i]);
    }
    CHECK_EQ(run->pulled, base->pulled);
    CHECK_EQ(run->shots, base->shots);
    CHECK_EQ(run->inputs, base->inputs);
    CHECK_EQ(run->events, base->events);
    for (int i = 0; i < SCRIPTED; i++) {
        CHECK_EQ(run->input_tick[i], base->input_tick[i]);
        CHECK_EQ(run->event_tick[i], base->event_tick[i]);
    }
}

/* The mixer gives the same bytes whatever the size of the blocks that a refresh rate asks for. */
static void check_mixer_blocks(unsigned hz) {
    constexpr size_t FRAMES = 2400;
    static int16_t whole[FRAMES * 2];
    static int16_t parts[FRAMES * 2];
    static int16_t tone[97];
    for (size_t i = 0; i < 97; i++) {
        tone[i] = (int16_t)((int)i * 131 - 6000);
    }
    const MoTechPcm pcm = {tone, 97, 1, 44100};
    const MoTechPlayDesc loop = {
        .pcm = &pcm, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f, .loop = true};
    MoTechSoftMixer *a = motech_soft_mixer_create((uint32_t)AUDIO_HZ, nullptr);
    MoTechSoftMixer *b = motech_soft_mixer_create((uint32_t)AUDIO_HZ, nullptr);
    CHECK(a != nullptr && b != nullptr);
    const MoTechAudioApi *one = motech_soft_mixer_api(a);
    const MoTechAudioApi *many = motech_soft_mixer_api(b);
    CHECK(one->play_pcm(one->self, &loop) > 0);
    CHECK(many->play_pcm(many->self, &loop) > 0);
    CHECK_EQ(one->mix_frames(one->self, whole, FRAMES), (int)FRAMES);
    size_t done = 0;
    for (uint64_t block = 1; done < FRAMES; block++) {
        size_t due = (size_t)(block * AUDIO_HZ / hz);
        due = due < FRAMES ? due : FRAMES;
        CHECK_EQ(many->mix_frames(many->self, parts + done * 2, due - done), (int)(due - done));
        done = due;
    }
    CHECK_EQ(memcmp(whole, parts, sizeof(whole)), 0);
    motech_soft_mixer_destroy(a);
    motech_soft_mixer_destroy(b);
}

/* Menu fades, eased values and the blinking cursor end alike, so no frame time rounds to zero. */
static void check_ui_time(unsigned hz) {
    double dt = 1.0 / (double)hz;
    float moved = 1000.0f;
    MoTechUiTransition fade;
    motech_ui_transition_start(&fade, 0.0f, 1.0f, 0.25f);
    MoTechRomBlink blink = {0};
    for (unsigned i = 0; i < hz / SIM_QUARTER; i++) {
        moved = motech_ui_approach(moved, 2000.0f, 40.0f, dt);
        motech_ui_transition_advance(&fade, dt);
        CHECK_EQ(motech_rom_blink_advance(&blink, dt), MOTECH_OK);
    }
    CHECK_NEAR(moved, 1010.0, 0.05);
    CHECK_NEAR(motech_ui_transition_value(&fade), 1.0, 1e-4);
    CHECK_NEAR(blink.phase, 0.25, 1e-9);
}

/* The fastest tick rate under a faster picture: every other frame ticks, none is lost. */
static void check_fast_ticks(void) {
    g_now = BOOTED_FOR;
    Run run = {0};
    g_run = &run;
    Env env;
    const Setup setup = {
        .fixed_hz = 1000.0, .side = SMALL_SIDE, .physics = true, .clock = fake_clock};
    MoTechEngine *e = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    int total = 0;
    for (unsigned frame = 0; frame <= 40; frame++) {
        g_now = BOOTED_FOR + (double)frame / 2000.0;
        int steps = motech_engine_frame(e);
        CHECK_EQ(steps, frame > 0 && frame % 2 == 0 ? 1 : 0);
        total += steps;
    }
    CHECK_EQ(total, 20);
    teardown(&env);
    g_run = nullptr;
}

int main(int argc, char **argv) {
    test_begin();
    static const unsigned rates[] = {60, 144, 240, 500, 1000, 2000};
    unsigned hz = 0;
    for (size_t i = 0; argc == 2 && i < sizeof(rates) / sizeof(rates[0]); i++) {
        char name[16];
        test_format(name, sizeof(name), "%u", rates[i]);
        hz = strcmp(argv[1], name) == 0 ? rates[i] : hz;
    }
    CHECK(hz != 0);
    if (hz != 0) {
        make_game_files();
        Run base = play(BASE_HZ);
        CHECK_EQ(base.ticks, 15u);
        CHECK_EQ(base.inputs, SCRIPTED);
        CHECK(base.events > 0 && base.shots > 0);
        CHECK_EQ(base.pulled, AUDIO_HZ / SIM_QUARTER);
        Run run = play(hz);
        check_equal(&base, &run);
        check_mixer_blocks(hz);
        check_ui_time(hz);
        if (hz == 2000) {
            check_fast_ticks();
        }
        memfs_free(&g_fs);
    }
    return test_finish();
}
