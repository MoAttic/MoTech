#include "check.h"
#include "motech/picture_clock.h"

/* Even steps from uneven wake ups at usual and weird rates, a display off its named rate, a missed
 * refresh, a stall, a display slower or faster than its name, a rate that changes unnamed, with and
 * without a named one, and pictures at no fixed rate. */

constexpr double START = 5.0;
constexpr double PERIOD = 1.0 / 60.0;
constexpr double NS = 1e9;
/* How early or late the loop of a real machine wakes up, in seconds. */
constexpr double LATE = 0.84e-3;
/* A picture is wrong when its time is off by more than this part of its time on the screen. */
constexpr double WRONG_PART = 0.1;
/* The seconds of a show that count as its start. */
constexpr double START_SECONDS = 2.0;

static uint32_t seed;

/* An even spread from -1 to 1 that is the same in every run. */
static double noise(void) {
    seed = seed * 1664525u + 1013904223u;
    return (double)(seed >> 8u) / 8388607.5 - 1.0;
}

static uint64_t at(double seconds) {
    return (uint64_t)llround((START + seconds) * NS);
}

/* Shows pictures at one rate under the name of another and returns the worst step after six
 * seconds, as a part of a period. */
static double worst_step(double hz, double named_hz, double wake_error) {
    MoTechPictureClock clock = {0};
    const double period = 1.0 / hz;
    const int pictures = (int)(hz * 12.0);
    double worst = 0.0;
    double given = 0.0;
    bool kept = true;
    seed = 7;
    for (int i = 0; i <= pictures; i++) {
        const double shown = i * period;
        const uint64_t now = at(shown + wake_error * noise());
        const double step = motech_picture_clock_step(&clock, now, NS / named_hz);
        given += step;
        kept = kept && step >= 0.0 && fabs(given - shown) < 0.05;
        if (i > pictures / 2) {
            worst = fmax(worst, fabs(step / period - 1.0));
        }
    }
    CHECK(kept);
    return worst;
}

static void check_even_steps(double hz) {
    const double error = fmin(0.002, 0.25 / hz);
    CHECK(worst_step(hz, hz, 0.0) < 1e-6);
    CHECK(worst_step(hz, hz, error) < 0.06 * error * hz + 1e-4);
    CHECK(worst_step(hz, hz * 1.001, 0.0) < 1e-3); /* a display slower than its name */
}

static void test_even_steps(void) {
    static const double rates[] = {24.0, 37.0, 59.94, 60.0, 120.0, 144.0, 240.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        check_even_steps(rates[i]);
    }
}

/* The most pictures of all rates, in a budget of its own. */
static void test_even_steps_at_984(void) {
    check_even_steps(984.0);
}

/* A display that goes from 48 to 144 Hz and back in ten seconds, and one that changes between the
 * two every five seconds. Every other rate is a fixed one. */
constexpr double RAMP = -1.0;
constexpr double STEPS = -2.0;

static double display_hz(double hz, double seconds) {
    const double part = fmod(seconds, 10.0) / 5.0;
    if (hz == RAMP) {
        return 48.0 + 96.0 * (part < 1.0 ? part : 2.0 - part);
    }
    if (hz == STEPS) {
        return part < 1.0 ? 48.0 : 144.0;
    }
    return hz;
}

/* What a show gave. The errors are in seconds. */
typedef struct Show {
    size_t start_wrong; /* the wrong pictures of the start */
    size_t wrong;       /* the wrong pictures after it */
    double start_worst;
    double worst;
    double p95;
    double ahead; /* the time given out less the time on the screen, at the end */
} Show;

static int by_size(const void *a, const void *b) {
    const double left = *(const double *)a;
    const double right = *(const double *)b;
    return (left > right) - (left < right);
}

/* Shows pictures for some seconds. A name of 0 is no fixed rate. */
static Show watch(double hz, double named_hz, double wake_error, double seconds) {
    static double errors[4096];
    MoTechPictureClock clock = {0};
    const double named_ns = named_hz > 0.0 ? NS / named_hz : 0.0;
    Show show = {0};
    size_t settled = 0;
    double given = motech_picture_clock_step(&clock, at(0.0), named_ns);
    double shown = 0.0;
    seed = 7;
    while (shown < seconds && settled < sizeof(errors) / sizeof(errors[0])) {
        const double period = 1.0 / display_hz(hz, shown);
        shown += period;
        const uint64_t now = at(shown + wake_error * noise());
        const double step = motech_picture_clock_step(&clock, now, named_ns);
        const double error = fabs(step - period);
        given += step;
        if (shown < START_SECONDS) {
            show.start_wrong += error > period * WRONG_PART;
            show.start_worst = fmax(show.start_worst, error);
        } else {
            show.wrong += error > period * WRONG_PART;
            show.worst = fmax(show.worst, error);
            errors[settled++] = error;
        }
    }
    CHECK(shown >= seconds);
    qsort(errors, settled, sizeof(errors[0]), by_size);
    show.p95 = settled > 0 ? errors[settled * 95 / 100] : 0.0;
    show.ahead = given - shown;
    return show;
}

/* Every display that names its true rate is even from its first picture on. */
static void test_true_rates(void) {
    static const double rates[] = {60.0, 59.94, 59.95, 119.88, 50.0,  48.0,  72.0,  75.0, 85.0,
                                   90.0, 100.0, 120.0, 144.0,  165.0, 180.0, 240.0, 47.0, 53.0,
                                   61.3, 67.0,  73.5,  91.7,   113.0, 137.0, 143.85};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const Show clean = watch(rates[i], rates[i], 0.0, 4.0);
        const Show late = watch(rates[i], rates[i], LATE, 6.0);
        CHECK(clean.start_worst < 1e-8 && clean.worst < 1e-8);
        CHECK(late.start_worst < 0.04e-3 && late.worst < 0.035e-3);
        CHECK_NEAR(clean.ahead, 0.0, 1e-6);
        CHECK_NEAR(late.ahead, 0.0, 2e-3);
    }
}

/* A display that shows another rate than it names is even after its first pictures. The time it
 * loses or wins in them stays as it is. */
static void check_other_rate(double hz, double named_hz, size_t late_wrong) {
    const Show clean = watch(hz, named_hz, 0.0, 8.0);
    const Show late = watch(hz, named_hz, LATE, 8.0);
    CHECK(clean.start_wrong <= 2 && late.start_wrong <= late_wrong);
    CHECK(clean.worst < 1e-6 && late.worst < 0.05e-3);
    CHECK_NEAR(clean.ahead, 0.0, 1.0 / named_hz);
    CHECK_NEAR(late.ahead, 0.0, 1.0 / named_hz);
}

static void test_slower_than_named(void) {
    check_other_rate(50.0, 60.0, 3);
    check_other_rate(48.0, 60.0, 3);
    check_other_rate(45.0, 60.0, 3);
    check_other_rate(59.0, 60.0, 3);
    check_other_rate(100.0, 120.0, 3);
    check_other_rate(50.0, 144.0, 3);
    /* One and a half periods read as one or two, and at 240 Hz a late wake up is as long as the
     * step between the rates, so both take some pictures more. */
    check_other_rate(40.0, 60.0, 8);
    check_other_rate(200.0, 240.0, 8);
}

static void test_faster_than_named(void) {
    check_other_rate(61.3, 60.0, 3);
    check_other_rate(62.0, 60.0, 3);
    check_other_rate(75.0, 60.0, 3);
    check_other_rate(90.0, 60.0, 3);
    check_other_rate(120.0, 60.0, 3);
    check_other_rate(144.0, 60.0, 3);
    check_other_rate(240.0, 60.0, 3);
    check_other_rate(165.0, 120.0, 3);
}

/* A display that changes its rate all the time is followed, whatever it names. */
static void test_ramp(void) {
    static const double names[] = {144.0, 60.0, 0.0};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const Show clean = watch(RAMP, names[i], 0.0, 20.0);
        const Show late = watch(RAMP, names[i], LATE, 20.0);
        CHECK(clean.start_wrong <= 1 && late.start_wrong <= 2);
        CHECK(clean.wrong == 0 && clean.p95 < 0.15e-3);
        CHECK(late.wrong <= 8 && late.p95 < 0.25e-3);
        CHECK_NEAR(clean.ahead, 0.0, 0.02);
        CHECK_NEAR(late.ahead, 0.0, 0.02);
    }
}

/* With no named rate an even loop is followed exactly, a late wake up moves nothing much, and a
 * jump of the frame time shows at once. */
static void test_variable_refresh(void) {
    static const double rates[] = {48.0, 60.0, 90.0, 144.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const Show clean = watch(rates[i], 0.0, 0.0, 6.0);
        const Show late = watch(rates[i], 0.0, LATE, 6.0);
        CHECK(clean.start_worst < 1e-8 && clean.worst < 1e-8);
        CHECK(late.wrong == 0 && late.p95 < 0.06e-3);
    }
    const Show clean = watch(STEPS, 0.0, 0.0, 20.0);
    const Show late = watch(STEPS, 0.0, LATE, 20.0);
    CHECK(clean.start_worst < 1e-6 && clean.worst < 1e-6);
    CHECK(late.wrong <= 6 && late.p95 < 0.06e-3);
}

/* Missed pictures, single and in a row, are whole periods of the named rate and no slower display.
 */
static void test_missed_pictures(void) {
    MoTechPictureClock clock = {0};
    double last_shown = 0.0;
    double shown = 0.0;
    double worst = 0.0;
    double given = motech_picture_clock_step(&clock, at(0.0), NS * PERIOD);
    seed = 7;
    for (int i = 0; i < 1200; i++) {
        shown += PERIOD * (noise() > 0.4 ? 2.0 : 1.0);
        const uint64_t now = at(shown + LATE * noise());
        const double step = motech_picture_clock_step(&clock, now, NS * PERIOD);
        given += step;
        worst = fmax(worst, fabs(step - (shown - last_shown)));
        last_shown = shown;
    }
    CHECK(worst < 0.05e-3);
    CHECK_NEAR(given, shown, 2e-3);
}

static void test_missed_refresh_and_stall(void) {
    MoTechPictureClock clock = {0};
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0), NS * PERIOD), 0.0, 0.0);
    double last = 0.0;
    for (int i = 1; i < 100; i++) {
        last = motech_picture_clock_step(&clock, at(i * PERIOD), NS * PERIOD);
    }
    CHECK_NEAR(last, PERIOD, 1e-6);
    last = motech_picture_clock_step(&clock, at(101.0 * PERIOD + 0.003), NS * PERIOD);
    CHECK_NEAR(last, 2.0 * PERIOD, 2e-4);
    last = motech_picture_clock_step(&clock, at(102.0 * PERIOD + 1.0), NS * PERIOD);
    CHECK_NEAR(last, PERIOD + 1.0, 2e-4);
}

/* The display goes to another rate and back to the one it names, and the clock goes with it. */
static void test_back_to_named(void) {
    static const double rates[] = {50.0, 90.0, 120.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        MoTechPictureClock clock = {0};
        double shown = 0.0;
        double last = 0.0;
        for (int f = 0; f < 600; f++) {
            shown += 1.0 / rates[i];
            last = motech_picture_clock_step(&clock, at(shown), NS * PERIOD);
        }
        CHECK_NEAR(last, 1.0 / rates[i], 1e-6);
        for (int f = 0; f < 600; f++) {
            shown += PERIOD;
            last = motech_picture_clock_step(&clock, at(shown), NS * PERIOD);
        }
        CHECK_NEAR(last, PERIOD, 1e-6);
    }
}

static void test_no_fixed_rate(void) {
    MoTechPictureClock clock = {0};
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0), 0.0), 0.0, 0.0);
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0123), 0.0), 0.0123, 1e-9);
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.01), 0.0), 0.0, 0.0); /* it went back */
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.02), 0.0), 0.01, 1e-9);
    CHECK_NEAR(motech_picture_clock_step(&clock, at(9.02), 0.0), 9.0, 1e-9); /* a stall */
}

static void test_settle(void) {
    CHECK_NEAR(motech_picture_clock_settle(0.4, PERIOD, PERIOD), 0.0, 0.0);
    CHECK_NEAR(motech_picture_clock_settle(0.0, PERIOD, PERIOD), 0.875 * PERIOD, 1e-12);
    CHECK_NEAR(motech_picture_clock_settle(1.0, PERIOD, PERIOD), 0.875 * PERIOD, 1e-12);
    CHECK_NEAR(motech_picture_clock_settle(0.0, 0.4 * PERIOD, PERIOD), 0.475 * PERIOD, 1e-12);
}

static void test_edges(void) {
    test_missed_pictures();
    test_missed_refresh_and_stall();
    test_back_to_named();
    test_no_fixed_rate();
    test_settle();
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {
        {"even", test_even_steps},           {"even_984", test_even_steps_at_984},
        {"true_rates", test_true_rates},     {"slower", test_slower_than_named},
        {"faster", test_faster_than_named},  {"ramp", test_ramp},
        {"variable", test_variable_refresh}, {"edges", test_edges},
    };
    test_begin();
    test_run_part(argc, argv, parts, sizeof(parts) / sizeof(parts[0]));
    return test_finish();
}
