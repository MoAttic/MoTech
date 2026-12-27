#ifndef MOTECH_PAUSE_H
#define MOTECH_PAUSE_H

#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The pause of a game as separate facts: why it paused, whether the simulation clock
 * stops, whether gameplay sound holds, whether rumble may run and whether the pointer is free.
 * One thread owns the pause. It MUST show it to other threads as whole copies, such as through a
 * mailbox of motech/mailbox.h. The pause is no part of the tick state.
 */

/**
 * Why a game is paused on this machine.
 * @behavior Names one local reason. The reasons of a pause are a set of these bits.
 * @invariant Each value is one bit of its own.
 */
typedef enum MoTechPauseReason {
    MOTECH_PAUSE_MENU = 1,       /* a menu or the pause screen is up */
    MOTECH_PAUSE_CONSOLE = 2,    /* the console is open */
    MOTECH_PAUSE_FOCUS_LOST = 4, /* the window has no focus */
    MOTECH_PAUSE_TOGGLE = 8      /* the player pressed pause */
} MoTechPauseReason;

/**
 * Who else lives in the world of the simulation.
 * @behavior Says whether this machine alone owns the simulation clock.
 * @invariant No value is 0, so an unset session is refused.
 */
typedef enum MoTechPauseSession {
    MOTECH_PAUSE_SOLO = 1,     /* a local pause stops the simulation clock */
    MOTECH_PAUSE_NETWORKED = 2 /* the remote world and the net tick keep running */
} MoTechPauseSession;

/**
 * The pause of one game.
 * @behavior Holds the reasons, the session, the single steps asked for, the step count at which
 * the running freeze began and how often rumble was cut.
 * @invariant A value is a plain copy of whole 64 bit words. motech_pause_init comes first and only
 * the functions of this header change it.
 */
typedef struct MoTechPause {
    uint32_t reasons; /* bits of MoTechPauseReason */
    uint32_t session; /* MoTechPauseSession */
    uint64_t step_requests;
    uint64_t step_floor;
    uint64_t rumble_cuts;
} MoTechPause;

/**
 * What a pause asks of each part of a game.
 * @behavior Holds one decision for the screen, the simulation, the sound, the pad and the pointer.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechPauseOutputs {
    bool ui_overlay_open;     /* draw the local menu, console or pause screen */
    bool sim_frozen;          /* run no tick */
    bool gameplay_audio_hold; /* hold gameplay sounds and keep music and UI cues */
    bool rumble_allowed;      /* false: no motor may run */
    bool capture_release;     /* give the pointer back to the player */
} MoTechPauseOutputs;

/**
 * Starts a pause with no reason.
 * @behavior Sets the session and clears the reasons and the counts.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null pause or an unknown session.
 */
[[nodiscard]] int motech_pause_init(MoTechPause *pause, MoTechPauseSession session);

/**
 * Raises or clears one reason.
 * @behavior Sets the bit of the reason. A freeze that begins drops the steps asked for earlier,
 * and rumble that stops counts one cut.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null or unstarted pause or a
 * value that is not one reason. The other reasons stay.
 */
int motech_pause_set(MoTechPause *pause, MoTechPauseReason reason, bool active);

/**
 * Joins or leaves a networked game.
 * @behavior Changes the session and keeps the reasons, so a solo game that was paused freezes.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null or unstarted pause or an
 * unknown session.
 */
int motech_pause_set_session(MoTechPause *pause, MoTechPauseSession session);

/**
 * Decides what the pause asks for.
 * @behavior Any reason holds gameplay sound, stops rumble and releases the pointer. A menu, the
 * console or the toggle opens the overlay. Only a solo game with a reason freezes the simulation.
 * @invariant Pure: equal pauses give equal outputs. The pause must not be null.
 */
[[nodiscard]] MoTechPauseOutputs motech_pause_outputs(MOTECH_NONNULL(const MoTechPause *) pause);

/**
 * Asks for one tick of a frozen simulation.
 * @behavior Counts one step that the simulation thread takes with motech_pause_take_step.
 * @invariant Returns MOTECH_ERR_INVALID and counts nothing for a null pause or a simulation that
 * is not frozen.
 */
int motech_pause_step(MoTechPause *pause);

/**
 * The simulation thread takes one step that is owed.
 * @behavior Returns true once for each step of the running freeze, and the caller runs one tick.
 * @invariant taken belongs to one consumer and starts at 0. A step of a freeze that ended is never
 * taken. Returns false for a null argument.
 */
[[nodiscard]] bool motech_pause_take_step(const MoTechPause *pause, uint64_t *taken);

/**
 * The input thread learns that its motors must stop.
 * @behavior Returns true once when rumble was cut since the last call, and the caller sends zero
 * to the pad. A cut between two calls is seen even when the game has resumed.
 * @invariant seen belongs to one consumer and starts at 0. Returns false for a null argument.
 */
[[nodiscard]] bool motech_pause_take_rumble_cut(const MoTechPause *pause, uint64_t *seen);

#endif
