# Offline play progress (Overwatch 0.8 beta, build 24919)

This branch makes the archived 0.8 beta playable offline through Prometheus. The beta was built to be a client of a
server that no longer exists, so much of the game (abilities, deployables, ultimates) waited for answers that never
came. The work here plays the server's part for the local player. Engine details, addresses and how each finding was
made are in [NOTES.md](NOTES.md).

Scope: only the archived beta. Nothing here touches the live game, Battle.net or Blizzard servers, the patcher, or
anything to do with anti-cheat. No game files are in this repository.

## Works

**Starting a game**
- The main menu's Play button starts a game in one press, on any of the 8 maps (map and hero saved in
  `Overwatch/Prometheus/play_settings.json`; optional start at launch).
- Heroes spawn at the map's spawn points, facing the right way; spawn room doors open.
- Switching maps in game (Play menu), without the crash that a switch caused before.
- Borderless window instead of exclusive fullscreen.
- Changing hero anywhere (Play menu > "Change hero anywhere", on by default); the new hero takes the old one's place.
  *New, not tested in game yet.*
- Per-hero health at spawn: the real health/armour/shield values (component 0x28) instead of the 169 placeholder,
  including D.Va's mech (100 health + 400 armour). *Compile-checked only, not tested in game yet.*
- D.Va ejecting to her pilot (entity 0x40A, 150 health) when the mech is destroyed (health reaches 0 or the mech
  entity disappears), placed where the mech was. *Compile-checked only, not tested in game yet.*

**Weapons and abilities**
- Projectiles (rockets, grenades, Fire Strike, Concussive Blast, Symmetra's orb) are created and explode.
- Abilities that waited on a server-decided timer finish (they used to get stuck).
- Tracer's Recall rewinds correctly; D.Va spawns in her mech.
- Ultimates charge (over 30 s, always ready, or off: Play menu > Ultimate charge).

**Deployables and summons** (server-only script nodes emulated)
- Torbjorn's turret: placed, friendly outline, removed when you change hero.
- Hanzo's Dragonstrike: the dragons fly.
- Junkrat's RIP-Tire: held during the wind-up, then driven along the floor with the chase camera; stops at walls,
  detonates.
- Mei's Blizzard: the drone lands and the storm deploys, in the friendly color.
- Mei's Ice Wall: all 5 pillars are created (only 1 was before); the pillar script's default entry and rise nodes
  19/22 are now executed too. Visibility not tested in game yet.

**Teams**
- The player and what it creates are on a team, so they count as friendly (no enemy outlines or colors).

**Testing tools**
- Auto Test plays every hero by itself, presses each ability and reports what reacts, with optional screenshots,
  aiming (`pitch=`, `yaw=`, `sweep=`), button sequences and projectile tracking.
- Landing-projectile telemetry: `PROMETHEUS_LANDING_TELEMETRY=1` logs every scripted projectile's entity
  definition, script ids, entry game messages, components and last position (`[LAND]` lines); the experimental
  `PROMETHEUS_LANDING_AUTO=1` also places removed scripted projectiles again and delivers their entry messages.
- Created-entity trace: `PROMETHEUS_TRACE_CREATED=1` logs each entity created by the server-node emulation with its
  final position/rotation/scale, rendering flags and component list (`[CREATE]` lines).
- Server-node experiments: `PROMETHEUS_CREATE_ENTITY_SCRIPTS=<hex>,<hex>` (or `all`) extends the
  `ActionCreateEntity` emulation beyond Mei's pillar script (`0xC9`, `0x1C7`, `0x5AD` are known uses);
  `PROMETHEUS_FORWARD_GAME_MESSAGES=1` forwards `ActionSendGameMessage` to its non-local target entity's scripts
  (e.g. gameplay scripts talking to a created deployable). Both are off by default and compile-checked only.
- Static enemy dummies: Play menu > "Spawn enemy dummy (Tracer)" / "Clear dummies" (`bots.cpp`). *Compile-checked
  only, not tested in game yet; no bot AI yet (they stand, can be shot, and respawn).*
- Offline hitscan damage to dummies: local shots hook `ExecuteShotRaycast` (`0xD45240`), ray-test other-team hero
  capsules and subtract from shield/armour/health (`[DUMMY_HIT]` log). Dummies respawn 3 s after death.
- Dummies shoot back: alive dummies within 25 m hit the local hero for 6 every 1.5 s (`[BOT_HIT]`), so the
  death/respawn loop can be played. Play menu > "Dummies shoot back" toggles it.
- Experimental dummy movement: Play menu > "Dummies move (experimental)" makes them face/chase/strafe around their
  spawn point (3 m/s, up to 18 m from spawn) by writing the scene/mover/movement-state pose. Off by default.
- Minimal match flow (`match_flow.cpp`): waits for the local hero, broadcasts match-start message `0x71` once per
  map, falls back to removing spawn doors after 1 s, tracks team 0/1 kills/deaths (first to 20 kills or 180 s,
  env `PROMETHEUS_MATCH_KILLS` / `PROMETHEUS_MATCH_SECS`), Tab scoreboard (logical button 168), VICTORY/DEFEAT
  result and F8/Play-menu rematch. *Compile-checked only.*
- Local death/respawn: health 0 starts a 2 s timer, then the hero respawns at the map spawn point; F9 hurts by 50
  (Shift+F9 kills) for testing. *Compile-checked only, not tested in game yet.*

## Not working yet

- Ice Wall pillars and the Blizzard drone are invisible although they exist.
- Thrown items vanish when they land instead of sticking: Junkrat's Concussion Mine and Steel Trap, Torbjorn's armor
  pack, Hanzo's Sonic Arrow. Their script/entity/message ids are not in the table yet; use the landing telemetry
  above to capture them (`PROMETHEUS_LANDING_AUTO=1` is an experiment).
- Some projectiles reportedly pass through walls (Pharah's rockets, Zarya's grenade and Graviton Surge); in tests in
  spawn rooms they hit the walls, so where this happens is not known yet.
- Zarya's Graviton Surge sticks but shows no vortex.
- Torbjorn's turret cannot be upgraded with the hammer.
- Enemy dummies have no AI yet (static targets; offline hitscan damage and respawn exist).
- No game modes, no other players or bots; LAN play is a later goal.
