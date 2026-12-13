# Native engine replication: research handoff

The shipped mod uses its own replication; a guest as an Unreal thin client
is a separate, unsafe experiment in `src/coop/research.cpp`, behind
`[Research]` options. Item 3 of the [co-op roadmap](COOP-ROADMAP.md) is a
bounded spike to decide whether it becomes the long-term architecture. Complete run details, logs and earlier
investigations are in the [research log](REPLICATION-RESEARCH.md).

## What the experiments established

- The game's default socket subsystem uses SteamSockets: `SteamNetDriver`
  worked, while `IpNetDriver` failed to bind. The mod's Steam transport must
  not drain packets while the engine owns P2P.
- Loading a new map after startup crashed in Bend code. The experiment
  substituted `MovePendingLevel`, retained the local Bend controller and used
  spectator joining before spawning a compatible native pawn.
- That transition cleared the guest's navigation system. The gated
  `ClientNavigation=1` experiment recreated it and avoided the observed
  crash; this is not proof of a generally safe transition.
- With additional experimental pawn replication, possession, movement and
  input changes, one paired run demonstrated mouse look and movement.
  Gamepad input and player-0 side effects were not established.
- A host enemy's movement replicated, but health did not until the
  experimental health lifetime property was added. A later death replicated
  health and tear-off but not the enemy's appearance or death presentation.
  A separate AI/respawn probe crashed the host; its exact trigger was not
  isolated.
- **2026-12-04, `native-join` (one PC, two Steam accounts):** a joined
  guest took over a host-spawned Bend pawn, walked intermittently during a
  10-minute session, observed movement on a proxy near a debug-spawned enemy
  and a proxy death state, then disconnected. Proximity did not prove identity.
  In both runs the proxy had `SkeletalMesh=null` and `AnimInstance=null`,
  so these checks did not show a visible enemy.
  Both games reached their menu quits; the host had the known lab shutdown
  crash and guest clean shutdown was unverified. No enemy combat was
  exercised. The guest's original debug session ended at takeover, so its
  saving block did not persist through the joined session, although the
  pre-exit story-slot hashes were unchanged. The updated scenario rechecks
  protection on the taken-over pawn and checks the original hashes after
  exit. The first combat run attempted to rearm protection before the pawn
  settled; the second rearmed it but observed no active AI. Neither verified
  combat or continuous protection through takeover. A third run also found no
  active AI after requesting ten swarmers; its host screenshot showed a
  loading tip while the guest screenshot showed the game world. One image
  does not establish whether the game or capture was stuck, or why the spawn
  did not activate. A staged control then showed host gameplay before the
  guest joined and loading screens after joining and takeover; the host
  still reported a live pawn. A further control found an in-viewport host
  loading widget and the host's own focused game window during the loading
  images. W moved the host before joining, but did not move it after
  takeover, where an obstruction was possible. A join trace found
  construction of that widget, loading audio events and a local-controller
  loading-level visibility event, but its aggregate counts do not establish
  order or cause. Both games stuck on loading screens during cleanup; after
  normal window-close requests their save hashes matched the baselines.
  An ordered follow-up placed the widget construction inside the loading
  level's BeginPlay chain, reached through an `ABendAmbientGenerator`
  loading-screen request after the remote controller's BeginPlay. It did
  not identify the generator instance or why loading persisted. Both games
  again needed normal window-close requests, their post-exit save hashes
  matched, the host had the known lab shutdown crash, and the guest's clean
  exit was unverified. A further trace identified the host loading request as
  occurring inside the joining controller's ambient generator Tick, with a
  live Steam connection. Its later completion state and the guest's loading
  source were not observed; both games again needed normal window-close
  requests and post-exit hashes matched, with the same shutdown limitations.
  A recovered follow-up found the same generator/controller association on
  the guest and raw state 3 at first post-Tick and final samples on both
  games. Each had only one Tick sample; state 3 has multiple possible
  writers, so neither continuous ticking nor completion is established.
  Both games exited after normal Alt-F4 requests; post-exit save hashes
  matched and the stopped clones were archived. The supervisors reported zero
  and no OS crash was recorded, but clean native shutdown remains unverified.
  The pause control then measured `paused=0` and `global=1.0000` on both
  games before and after joining despite the loading screens. On each, the
  loading generator matched the world singleton during its two observed
  ticks; after the pin, the world pointer matched the local generator. The
  loading stack used actor dispatch, distinct from a separate `UWorld::Tick`
  singleton call path, so the pin's causal role is unproven. After normal
  Alt-F4 requests all post-exit save hashes matched; the guest had the known
  Steam-thread SIGSEGV, while the host had no OS crash record. Both clean
  shutdowns remain unverified. See the research log.
  The next run found `IsActorTickEnabled=true` at both samples about 30 s
  apart, but still only one Tick callback; after the pin, the world pointer
  matched the local generator. This is consistent with redirected singleton
  dispatch, not proof of cause. Keep the pin because it protects teardown.
  The opt-in `trace-on`/`trace-off` diagnostic now tracks the local generator
  and the generator correlated with loading-widget construction separately.
  Its state samples include cumulative Tick-call counts and the last delta;
  the final sample reports counts even when state did not change. The trace
  attempts to hook each distinct ambient-generator vtable it encounters
  through ProcessEvent, reports validation failures, and restores successful
  hooks at trace-off. The 2026-12-07 trace after sandbox sign-in recorded
  continued local-generator calls on both games. The loading-generator count
  remained 1 on the guest, while the host's increased from 1 to 43; the
  samples do not establish when the host's additional calls occurred
  relative to the pin
  ([evidence](REPLICATION-RESEARCH.md#native-loading-generator-tick-comparison-2026-12-07-one-pc-two-games-steam)).
  A subsequent per-call trace recorded one host and nine guest loading
  generator calls, all before the pin, followed by local-generator calls.
  The guest's first call stack contained an actor dispatch return address,
  and its next eight contained a singleton dispatch return address; this
  agrees with the observed singleton associations. Stack candidates and
  recorded calls do not prove complete dispatch coverage or why loading
  persists, and this run cannot time the earlier host calls
  ([evidence](REPLICATION-RESEARCH.md#native-loading-per-call-dispatch-trace-2026-12-07-one-pc-two-games-steam)).
  Identify a teardown-safe test for continued loading-generator dispatch,
  and separately test an unobstructed input path. Do not suppress the widget without
  establishing why loading persists. The observed
  teardown needed four fixes in `research.cpp`:
  - `net-disconnect` keeps the guest's world for the `?closed` travel and
    only calls `UEngine::ShutdownWorldNetDriver` (`exe+0x2c0d870`); stock
    `LoadMap` of the same map faults in game-mode setup.
  - The `LoadMap` passthrough without a pending game prunes
    `PlayerControllerList` to the local controller.
  - The host destroys the departed player's `AmbientSpawnGenerator`
    (it caches the controller at `+0xcf0` and faults after garbage
    collection) and any pawn left behind.
  - Each `ABendPlayerController` stores its ambient spawner in one global
    (`exe+0x4d4b028`) that `UWorld::Tick` uses; a joined controller
    replaces the host's, so the research tick keeps it on the local
    controller's spawner (`+0xab0`).
  A general port must apply the same cleanup to every departing remote
  controller, not only `net-possess` pawns.

These are narrow research results, not working campaign co-op. Guest world
authority, interaction, UI and mission behavior remain unresolved. Do not
repeat the mismatched controller/pawn pairs: a plain `PlayerController` with
the Bend pawn (Run A) fails Bend's controller cast, and a Bend controller
with a generic `Character` pawn (Run B and the Character pawn fallback)
leaves the Bend pawn cache null and crashed. Run C used the matching native
pair. Do not treat a successful debug command as proof of player control.

## Code and tools

- `src/coop/research.cpp`: network probes, engine-driver experiments and
  guarded replication hooks. Fixed RVAs apply only to build 19221447.
- `src/coop/steam.cpp`: Steam P2P handling when the engine owns the session.
- `src/coop/coop.cpp`: debug command dispatch and local-controller selection.
- `tools/re/`: read-only executable, dump, cross-reference and pak-index
  analysis helpers. See [offline executable analysis](DEVELOPMENT.md#offline-executable-analysis)
  and the research log for the build-specific findings.

## Remote input and screenshots

Use the [isolated lab](../tools/lab/README.md) for paired game instances and
the [remote game-session controller](DEVELOPMENT.md#remote-game-session-controller)
for its input and screenshot interface. Never deploy experimental builds to
real player installations or saves. Back up test ASI, INI and saves, archive
logs outside the repository, and restore and verify hashes after each run.

## If resuming this research

Start from the run evidence, not old commands or machine state. Isolate one
failure or subsystem per test, retain matching replication layouts on both
peers, and validate movement, gameplay and teardown independently. Follow the
roadmap item's question and stop rule rather than open-ended probing.

## Follow-up gates toward campaign co-op

Keep the current two-player implementation as the playable path until the
native experiment demonstrates the same safety and gameplay. A native port
requires evidence for each gate, not just a successful engine connection:

1. **Visible enemies and combat.** Identify an individual host AI and its
   guest proxy without ambiguous nearest-actor matches; replicate the actual
   appearance and animation assets, then check on-screen presentation.
   Exercise natural targeting, attacks against the guest, guest shots and
   melee, authoritative health, death and hit reactions. An invisible or
   unidentified attacker must never be scored as working combat.
2. **Host-owned story and saves.** Join with deliberately different saves,
   verify the guest's original files before and after the session and exit,
   and confirm the host alone advances missions, checkpoints and saves.
   Repeat hot joins, departures, failures and recovery without allowing a
   guest to overwrite its own progress.
3. **Playing together.** Test continuous movement and camera/input,
   character appearance, weapons, flashlights, interactions, time, weather,
   menus, vehicles and mission transitions with both players active. Test
   streaming boundaries, separation and regrouping explicitly; a nearby
   teleport does not establish independent free roam.
4. **Lifecycle and crowds.** Exercise repeated joins, leaves, reconnects and
   clean shutdowns with no stale controllers or spawners. Test horde crowd
   members separately, including presentation, hits, performance and
   bandwidth; their components are not ordinary replicated actors.
5. **Real networks and more players.** Repeat the core loop on two dedicated
   PCs over Steam with recorded latency, save hashes and restored installs.
   Supporting more than one guest requires a separate multi-peer session,
   identity, authority and scaling design and tests; the existing protocol is
   two-peer and the current native experiment proves only one guest.

Promote a gate only at its measured QA level. Paired games on one PC,
debug-generated events and skipped visual checks do not prove a two-PC
campaign playthrough.
