#ifndef MOTECH_LOOK_MAILBOX_H
#define MOTECH_LOOK_MAILBOX_H

#include "motech/look.h"

/**
 * @module Lock free sharing of a look between the threads of a game. Exactly one input thread owns
 * the live look, exactly one simulation thread resets it and any thread reads it. No call waits
 * for a lock, so a slow game tick never holds back a picture.
 */

/**
 * The shared state between the input, the simulation and the render thread.
 * @behavior Holds the latest published snapshot of the look and the latest reset.
 * @invariant A reader always gets one whole snapshot, never a mix of two.
 */
typedef struct MoTechLookMailbox MoTechLookMailbox;

/**
 * Makes a mailbox.
 * @behavior Returns a mailbox that holds the zeroed look, or null without memory.
 * @invariant The caller frees it with motech_look_mailbox_destroy.
 */
[[nodiscard]] MoTechLookMailbox *motech_look_mailbox_create(void);

/**
 * Frees a mailbox.
 * @behavior Releases the memory of the mailbox. A null mailbox is ignored.
 * @invariant No thread may use the mailbox during or after this call.
 */
void motech_look_mailbox_destroy(MoTechLookMailbox *box);

/**
 * The input thread takes a reset of the simulation, before it turns the look.
 * @behavior Writes a waiting reset into the look and sets reset to true. The input thread then
 * drops the mouse counts and stick time it gathered before this call, which belong to the old view.
 * @invariant Input thread only. Returns MOTECH_ERR_INVALID and changes nothing for a null
 * argument. Each reset is taken once and only the latest one counts.
 */
int motech_look_mailbox_accept(MoTechLookMailbox *box, MoTechLook *look, bool *reset);

/**
 * The input thread shows its look to the other threads.
 * @behavior Publishes a copy of the look.
 * @invariant Input thread only. Returns MOTECH_ERR_INVALID and publishes nothing for a null
 * argument or a look whose generation is not the one the mailbox gave it.
 */
int motech_look_mailbox_publish(MoTechLookMailbox *box, const MoTechLook *look);

/**
 * The simulation thread sets the view, for a spawn, a teleport or a cutscene.
 * @behavior Posts the angles, with the pitch inside the limits of the tune, as a new generation.
 * Every read from now on answers with that view until the input thread has published it.
 * @invariant Simulation thread only. Returns MOTECH_ERR_INVALID and posts nothing for a null
 * argument, a bad tune or an angle that is not finite. The generation only grows.
 */
int motech_look_mailbox_reset(MoTechLookMailbox *box, const MoTechLookTune *tune,
                              MoTechLookAngles angles);

/**
 * Any thread reads the view.
 * @behavior Writes the latest published look, or the reset that the input thread has not
 * published yet. A tick passes the result to motech_look_consume.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument.
 */
int motech_look_mailbox_read(const MoTechLookMailbox *box, MoTechLook *out);

#endif
