# RetroAchievements plugin

Runs the achievements of [RetroAchievements](https://retroachievements.org) for a rebuilt game, behind the generic contract `motech/achievement_observer.h`. A game never needs this plugin. The engine has no word of it, and a game has one line that opens it.

The library `rcheevos` reads the memory of the game and decides every unlock, as the service demands. The game reports nothing. Its own achievements in `motech/achievement.h` go on beside it with all their notices.

## Use

```c
MoTechMemoryPeek memory = {MOTECH_TABLE_HEADER(MoTechMemoryPeek), game, game_peek};
MoTechObserverSetup setup = {MOTECH_TABLE_HEADER(MoTechObserverSetup),
                             .client = "MyGame", .version = "1.1.0",
                             .content_hash = md5_of_the_original, .folder = user_folder,
                             .fs = motech_fs_host(), .memory = &memory};
MoTechAchievementObserver observer;
int rc = motech_retroachievements_open(&setup, &observer);
```

After that line the game knows the generic table alone.

- `frame`: after each simulation tick.
- `idle`: in a menu and while paused.
- `cheats`: when a cheat goes on and when the last one goes off. Only a cheat pauses the achievements. A mod never does.
- `take_notice`: with each picture, until it returns false.
- `status`, `entry_at`, `sign_in`, `sign_out`: on an account page.
- `close`: at the end.

## Reading memory

- `read` gets the addresses of the set. They start at 0 and are not those of the original processor.
- The bytes come in the order that emulators show to `rcheevos`. Some machines store a word the other way round there, so compare a few values with an emulator first.
- `read` returns 0 for an address that the game lacks. The achievements that need it are then off.
- A game covers its whole set when `unsupported` of `status` is 0. `missing_at` lists each address that is missing, one behind a pointer only once a frame reads it.

## Files

Only the user of the machine can read them.

- `retroachievements.json`: the player name and a token, never the password.
- `retroachievements-unlocks.json`: every known unlock, and whether the service has it.
- `retroachievements-set-<hash>.json`: the last set, as the service sent it.

## Network

- One worker thread does every request and write, so `frame` and `idle` never wait. `close` cancels the running request and joins the thread, with libcurl within about a second.
- An unlock goes to the disk before it is sent. After a failure the plugin tries again in 1 second and doubles the wait up to 2 minutes. A later start goes on with what is left.
- A start without a network uses the set and the unlocks of the last start. Only the first start needs one.
- Requests use HTTPS alone, by WinHTTP on Windows and libcurl elsewhere. A host with its own client, such as Android, fills `MoTechRetroAchievementsHttp` for `motech_retroachievements_open_with`.
- Every request is in Casual Mode, the only one allowed for a rebuilt game.

## Build

```sh
cmake -S plugins/retroachievements -B build-ra -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-ra
ctest --test-dir build-ra --output-on-failure
```

It fetches nothing. The tests bring their own service, disk and memory. The real HTTPS client is checked by hand, see `docs/HandProofs.md`.

## Vendored library

`vendor/rcheevos` is a part of rcheevos 12.5.0, unchanged, under the MIT license. The plugin takes unlocks over through `can_submit_achievement_unlock` of `rc_client_internal.h`, which is no public header, so check that hook with each new version.
