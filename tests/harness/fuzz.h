#ifndef MOTECH_TEST_FUZZ_H
#define MOTECH_TEST_FUZZ_H

#include <stddef.h>
#include <stdint.h>

/*
 * The two seams between libFuzzer and a project. A parser takes the bytes as they are. A driver
 * plays a world of any genre or a menu, and the harness turns the bytes into its steps. A fuzz
 * program defines the constant motech_fuzz_target with one of the two and nothing else. The harness
 * holds the entry point of libFuzzer. A project that fetches MoTech adds its programs through
 * cmake/MoTechFuzz.cmake.
 */

/* The most buttons a driver has. Button n is bit n of every mask. */
constexpr uint32_t MOTECH_FUZZ_BUTTONS_MAX = 64;
/* The most kinds of action a driver has. */
constexpr uint32_t MOTECH_FUZZ_ACTIONS_MAX = 256;
/* The axes of one step: two sticks. */
constexpr size_t MOTECH_FUZZ_AXES = 4;
/* The bytes one step takes from the input. A shorter rest is no step. */
constexpr size_t MOTECH_FUZZ_STEP_BYTES = 11;

/* The bytes of an input that are not read yet. */
typedef struct MoTechFuzzBytes {
    const uint8_t *data;
    size_t size;
} MoTechFuzzBytes;

/* Takes the next byte, or 0 when none is left. */
uint8_t motech_fuzz_byte(MoTechFuzzBytes *bytes);

/* Takes two bytes as a number from 0 to 1, both included. */
float motech_fuzz_unit(MoTechFuzzBytes *bytes);

/*
 * A parser of files, packets or saves. libFuzzer hands it a heap copy of exactly `size` bytes, so a
 * read past the end is found. It is right to refuse bad bytes. `parse` returns null when it kept
 * every promise and else the name of the broken one. It MUST free what it took.
 */
typedef struct MoTechFuzzParser {
    const char *(*parse)(const uint8_t *bytes, size_t size);
} MoTechFuzzParser;

/*
 * What a player does in one step. A driver reads the members that its world has and gives them
 * their meaning. A menu may read the action and the pointer, a vehicle the axes and the buttons,
 * and an order to a squad may be an action. A button keeps its level until a later step turns it.
 */
typedef struct MoTechFuzzStep {
    uint64_t index;               /* counts from 0 */
    double seconds;               /* time since the last step, 0 to a quarter of a second */
    uint32_t action;              /* below the actions of the driver */
    uint64_t held;                /* buttons down now */
    uint64_t pressed;             /* buttons that went down in this step */
    uint64_t released;            /* buttons that went up in this step */
    float axes[MOTECH_FUZZ_AXES]; /* -1 to 1 */
    float pointer_x, pointer_y;   /* 0 to 1 across the surface */
} MoTechFuzzStep;

/*
 * A world or a menu that plays steps. The same bytes give the same steps, so `open` MUST start from
 * the same state every time and no function may read a clock. Every function is required.
 */
typedef struct MoTechFuzzDriver {
    uint32_t actions; /* 1 to MOTECH_FUZZ_ACTIONS_MAX */
    uint32_t buttons; /* 1 to MOTECH_FUZZ_BUTTONS_MAX */
    /* Starts a world. It may take setup bytes, such as a level or a seed. Null refuses them. */
    void *(*open)(MoTechFuzzBytes *setup);
    void (*step)(void *world, const MoTechFuzzStep *step);
    /* Runs after open and after each step. Null when every rule holds, else the broken one. */
    const char *(*broken)(const void *world);
    void (*close)(void *world);
} MoTechFuzzDriver;

/* What a fuzz program tests. Exactly one of the two is set. */
typedef struct MoTechFuzzTarget {
    const MoTechFuzzParser *parser;
    const MoTechFuzzDriver *driver;
} MoTechFuzzTarget;

/* How one input ended. */
typedef enum MoTechFuzzOutcome {
    MOTECH_FUZZ_HELD = 1,  /* every promise held */
    MOTECH_FUZZ_REFUSED,   /* the driver opened no world from the setup bytes */
    MOTECH_FUZZ_BROKEN,    /* a promise broke */
    MOTECH_FUZZ_BAD_TARGET /* the target is not one whole parser or driver */
} MoTechFuzzOutcome;

/* The outcome, the broken promise or null, and the steps that ran. */
typedef struct MoTechFuzzResult {
    MoTechFuzzOutcome outcome;
    const char *broken;
    uint64_t steps;
} MoTechFuzzResult;

/* Runs one input. A world that was opened is always closed. */
[[nodiscard]] MoTechFuzzResult motech_fuzz_run(const MoTechFuzzTarget *target, const uint8_t *data,
                                               size_t size);

/* The target of this program. The program defines it. */
extern const MoTechFuzzTarget motech_fuzz_target;

/*
 * The entry point that libFuzzer calls. It runs motech_fuzz_target and aborts on a broken promise,
 * so libFuzzer keeps the input. It returns -1 for refused setup bytes, which keeps them out of the
 * corpus, and else 0.
 */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#endif
