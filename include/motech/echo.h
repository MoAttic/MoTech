#ifndef MOTECH_ECHO_H
#define MOTECH_ECHO_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module An echo of any number of all pass sections on one delay line. A mixer keeps one for each
 * bus and runs the effect send of the bus through it. The game gives the sections, so a cartridge
 * keeps the room that it was written with.
 */

/**
 * One section of an echo.
 * @behavior Reads the line input and output frames ago, feeds the one into the other and adds its
 * part to what is heard. lowpass is the share of the last output that the next one keeps.
 * @invariant Both delays are 1 frame or more, every factor is finite and lowpass is 0 to 1.
 */
typedef struct MoTechEchoSection {
    size_t input, output; /* in output frames */
    float feedback, feed_forward;
    float gain; /* of the section in the sound that is heard, 0 for none */
    float lowpass;
} MoTechEchoSection;

/**
 * What an echo is made of.
 * @behavior The sections run in their order on each frame. An output of a section under silence is
 * cut to zero, so a tail ends and never turns into slow denormal numbers.
 * @invariant There is one section or more. silence is above 0 and in the units of the samples.
 */
typedef struct MoTechEchoDesc {
    const MoTechEchoSection *sections;
    size_t section_count;
    float silence;
} MoTechEchoDesc;

/**
 * An echo and its line.
 * @behavior Holds the sound that still goes round and the sections it goes through.
 * @invariant One thread runs it.
 */
typedef struct MoTechEcho MoTechEcho;

/**
 * Makes a silent echo.
 * @behavior Copies the sections and takes a line as long as their longest delay needs.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or a section that breaks its rule and
 * MOTECH_ERR_NOMEM without memory, and then writes nullptr.
 */
[[nodiscard]] int motech_echo_create(const MoTechEchoDesc *desc, MoTechEcho **out);
/**
 * Frees an echo.
 * @behavior Takes the line and the sections with it.
 * @invariant Null is allowed.
 */
void motech_echo_destroy(MoTechEcho *echo);
/**
 * Runs frames of one channel through the echo.
 * @behavior Writes what is heard of the sections for each frame of send. An echo whose line holds
 * nothing costs next to nothing until the next sound. wet may be send itself.
 * @invariant A send that is not finite counts as 0, so it leaves no trace. Nothing allocates or
 * locks. A null argument writes nothing.
 */
void motech_echo_run(MoTechEcho *echo, const float *send, float *wet, size_t frames);

#endif
