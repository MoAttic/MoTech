<!-- motech:generated, do not edit by hand -->
Prev | [Up](../../Home.md) | [Next](gamemode_hud.md)

# achievement_observer

The contract of an achievement service that judges a game by itself. The service reads the memory of the game and decides every unlock, so the game reports nothing and holds no rule. It is the counterpart of the sink in motech/achievement.h, which takes the unlocks that a game decided. Both run side by side. An observer is no sink, so it never hides a notice of the own achievements of a game. A plugin fills the table, and the engine knows no service. A game MUST call the table from one thread.

- Module: `contracts`
- Header: `include/motech/achievement_observer.h`

## Types

- `MoTechMemoryPeek`: read copies bytes from an address of the original machine and returns how many it copied. It returns 0 for an address that the game does not serve, and then every achievement that needs the address is off.
- `MoTechObserverSetup`: client and version name the program to the service. content_hash is the fingerprint of the original file that the player installed from, as the service defines it. The plugin keeps its files in folder.
- `MoTechObserverState`: Names the step between a signed out player and a judged game.
- `MoTechObserverStatus`: Holds the player, the counts of the set and the unlocks that the service lacks yet. reason is a text for the player after a failure and empty otherwise.
- `MoTechObserverNoticeKind`: Names the event behind the texts of a notice.
- `MoTechObserverNotice`: Holds texts of its own. picture is the web address of a picture, or empty.
- `MoTechObserverEntry`: Holds its texts, its points and how the player stands.
- `MoTechAchievementObserver`: name is the display name of the service. - sign_in starts a sign in and returns at once. status tells how it went. It returns MOTECH_ERR_INVALID for a bad name or password, MOTECH_ERR_EXISTS while a player is signed in and MOTECH_ERR_FULL while an earlier sign in waits for its answer. - sign_out forgets the sign in. Unlocks that were not sent wait for that player. - frame judges the game once. Call it after each simulation tick. - idle keeps the service alive without judging. Call it in menus and while the game is paused. - cheats tells whether a cheat is active. While one is, frame judges nothing. After the last one ends every condition starts over, so what a cheat left in memory unlocks nothing. Nothing else pauses the achievements, and a mod is no cheat. - status fills the state. - take_notice gives each notice once, the oldest first, and returns false when none waits. - entry_at reads one achievement of the set and returns false past the last one. - missing_at reads one address that the set asked for and the game does not serve. It returns false past the last one. An address behind a pointer shows up once a frame read it. - close ends the observer and every thread it started.
- `MoTechObserverOpen`: Fills the table and starts to sign in a player who signed in before.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](safety.md)
  - [status](status.md)
  - [fs](../../src/core/fs.md)
  - [plugin](../../src/core/plugin.md)
- Used By: none
