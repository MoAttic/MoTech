<!-- motech:generated, do not edit by hand -->
[Prev](../net/net.md) | [Up](../../Home.md) | [Next](achievement_profile.md)

# achievement

The achievements of a player, kept offline first. A game or a mod brings its achievements in a plain data file and reports counters. The engine finds what a counter unlocks, writes it to the profile of the player and only then tells each sink. It knows no game and no service: a service is a sink that a plugin fills. The data file is an object with the member game and the list achievements. Each entry has the texts id, name, goal, metal and counter and the whole number target. The texts badge and model may be left out. An id starts with the game and a dot, a metal is bronze, steel or gold, and no text holds an escape. A file with one bad entry is refused as a whole.

- Module: `pack`
- Header: `include/motech/achievement.h`
- Source: `src/pack/achievement.c`

## Types

- `MoTechAchievement`: Names the game, the texts a player reads, the pictures and the counter that drives it.
- `MoTechAchievementState`: Holds the value of its counter and when it was unlocked, in seconds since 1970 UTC.
- `MoTechAchievements`: Holds the counters, the unlocks and the achievements of every loaded game.
- `MoTechAchievementSink`: unlock takes one id and returns MOTECH_OK once the service has it. After any other answer it is asked again with the next report. progress and draws_banner may be nullptr.

## Functions

- `motech_achievements_open`: Reads the file, or starts an empty profile when there is none. A null path keeps the profile in memory. Counters and unlocks of a game that is not loaded stay in the file.
- `motech_achievements_close`: Frees it. Every change was written when it was reported.
- `motech_achievement_load`: Takes the whole file or nothing of it. An achievement whose counter stands at its target already unlocks with no notice.
- `motech_achievement_report`: Keeps the highest value of the counter, unlocks what it reached, writes the profile and then tells the sinks. A new unlock raises a notice.
- `motech_achievement_count`: Reports the sum of the value held and by.
- `motech_achievement_adopt`: Is motech_achievement_report without a notice.
- `motech_achievements_begin`: Every report until motech_achievements_commit counts and unlocks at once.
- `motech_achievements_commit`: Writes the profile once and then tells the sinks.
- `motech_achievement_counter`: Returns the highest value that was reported.
- `motech_achievement_total`: Returns how many there are in all games.
- `motech_achievement_at`: Fills what is asked for. out and state may be nullptr.
- `motech_achievement_take_notice`: Gives each unlock once. A notice is dropped while a sink draws a banner of its own.
- `motech_achievement_add_sink`: Copies the table and tells the sink every unlock the profile holds, so what was earned offline arrives.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [fs](../core/fs.md)
  - [plugin](../core/plugin.md)
- Used By:
  - [achievement_profile](achievement_profile.md)
