# Native engine replication: research handoff

The shipped mod uses its own replication. A guest as an Unreal client of the
host is a separate, unsafe experiment in `src/coop/research.cpp`, behind
`[Research]` options. It is item 8 of the [co-op roadmap](COOP-ROADMAP.md):
a budgeted spike with a gate, not the current architecture. This page holds
the conclusions; run details are in the
[research log](REPLICATION-RESEARCH.md).

## State (2026-12-13)

| Question | Answer | Evidence level |
|---|---|---|
| Can a guest join the host's world through the engine? | Yes, through `SteamNetDriver` with a matching Bend controller and pawn | Two PCs (October), one-PC Steam lab (December) |
| Can it walk and look? | Yes with mouse and keyboard; walking was intermittent in a 10-minute hold. Gamepad: no | Two PCs (Run G), lab |
| Does it see the host's enemies? | A proxy arrives and moves; health and tear-off replicate. It has no mesh and no animation, so nothing is visible | Lab and two PCs |
| Can it fight? | Never exercised. Three combat attempts found no active AI | Lab |
| Does the join show gameplay? | Yes, once the joining controller's ambient loading request is suppressed | Lab, one run |
| Can it leave safely? | **No.** The guest loses its pawn and stays black instead of reaching the title menu | Lab |
| Does the host survive a leave? | 50 s once, with the general generator reaper; a fault at `exe+0x59bb0e` once without it | Lab, one run each |
| Missions, UI, interaction, saves, hordes, distance | Untested | — |

## What the experiments established

- **Transport.** The default socket subsystem uses SteamSockets:
  `SteamNetDriver` works, `IpNetDriver` fails to bind. The mod's own Steam
  transport must not drain packets while the engine owns P2P.
- **Map load.** Loading a new map after startup crashes in Bend code. The
  experiment substitutes `MovePendingLevel`, keeps the local Bend controller
  and joins as a spectator before spawning a native pawn. That clears the
  guest's navigation system; `ClientNavigation=1` recreates it.
- **Bend removed replication.** The character classes override
  `GetLifetimeReplicatedProps` with an empty function, so pawns replicate
  nothing after spawning. `PawnReplication=1` restores the stock
  `ACharacter` list on ten vtables; `BendHealthReplication=1` adds Health.
  The native Health and hit-info notifications are empty functions, so hit
  reactions do not follow.
- **Movement.** Bend moves by animation root motion, which the host does
  not reproduce for a remote pawn. `ClientAuthoritativePosition=1` makes the
  host trust the client.
- **Player 0.** Input uses one static stack shared by all controllers, and
  the camera, HUD, missions and many Blueprints read player 0. The
  experiment skips the own controller's input, adopts its Blueprint input
  components and promotes the taken-over controller to index 0. The side
  effects of that promotion on HUD, minimap and menus are unchecked.
- **Appearance.** A debug-spawned enemy's mesh and animation instance are
  assigned locally on the host and do not reach the proxy
  (`SkeletalMesh=null`, `AnimInstance=null`).
- **Loading screen.** The joining controller's `ABendAmbientGenerator`
  requests a loading screen on both games. Suppressing that one request
  shows gameplay. Why the request never completes on its own is unknown.
- **Teardown.** A leave needs all of these, and is still not safe:
  - `net-disconnect` keeps the guest's world for the `?closed` travel and
    only calls `UEngine::ShutdownWorldNetDriver` (`exe+0x2c0d870`); stock
    `LoadMap` of the same map faults in game-mode setup.
  - The `LoadMap` passthrough without a pending game prunes
    `PlayerControllerList` to the local controller.
  - The host destroys the `AmbientSpawnGenerator` of every departed remote
    controller (it caches the controller at `+0xcf0` and faults after
    garbage collection) and any pawn left behind.
  - Each `ABendPlayerController` stores its ambient spawner in one global
    (`exe+0x4d4b028`) that `UWorld::Tick` uses; the research tick keeps it
    on the local controller's spawner (`+0xab0`).

## Blockers, in order

1. **Guest leave.** After `net-disconnect` the guest world is valid at
   first, then `BendGameMode.GoToMainMenu` leaves no pawn and a black
   screen. Clean exit and the guest's post-exit save hashes are unverified.
2. **Host after a leave.** One 50-second survival does not prove the
   reaper is the cause; `exe+0x59bb0e` (null read during subobject
   construction) has no confirmed trigger.
3. **Save protection through takeover.** The guest's debug saving block
   ended at takeover in the first runs; continuous protection is unproven.
4. **A visible enemy.** No proxy has had a mesh or an animation.

## What a full port would still need

Native join gives transport, actor channels and movement. It does not give
gameplay sync, because Bend's classes carry no replicated state or RPCs.
Each of these needs its own patch or channel, as in the mod-owned design:
enemy appearance and animation, hit reactions and death presentation,
weapons and aiming, guest damage to enemies, interaction prompts, mission
and objective state, cutscenes, HUD and menus for a non-zero player, Steam
Input for the guest, vehicles, hordes (crowd components are not actors),
and streaming around a second player.

These are narrow research results, not working campaign co-op. Do not
repeat the mismatched pairs: a plain `PlayerController` with the Bend pawn
(Run A) fails Bend's controller cast, and a Bend controller with a generic
`Character` pawn (Run B) leaves the Bend pawn cache null and crashed. Do
not treat a successful debug command as proof of player control.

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
failure or subsystem per test, keep matching replication layouts on both
peers, and validate movement, gameplay and teardown independently.

The roadmap gives this spike three more live runs. **Gate to continue:** in
two consecutive runs the guest joins, walks for ten minutes, leaves to a
verified title menu, loads its own save with unchanged hashes, and the host
survives. Do not rerun `native-loading-suppress`, `native-disconnect-cleanup`
or any loading-screen trace without a new written hypothesis. If the budget
is spent without passing the gate, record the blocker here and stop.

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
