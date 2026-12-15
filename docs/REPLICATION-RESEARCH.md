# Co-op research log

Dated live-test and offline-analysis evidence for Theys Gone. Entries record
what was observed at the time and may be superseded by later entries. Current
status and priorities are in the [co-op roadmap](COOP-ROADMAP.md);
native-replication conclusions are in the
[research handoff](REPLICATION-HANDOFF.md).

Sections are not in chronological order. Index by date:

| Date | Section |
|---|---|
| 2026-10-21 | Native-replication research (not shipped); Probe results; Phase 1 log |
| 2026-10-22 | Remote-control preparation; Partial Run A, Character pawn fallback, Run B |
| 2026-10-23 | Run B crash-site analysis; Run C; Run D and follow-up; Offline client navigation follow-up; Network RPC surface census; Run E; Run F |
| 2026-10-23/24 | Run G: thin-client movement and look |
| 2026-10-24 | Runs H to O |
| 2026-10-24/25 | Steam Deck isolated Run 1 bootstrap; paired production load; late-adoption menu rebuild |
| 2026-10-25 | Live-save fixture; Enemy pack replication; Mission discovery and passenger boarding |
| 2026-10-26/27 | Live mission lab |
| 2026-10-27 | Repeated paired resync attempt; Independent roaming; Free roam; Gradual enemy ownership handoff; Story mission catalog |
| 2026-10-28 | Passenger seat in a paired session; Stealth missions; Partner avatar during cutscenes |
| 2026-10-28/29 | Paired mission copies, frame peaks and save reloads |
| 2026-10-29/30 | Partner on the minimap; Host's story companion; Time and weather |
| 2026-10-30 | Protocol-v9 proxy second attempt; Host mission on the guest; Host mission weather; Region transition; Companion materials; Companion vehicles |
| 2026-10-31 | Weapon-wheel and pause timing; Shared menu pause; Co-op review scenarios |
| 2026-11-01 | Native host load and fast travel; Death, sleep and travel follow-up |
| 2026-11-06 | Join block, no-INI v12 join and native PLAYER SETTINGS; Title-menu settings, F9 boarding and the leave notice; Two-PC Steam session without an INI |
| 2026-11-29 | Scripted drop-in, drop-out and rejoin; A guest starting the host's next mission; Distance, the play area and story-signature drift; Guest catch-up and mission transitions; Joining while the host plays a story mission; Fast-travel regroup and far teleports; Shared sleep and encampment placement; Host enemies attacking a guest the host has left; Natural horde replication probes; Damage before horde pawns enter the enemy stream; Guarded damage and crowd transform follow-up; Runtime reflection for crowd member handles; Crowd member handle mapping; Repeated crowd component transform probe; Crowd placement and behavior API review; Native crowd manager spawn placement; Grounded crowd placement; Title sandbox diagnostics; Title sandbox failure regression; Crowd matrix getter trace; Hot-join adoption failure |
| 2026-11-30 | Failed resync; Recovery probe with missing OCR data; Save handles opened before joining; Failed hot-join recovery with OCR; Read-sharing locks on original saves; Failed and successful hot-join recovery with save locks; Retained load-failure follow-up; Divergent fake-host return failure; Save recovery after retained-game shutdown; Horde revalidation after save recovery; Drop-in/out and broad co-op revalidation; Story scenario startup failure; Horde POI steering follow-up; Horde POI actor and shutdown follow-up; Windows exit-code diagnostics and native teardown; Horde revalidation after Windows exit diagnostics; Supervised broad co-op revalidation |
| 2026-12-01 | Split gameplay/shutdown verdicts; Startup-hang recovery; Broad co-op regression; Targeted human-NPC replica rebuild regression; Native listener readiness and teardown; Native host listener without streaming-RPC drops; Mid-mission LAN join regression; Guest fault after story catch-up; Companion-suppression control; Complete companion mesh control; Matched native-listener filter controls; Complete companion mesh catch-up rerun; Broad co-op feature check and cleanup timeout; Drop-in/out and own-save rejoin; Story save ownership and mission isolation; Joining during PBC2 |
| 2026-12-03 | Distinct Steam users in the one-PC lab; Steam lobby co-op between two accounts on one PC; Steam drop-in/out, crash recovery and save transfer pacing |
| 2026-12-04 | Crash baseline and native Steam join; Guarded native combat attempts; Native presentation stage control; Native host input and focus control; Native loading join trace; Ordered native loading caller trace; Ambient generator loading attribution; Ambient loading completion trace; Native loading pause control; Native loading singleton association |
| 2026-12-07 | Native loading trace blocked by Steam identity; Native loading generator Tick comparison; Companion skin-cache setting and per-LOD path; Native loading per-call dispatch trace |
| 2026-12-13 | Lab state and two-PC baseline setup; Two-PC Steam baseline of the core loop; Native connected-loading suppression; Native teardown fault analysis; Native disconnect cleanup; Evidence review and roadmap rewrite; Two-PC Steam baseline, second session with debug tools; Horde-display host fault: cause found and fixed; Host fault at exe+0x2b954fe: offline analysis and readiness guard; Two-PC Steam session: guest keys and natural-pool enemies in both pipelines |
| 2026-12-14 | Mesh readiness guard: regression run; Enemy looks and materials: lab runs with pool-spawned Swarmers; Two-PC Steam session: enemy looks and materials; Two-PC Steam session: guest keys after a click, grey heads, crash tests; Grey enemy heads: cause found in the lab; Two-PC Steam session, roles swapped: crash recovery, debug walk, guest keys; Two-PC Steam session: grey heads persist; Steam refuses the pose stream; Stand-ins with the owner's materials: lab regression; Two-PC Steam session: stand-ins dressed as the owner's enemies; Stand-ins as the default: `coop` regression; Guest without god mode in a woken horde; Two-PC Steam session: guest without god mode in a woken horde; Host objective and cutscene on the guest |

## Weapon-wheel and pause timing investigation (2026-10-31)

Read-only analysis used the isolated `run1` executable, verified against
Steam build 19221447 (SHA-256
`17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`),
and a fresh full reflection dump from a disposable `time-control` lab clone.
No real game install or saves were modified.

The runtime controller Blueprint exposes `WeaponWheel_DID` (IntProperty),
`WeaponWheelTimeDilation` (FloatProperty), and the native bitfield
`WeaponWheelActive`. `OpenWeaponWheelAction` has locals for
`GetGameSpeedFloat`, multiplication, and `SetBendTimeDilation`'s output ID.
These are resolved by reflection in the implementation, not hard-coded
offsets.

Static disassembly confirms `BendGameplayStatics.SetBendTimeDilation`'s
native thunk at RVA `0x13beab0` calls `0x5bd0f0`. Requests are stored as
float/ID pairs; the lowest request determines world dilation.
`ResetBendTimeDilation`'s thunk at `0x13b7eb0` calls `0x5b9f70`, which removes
only the matching request before recomputing dilation. Removing the wheel's
own request therefore does not clear focus, combat, or other requests.
Setting global dilation to 1, or resetting all requests, would not provide
that isolation.

The plugin now removes the wheel request while connected, checks again after
controller events so an opening wheel is handled promptly, and recreates the
request if the partner disconnects while the wheel is open. No INI values,
game files, or network packet layouts are changed. The debug-only
`time-probe` reports the wheel and focus request IDs, wheel scale, global
dilation, and pause/camera-tick state.

| Path found | Evidence and current policy |
|---|---|
| Weapon/crafting wheel | Dedicated `WeaponWheel_DID`; only this request is removed while connected |
| Focus aiming | `FocusSlowMo_DID`, `FocusTimeDilation`; kept unchanged |
| Vehicle aiming | `VehicleManualAimTimeDilation`; separate native request path, kept unchanged |
| Melee hit effects | `GetTimeDilationValueForMeleeCriticalHit`, `GetTimeDilationValueForMeleeHitOnBike`; kept unchanged |
| Native pause menu | `OpenPauseMenu`, `TogglePauseMenu`, `GetPausedStatus`, `SetPauseWithCameraTick`; shared pause was added afterwards (next section) |
| Focus loss | Controller `PauseOnFocusLost`/`PauseOnFocusGained` and a static focus-loss handler; unchanged |
| Cinematic pause | `TurnOnCinematicPause`, world-settings `MatineeTimeDilation` and `Pauser`; not overridden |
| Map/inventory | Both observed with `paused=1`, `camera-tick=0`, `global=1.0000`; this is a true local pause, not a wheel-style dilation request |
| Other scripted menus | Need individual in-game observations |

### Isolated single-game smoke test

One real game in the disposable `time-control` clone, plus
`tools/fake_peer.py` on loopback UDP, exercised the connection transitions.
This is **not a paired game or two-PC validation**. The final candidate ASI
SHA-256 was
`1df5b0baf889f80748324e386837a85b21080930930115b686a1b91fc3cb117f`.

| Check | Recorded result |
|---|---|
| Standalone wheel (Q held) | Final log `21:16:33.791`: `wheel=1`, request `-2147483647`, `global=0.2000` |
| Join with wheel already open | `21:16:50.925`: peer connected; `21:16:50.941`: removed wheel request `-2147483647` |
| Preserve another slowdown | A separate `SetBendTimeDilation(0.1)` request `-2147483646` remained active after joining (`21:16:59.226`) and closing the wheel (`21:17:00.774`): `global=0.1000` |
| Reopen while connected | After explicitly removing only the injected request, `21:17:02.808`: visible wheel, `wheel=1`, `global=1.0000` |
| Disconnect with wheel open | `21:17:30.936`: restored request `-2147483644`; `21:17:44.040`: `wheel=1`, `global=0.2000` |
| Close after disconnect | `21:17:45.557`: `wheel=0`, `global=1.0000`; no stuck slowdown |
| Escape pause menu and M map | First candidate log `21:11:27.230` and `21:11:30.316`: `paused=1`, `camera-tick=0`, `global=1.0000`, with the simulator connected |
| I inventory | Final log `21:17:47.093`: `paused=1`, `camera-tick=0`, `global=1.0000`, playing alone |

The first candidate also demonstrated connected opening/closing at
`21:10:54.130` / `21:10:56.197` and disconnect restoration at
`21:12:20.143`. The final candidate adds guards for invalid scales, the
native scale-1/no-request case, and a missing restoration ID. The native
request IDs are negative in these runs; only `-1` is treated as invalid.

Logs and screenshots (`baseline.log`, `candidate-first.log`,
`candidate-final.log`, wheel, pause, map and inventory captures) are archived
outside the repo as `<archive>/time-control-20261031/`. The base ASI matched
the clone's pre-test backup
(`251025671c43a00cb850a80da76ec88ba7755767e42e440132a2dbb294539945`), as did
the base INI; the clone was removed afterwards.

The injected request proves selective removal, not real focus/combat overlap.
An aim/middle-click attempt did not activate focus (`focus-request=0`); it is
not counted as a focus test. Pause/map/inventory were unchanged in this
candidate; the shared menu pause is verified in the next section.

## Shared menu pause: paired lab verification (2026-10-31)

User-selected policy: one player's pause menu keeps gameplay running; both
players opening pause/map/inventory pauses both worlds. Closing either menu
resumes. Protocol v11 adds state flag `kMenuPause` without changing the
145-byte layout; v10 peers are rejected. Standalone/disconnected games keep
native pause and wheel timing.

Two **real game instances on one PC**, using disposable `pause-host` and
`pause-guest` reflink clones on the host PC, connected over loopback UDP
27883/27884. The guest used the existing sandboxed Steam client and native
host-save transfer (`HostSave=1`). Both gameplay pawns had health 121.875 at
`21:46:16.290` / `21:46:16.592`, with partner avatars/poses streaming.
This is paired in-game validation, **not a separate-PC or Steam-network test**.
Both ASIs had SHA-256
`49b4311def3b59db7e04ac0d6e869a4695252603b9317248f9989d970b3f9144`.

Reflection and live probes established two complementary queries:
`BendPlayerController.IsPauseMenuActive` detects Escape but not map;
`UIManager.IsPauseMenuActive` detects map/inventory but not Escape.
The implementation uses their logical OR, not the world's effective paused
flag, to publish menu intent. This keeps a vote active after suppressing the
native pause and avoids a feedback loop.

`GameplayStatics.SetGamePaused(false)` returned false even though
`GetPausedStatus` confirmed a successful unpause in the diagnostic run.
The final candidate verifies the actual pause state after invocation instead
of interpreting that return as failure. No hard-coded engine offsets,
global-dilation override, or full object scans were introduced.

| Paired check | Evidence |
|---|---|
| Host Escape only | `21:46:18.868`: host `paused=0 local=1 peer=0`; `21:46:20.151`: guest `paused=0 local=0 peer=1` |
| World keeps running with one menu | `GetTimeSincePlaythroughStart` advanced host 2473.36 → 2476.85 (`21:46:19.516` / `21:46:23.131`), guest 2417.86 → 2420.81 (`21:46:20.800` / `21:46:23.884`) |
| Both Escape menus | `21:46:37.228` host and `21:46:38.542` guest: `paused=1 local=1 peer=1`; both menus remained visible |
| Both worlds actually freeze | Host playthrough time stayed exactly 2488.65 from `21:46:37.859` to `21:46:43.456`; guest stayed exactly 2431.77 from `21:46:39.190` to `21:46:43.789` |
| Network stays responsive during shared pause | Host `21:46:43.496`: send 29.4/s, recv 28.6/s; guest `21:46:41.521`: send 28.5/s, recv 29.3/s |
| Host closes; guest Escape stays open | `21:46:46.362` host / `21:46:46.705` guest: both `paused=0`; guest still `local=1 peer=0` |
| Host map only | `21:47:12.247` / `21:47:12.592`: both `paused=0`, host vote 1, guest vote 0 |
| Host map + guest inventory | `21:47:14.798` / `21:47:15.646`: both `paused=1 local=1 peer=1`; screenshots verify the two different menus |
| Guest closes inventory; host map stays open | `21:47:18.363` / `21:47:18.726`: both `paused=0`; host still `local=1` |
| Host wheel only | `21:47:20.406` / `21:47:20.776`: host `wheel=1`, guest `wheel=0`, both `global=1.0000 paused=0` |
| Both wheels, then close | `21:47:21.936` / `21:47:22.812`: both `wheel=1 global=1.0000`, no menu-pause votes. `21:47:24.479` / `21:47:24.856`: both closed, global still 1 |
| Disconnect with host menu open | Before guest stop, `21:47:53.472`: host `paused=0`. Timeout `21:47:58.507` restored native pause; `21:48:02.627`: `paused=1 connected=0` |
| Standalone restoration | Close at `21:48:04.176`: `paused=0`. Wheel open `21:48:05.710`: `global=0.2000`; close `21:48:07.259`: global 1 |

The final logs contain no menu timing-control failures. Evidence
(`pause-host-final.log`, `pause-guest-final.log`, diagnostic-run logs and
screenshots) is archived outside the repo as
`<archive>/shared-pause-20261031/`. Base ASI/INI and the complete base Saved
tree matched each clone's pre-test backup; the clones were removed.

The F8 overlay and wheel do not request a shared pause, and no blanket unpause
is applied outside a controlled menu. Open items: see
[COOP-ROADMAP.md](COOP-ROADMAP.md).

## Native-replication research (not shipped)

The sections from here through Run O (2026-10-21 to 2026-10-24) test whether
Theys Gone could use Unreal's own listen-server replication (`UNetDriver`,
actor channels, property replication, RPCs) instead of, or underneath, its
custom datagram layer described in [HOW-IT-WORKS.md](HOW-IT-WORKS.md). None
of it is shipped; see [REPLICATION-HANDOFF.md](REPLICATION-HANDOFF.md) for the
conclusions.

## What the build contains

All evidence is from build 19221447 under Proton: the runtime reflection dump
(`dump-reflection`), the object census (`dump-objects`), and a string scan of
`DaysGone.exe`. No configuration inside the pak could be read: the pak uses
Oodle compression (method 4), so `DefaultEngine.ini` is only observable at
runtime (see `net-probe`).

### The engine's networking stack is compiled in

Reflected classes present at runtime:

| Area | Classes |
|---|---|
| Drivers | `Engine.NetDriver`, `OnlineSubsystemUtils.IpNetDriver`, `Engine.DemoNetDriver` |
| Connections | `Engine.NetConnection`, `OnlineSubsystemUtils.IpConnection` |
| Channels | `Engine.Channel`, `ActorChannel`, `ControlChannel`, `VoiceChannel` |
| Travel/session | `Engine.PendingNetGame`, `GameNetworkManager`, `GameSession`, `OnlineSession`, `OnlineSessionClient` |
| Package map | `CoreUObject.PackageMap`, `Engine.PackageMapClient` |
| Beacons | `OnlineBeacon`, `OnlineBeaconHost`, `OnlineBeaconClient`, `PartyBeacon*` |

Executable strings confirm the implementation, not just the type registry:
`UNetDriver::InitListen`, `UNetDriver::InitConnect`,
`UNetDriver::ProcessRemoteFunction`, `UNetConnection::InitRemoteConnection`,
`UNetConnection::Tick: Connection TIMED OUT`, `[UActorChannel] Actor: %s, Role: %i, RemoteRole: %i`,
`ReplicateProperties: Compare changelist value mismatch`, the control messages
`Welcome`, `Challenge`, `Netspeed`, `Upgrade`, `PCSwap`, `ActorChannelFailure`,
`Listening on port %d`, `Connecting to %s (%s) port %d`, `bind() failed`, the
travel failures `ETravelFailure::PendingNetGameCreateFailure/ServerTravelFailure`,
`SpawnDefaultPawnFor`, `K2_PostLogin`, `ChoosePlayerStart`, and the full
`net.*` console variable family (`net.RPC.Debug`, `net.Replication.DebugProperty`,
`net.ListActorChannels`, `net.MaxPlayersOverride`, ...).

Stock engine classes keep their replication surface: `Actor` has `Role`,
`RemoteRole`, `bReplicates`, `bReplicateMovement`, `ReplicatedMovement`,
`NetUpdateFrequency`, `SetReplicates`, `ForceNetUpdate`;
`CharacterMovementComponent` has the whole `ServerMove*` / `ClientAdjustPosition*`
RPC family; `PlayerController` has its `Server*` RPCs; `GameState` has
`ReplicatedWorldTimeSeconds`. `GameNetworkManager_0`, a `GameSession` and a
`PlayerState` are live in the persistent level even in single player.

### Steam and EOS net drivers are linked but not registered

The executable contains `/Script/OnlineSubsystemSteam`, `USteamNetDriver`,
`USteamNetConnection`, `SteamSockets`, `SteamNetworking006`, the
`k_EP2PSessionError*` strings, and `/Script/OnlineSubsystemEOS`. Neither module
appears in the reflection dump, so they are not started in this build: a
listen server would use `IpNetDriver` over UDP unless the module can be
loaded, which is a separate research item.

### Bend's gameplay is almost entirely single-player code

| Package | UFunctions | With `FUNC_Net` |
|---|---|---|
| `/Script/Engine` | 2747 | 88 |
| `/Script/BendGame` | 8182 | 11 |
| `/Script/GameplayAbilities` | 259 | 26 |

The 11 Bend RPCs are template leftovers from Epic's ShooterGame lineage:
`BendPawn.ServerEquipWeapon/ServerHolsterWeapon`,
`BendPlayerPawn.ServerSpawnEnemy/ServerSpawnDumbEnemy/ServerSpawnTestBox`,
`BendPlayerController.ServerCheat/ServerCheatAll/ClientPawnDied`,
`BendWeapon_Instant.ServerNotifyHit/ServerNotifyMiss`,
`BendMovementComp_VehicleNoDrive.BendServerUpdateState`. The matching
`OnRep_` functions exist on `BendPawn` (`OnRep_Health`, `OnRep_CurrentWeapon`,
`OnRep_LastTakeHitInfo`), `BendWeapon_Instant` (`OnRep_HitNotify`),
`BendRideVehicleComponent` (`OnRep_VehiclePawn`) and `BendPRI` (a `PlayerState`
with `Deaths`, `MonsterKills`).

Everything that makes Days Gone a game lives in `BendGameMode`:
`MissionManager`, `JobManager`, `WorldManager`, `AmbientEventManager`,
`SectorDataManager`, `PlayerRespawnManager`, `FogOfWar`, `UnlockManager`,
save mode flags, `Buddy`, `CurrentPlayerVehicle`. In Unreal, `GameMode` only
exists on the server, so this is already host-authoritative by construction.
The flip side: a joining client has no `GameMode`, and the game code that
reads these managers through the local game mode would find nothing.

The class chains are standard: `BendDefaultPlayerPawn_C > BendPlayerPawn >
BendPawn > Character > Pawn > Actor` and `SwarmerPawn_C > BendSwarmerPawn >
BendFreakerPawn > BendAIPawn > BendPawn > Character`. Every pawn is a
`Character`, so movement replication and `ServerMove` exist for all of them.

## Probe results (2026-10-21, main menu)

`net-probe` (DebugTools, writes `TheysGone-net.txt`) answered the unknowns:

| Question | Answer |
|---|---|
| `Engine.NetDriverDefinitions` | one entry: `GameNetDriver -> /Script/OnlineSubsystemGOG.NetDriverGOG`, fallback `/Script/OnlineSubsystemUtils.IpNetDriver` (the GOG class is absent on Steam, so the fallback applies) |
| `World.NetDriver` | null in single player; `GameNetworkManager_0` present |
| Roles | GameMode `Role=3 RemoteRole=0 bReplicates=false`; GameState, PlayerState, PlayerController `Role=3 RemoteRole=1 bReplicates=true` |
| Actors with `bReplicates` | 172 of 2155 at the menu: every AI pawn class (`SwarmerPawn_C`, `HordeSwarmerPawn_C`, wolves, deer, crows, survivors), `BendDefaultPlayerPawn_C`, the bike, `BendWorldSettings` per streamed level, `MatineeActor` |
| `CPF_Net` properties | Engine 80 in 22 classes; BendGame **17 in 8 classes** (`BendPawn` 5, `BendPlayerController` 3, `BendPRI` 4, plus one each on `BendMovementComp_VehicleNoDrive`, `BendRideVehicleComponent`, `BendWindGust`, `BendWeapon_Instant`, `VehicleController`) |
| Steam net driver | `SteamNetDriver` and `SteamNetConnection` classes are live at runtime (loaded after the earlier reflection dump) |

`dump-reflection` now prints `pflags=` and a `net` marker per property.

## Phase 1 log: getting a net driver up

1. **`open /Game/Maps/ORWorld/ORWorld?listen` crashes.** The engine's `LoadMap`
   path reaches `UWorld::SetGameMode`, which reads
   `GetWorldSettings()->DefaultGameMode` and finds no world settings for the
   freshly loaded map (`DaysGone.exe+0x2c5763c`, null + 0x378). The game never
   uses `LoadMap` after startup (menu-in-world, Continue loads in place), so the
   host must not reload. The crash site is only reached when `IsServer()` is
   true, so a joining client may still survive `LoadMap`; untested.
2. **`UWorld::Listen` is at RVA `0x2c52660`** (NetDriver check,
   `CreateNamedNetDriver` / `FindNamedNetDriver` / `SetWorld`, virtual
   `InitListen` at vtable slot `0x230/8`, `MaxInternetClientRate > 2500` clamp,
   `lanplay`). Calling it on the live world created `IpNetDriver_0` through the
   fallback definition, but `InitListen` failed and Listen dropped the driver.
3. **The failure text is `SteamSockets: binding to port 7777 failed (0)`.**
   `OnlineSubsystemSteam` registers its socket subsystem as the default, so an
   `IpNetDriver` cannot bind. (`InitListen` takes `(Notify, URL&, bool
   bReuseAddressAndPort, FString& Error)`; the error reference is the fifth
   argument and travels on the stack.)
4. **`USteamNetDriver` works.** `GameplayStatics.SpawnObject(SteamNetDriver,
   GameEngine_0)`, `UNetDriver::SetWorld` (RVA `0x29d0400`), `InitListen` with a
   default `FURL` (port 7777) returned true, and `World.NetDriver` was assigned.
   The game kept running at the menu with
   `/Engine/Transient.GameEngine_0.SteamNetDriver_0` attached. This driver is
   Steam P2P: clients connect with `open steam.<host SteamID64>` and get relay
   and NAT traversal from Steam. The driver is not registered in the engine's
   `FNamedNetDriver` list, so `FindNamedNetDriver` does not see it.

5. **The client cannot `LoadMap` either.** `open steam.<id>` on the Deck
   reached the host (`PendingNetGame`, `Welcome`), then `LoadMap` crashed in
   the same place. Fix: `net-connect` installs an inline hook on
   `UEngine::LoadMap` (RVA `0x2c013a0`). When a pending game is passed, the
   hook runs `UEngine::MovePendingLevel` (vtable slot `0x4c0/8`, which moves
   `Pending->NetDriver` into `World.NetDriver`, renames it `GameNetDriver` and
   calls `SetWorld`) on the world that is already running and returns success;
   `TickWorldTravel` then sends `NMT_Join` as usual. Both sides also need
   `Engine.NetDriverDefinitions` rewritten to `SteamNetDriver` (via
   `KismetStringLibrary.Conv_StringToName`), and the mod's Steam transport must
   accept the engine's P2P session request.
6. **The join handshake completes.** With the hook, the Deck ended up with
   `ServerConnection=SteamNetConnection_0` and a replicated
   `PlayerController` (`Role=2 RemoteRole=3`) owned by that connection: Hello,
   Challenge, Login, Welcome, Join and `SpawnPlayActor` all ran through Steam
   P2P between two PCs.
7. **The host crashes in its own player-spawn chain.** Three joins, three
   different crash sites, all inside `RestartPlayer` for player two while the
   host sat at the main menu: a Bend `BendDefaultPlayerController_C` virtual,
   a physics query during the new pawn's first tick, and
   `GameMode.InitStartSpot` (Bend override). Swapping
   `GameMode.PlayerControllerClass` to the engine `PlayerController` removed
   the first; `bStartPlayersAsSpectators=1` skips `RestartPlayer` entirely and
   removed the rest. The guest's pawn will have to be spawned by the mod.
8. **The mod's own Steam transport ate the engine's packets.**
   `SteamPeer::Poll` drained P2P channel 0 every frame and discarded anything
   not from the mod's partner. It now leaves the channel alone once
   `net-listen` / `net-connect` ran.
9. **Level-streaming RPCs killed the connection.** A ProcessEvent trace across
   the join showed the host sending 1798 `ClientUpdateLevelStreamingStatus`
   RPCs (one per streamed level) and the guest answering with
   `ServerUpdateLevelVisibility`, then `K2_OnLogout` within a second. Engine
   logging is compiled out (only the fatal-error logger remains), so the trace
   was the only way to see it. Dropping both RPCs and
   `ClientFlushLevelStreaming` in the ProcessEvent hook keeps the connection
   open in that experiment. This did not establish that global suppression
   is harmless: a later host-only run also dropped streaming calls on its
   local controller during a failed return to the title
   ([evidence](#native-listener-readiness-and-teardown-2026-12-01-one-pc-two-games)).
10. **The client destroyed its own controller.**
    `UNetConnection::HandleClientPlayer` (RVA `0x29b1f40`, SteamNetConnection
    vtable slot 80) destroys the local `BendDefaultPlayerController_C` and
    makes the replicated controller local; Bend code then asks for player 0's
    pawn, gets null and crashes (`DaysGone.exe+0x57a906`). A vtable wrapper
    hides the local controller during the call and restores it afterwards: the
    replicated controller keeps `Role=2`, its `NetConnection` and the
    connection's `State`/`PlayerController`/`OwningActor`, but no viewport or
    input.

**Result (2026-10-21, host at the title menu, guest at the title menu):** a
stable engine connection over Steam P2P between two PCs, alive after 60 s on
both sides with 9 open channels and no crash. The guest keeps its own Deacon
and controller. Replicated to the guest by the engine itself, without any mod
code: the host's `BP_BendGameState_C`, two `PlayerState`s, **the host's
`BendDefaultPlayerPawn_C`** and **its bike `BP_bike04Drifter_C`** (all
`Role=1`, simulated proxies), plus the guest's own `PlayerController`
(`Role=2`).

Later runs answered the open questions from this point: the host's Deacon
and populated-world AI replicate to the guest as proxies (Runs B to J).

INI knobs for the experiment: `[Research] ConnectUrl=steam.<host id>` on the
guest; `ControllerClass=`, `PawnClass=`, `SpectatorJoin=` on the host. Later
added: `ClientNavigation=1` on the guest (see "Offline follow-up: client
navigation lifecycle and probe artifacts"). The
probe now also lists `PROXY` actors (Role other than Authority), which on the
guest shows what the host replicates.

The original phased plan, step table and recommendation written here are
superseded; current native-replication conclusions are in
[REPLICATION-HANDOFF.md](REPLICATION-HANDOFF.md).

## Remote-control preparation (2026-10-22)

An authenticated HTTPS helper for screenshots and virtual input was installed
on both PCs (test infrastructure; no `net-*` command was run and no ASI or INI
changed). On the host PC, KDE Wayland capture and keyboard, mouse and virtual
gamepad input worked in the menus. On the Steam Deck only `gamescopectl
screenshot` captured the real output (X11 capture was black), and virtual
gamepad east/B did not close Options, so in-game virtual-controller routing on
the Deck was unverified.

## Partial Run A (2026-10-22)

**Status: incomplete; this is not a thin-client result.** Both games were
initially at their title menus. Before entering gameplay, each PC's Proton
`Saved` tree, game `Saved/SaveGames` and `TheysGone.ini` were backed up
outside the repo.

The host INI already had `ControllerClass=PlayerController`,
`PawnClass=BendDefaultPlayerPawn_C`, and `SpectatorJoin=1`. The guest's
`ConnectUrl` was `steam.<host SteamID>`. The host continued into the
`Locate sterile bandages` objective while the Deck stayed at the title menu.
`net-listen` succeeded: `UWorld::Listen returned true` and the host applied
the configured controller class and spectator-join setting.

`net-connect` on the Deck completed the join. The guest intercepted
`LoadMap`, retained its local `BendDefaultPlayerController_C`, and dropped
the streaming RPCs. The host's `net-probe` reported `ClientConnections=1`.
The guest probe showed an open connection with 9 channels and proxies for the
host's `BP_BendGameState_C`, `BP_bike04Drifter_C`, and
`BendDefaultPlayerPawn_C`, as well as the remote `PlayerController` and two
`PlayerState`s. No AI pawn appeared in that probe snapshot; this alone does
not establish whether AI replication works in another area.

The first host `net-possess` request failed with `Unknown debug command`.
Inspection showed that the installed ASI recognized `net-listen` and
`net-connect`, but not `net-possess` or `net-takeover`; the current local
`package/TheysGone.asi` did contain all four strings. After `make build`, the
current `0.3.0-dev` ASI (SHA-256
`6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51`) was
staged and installed on both PCs. The host game was exited before replacing
the loaded binary. The Deck was relaunched with the new ASI; no network
experiment commands have been run in that fresh Deck process.

At that point the host had not been relaunched with the new ASI: the
documented Steam pipe launch and `steam -applaunch 1259420` did not leave a
running game process. No save or game INI had been intentionally edited, and
pre-run backups were kept on both PCs.

### Run A continuation (2026-10-22)

After completing Steam's first-run Input prompt, the host PC launched with the
updated ASI and continued into gameplay. `net-listen` succeeded with
`ControllerClass=PlayerController`, `PawnClass=BendDefaultPlayerPawn_C`, and
`SpectatorJoin=1`. The Deck's `net-connect` succeeded. The host probe showed
one open `SteamNetConnection` with 9 channels; the guest retained its local
`BendDefaultPlayerController_C` and saw proxies for the host GameState, bike,
Deacon pawn, remote `PlayerController`, and two `PlayerState`s.

Host `net-possess` reported success: it spawned
`BendDefaultPlayerPawn_C_1` for the joined `PlayerController` and set that
controller's `Pawn` to the new actor. About three seconds later, the host
process crashed. The Unreal dump
`.../BendGame/Saved/Logs/unreal-v0-2026.10.22-19.54.44.dmp` records
exception `0xc0000005` at `DaysGone.exe+0x779962`, reading address `0x3d8`
from null. This followed possession closely, but the exact faulting code path
has not been resolved.

The Deck's subsequent probe did not show a replicated pawn on the remote
controller (`Pawn=null`), and `net-takeover` returned
`the replicated controller has no pawn yet`. Thus Run A did not reach the
client-control or movement checks and is not a thin-client result. The crash
means the default Bend pawn plus host possession is not viable in this setup
as tested; the generic `Character` fallback was tried in the following
experiments.

### Character pawn fallback (2026-10-22)

To separate the default Bend pawn from possession itself, the host's
`[Research] GuestPawnClass` was set to `Character`. With the host back in
gameplay, `ControllerClass=PlayerController` and `SpectatorJoin=1`,
`net-listen`, the Deck's `net-connect`, and the probes succeeded. The guest
still retained its local `BendDefaultPlayerController_C`; its proxy for the
remote `PlayerController` owned a replicated `Character_0` pawn with role 2.

Host `net-possess` spawned `Character_0` and assigned it to the remote
controller without an immediate host crash. On the Deck,
`net-takeover` acknowledged success, including `ClientRestart` and setting
the view target. The Deck game then crashed within seconds. Its dump
`unreal-v0-2026.10.22-20.19.21.dmp` records exception `0xc0000005` at
`DaysGone.exe+0x264ee02`, reading `0x350` from null. This establishes that
the generic pawn replicated and takeover ran, but not that player control is
stable. Movement, animation, and continued play were not verified.

The Deck's crash reporter was dismissed with **Don't Report** (no report was
submitted); a process check afterward found no Deck game or crash-reporter
process. At the end of this run, the host PC remained in gameplay with its pause
overlay open and still had the fallback `GuestPawnClass=Character` setting.
Run B is recorded below.

### Run B: Bend controller with Character fallback (2026-10-22)

For a controlled comparison, the host used an empty `ControllerClass`
(`BendDefaultPlayerController_C`) while keeping `GuestPawnClass=Character`
and `SpectatorJoin=1`. The host continued into the live `ORWorld` gameplay.
`net-listen` succeeded. The Deck connected with an open `SteamNetConnection`
and 222 channels. The guest probe showed the remote
`BendDefaultPlayerController_C` as a spectator with `Pawn=null`; the host
probe showed the matching remote controller and one client connection.

The in-game guest probe also saw host AI and world actors replicate. Examples
included 30 `SwarmerPawn_C`, 30 `FreakCrowPawn_C`, 20 `CrowPawn_C`,
18 `MarauderPawn_C`, 15 `RatPackPawn_C`, 12 `SurvivorPawn_C`, and 64
`StateMachine_Animal_C` proxies. This establishes actor replication in a
populated gameplay world, not synchronized AI decisions, combat, or mission
state.

Host `net-possess` reported that it spawned `Character_0` and that
`BendDefaultPlayerController_C_1.Pawn` was set to it. Within seconds, the host
crashed and its next debug request received no acknowledgment. The dump
`unreal-v0-2026.10.22-21.05.29.dmp` (modified at 21:20) records
`0xc0000005` at `DaysGone.exe+0x724a46`, a null-based read at `0x1f00`.
The stack contains ASI frames, but the responsible call has not been
identified. The Deck's subsequent probe still showed the remote controller
with `Pawn=null` and no `Character_0` proxy. `net-takeover` was therefore
not attempted in Run B.

The host crash reporter was dismissed with **Don't Report**; no report was
submitted. The host INI was restored from the pre-Run-A backup
(`ControllerClass=PlayerController`, no `GuestPawnClass` override).

### Run B crash-site analysis (2026-10-23)

The dump and matching game executable were copied from the host PC for local,
read-only analysis; no game files or settings were changed on either PC.
Their SHA-256 hashes are:

- Dump: `6eb199bfa3c9b03720eda9b5ffca6e675300c956fe20e8461a04b8c135d30651`
- `DaysGone.exe`: `17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`
- The host PC's deployed `TheysGone.asi` matches the local package hash:
  `6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51`

Disassembly confirms the exception at `DaysGone.exe+0x724a46` is the
instruction `mov rbx, [rcx+0x1f00]`; the faulting `RCX` is null. Its caller
at `+0x587c30` loads `RCX` from `[RDX+0x8d8]` immediately before calling that
helper. At the exception, `RDX` is `0x129c3ab00`, so the nested field at
`[RDX+0x8d8]` is the missing pointer. The caller function is itself invoked
from `+0x59a1c0`; neither native function has been identified by name.

This narrows the failure to a native game routine dereferencing a null nested
object after the possession attempt; it does **not** identify that
object as a controller, camera, HUD, or any other specific subsystem. The
minidump includes the relevant stack but not the heap memory for the object
at `0x129c3ab00`, and the inspected executable has no RTTI result identifying
these functions. A speculative guard or initialization would therefore be
unsafe. No new `net-possess` or `net-takeover` test was run; the guest pawn
was never received in Run B.

### Reflection-backed host crash diagnosis (2026-10-23)

The host PC already had `TheysGone-reflection.txt` with native thunk RVAs and
property offsets. It and the existing object dump were copied for offline
analysis, without launching either game. The executable hash matches the
one recorded above.

**Run A: the Bend pawn expects a Bend controller.** Before the fault at
`+0x779962`, the native routine loads the pawn's `Controller` at `+0x380`,
checks it against the class returned by `+0x132f270`, and clears the result
on a failed cast. That class registration contains `ABendPlayerController`.
The faulting instruction then reads `[RBX+0x3d8]` without a null check;
reflection identifies `PlayerController.PlayerCameraManager` at `0x3d8`.
Run A used a plain `PlayerController`, which cannot pass the Bend-controller
cast. The recorded read of address `0x3d8` is consistent with that null
cast result. This is a controller/pawn type mismatch, not evidence that the
native Bend pawn inherently cannot be possessed by a second player.

**Run B: the generic pawn leaves the Bend-specific pawn cache null.**
Reflection identifies `BendPlayerController.MyBendPawn` at `0x8d8` and
`BendPawn.RideVehicleComponent` at `0x1f00`. The fault path reads
`MyBendPawn` and passes it to the helper at `+0x724a40`, which dereferences
`RideVehicleComponent`. Thus the earlier unknown null argument is the
Bend-specific pawn reference, consistent with possessing a generic
`Character` rather than a `BendPawn`.

The caller's subsystem is also identified without RTTI: the virtual
function at `+0x59a1c0` is referenced by vtable slot RVA `0x3eef040`, in the
vtable installed at `+0x57f93a` by constructor `+0x57f920`. Its constructor
thunk is `+0x1271600`; the class-registration routine at `+0x128fb50`
references that thunk and names `ABendAmbientGenerator`. The generator's
routine at `+0x587c30` follows its controller pointer at `+0xcf0`, reads
the controller's `Pawn` at `+0x350`, then its `MyBendPawn` at `+0x8d8`.
The last field is null at the crash. The `0xcf0` field itself is not named
in the reflection dump.

These findings supersede the earlier inability to name the host fault
path. They explain why the two mismatched host combinations are invalid
tests of normal Bend gameplay. Run C below tested the matching pair; its
guest-side navigation failure is analyzed there.

### Run C: matching native controller and native pawn (2026-10-23)

The user approved use of both PCs for this test. Both games were initially
stopped; settings and saves were backed up outside the repo before changes.

Both deployed ASIs still matched
`6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51`.
The host used empty `ControllerClass`, `PawnClass=BendDefaultPlayerPawn_C`,
`GuestPawnClass=BendDefaultPlayerPawn_C`, and `SpectatorJoin=1`.

**Preflight confounder removed:** both original INIs had `Transport=udp`,
with the host PC joining the Deck in the shipped hybrid mode. The initial launch
auto-connected and started a host-save transfer before any engine-network
test. Both games were exited normally, both INIs were temporarily changed
to `Transport=menu`, and both games were relaunched. The actual Run C below
had no shipped hybrid peer traffic or streamed poses. Prior runs did not
explicitly isolate this setting, so their broad behavioral observations
should not be treated as clean native-only comparisons.

**Host possession succeeded.** The host continued into gameplay.
`net-listen` succeeded at 19:18:36. The Deck connected at 19:18:53; the
probes showed the joined Bend controller, 222 channels and populated-world
AI proxies. At 19:19:47, host `net-possess` spawned
`BendDefaultPlayerPawn_C_1` and assigned it to
`BendDefaultPlayerController_C_1`. The Deck received it as
`BendDefaultPlayerPawn_C_2` (local object suffixes differ between PCs).
The host was still responsive at 19:21:03 and the guest at 19:21:23, over
90 seconds after possession. Both controllers reported `StateName=Playing`;
the host connection's ViewTarget was the new pawn. This removes the earlier
host-side possession blocker for the matching native pair in this setup.

**Guest control did not pass.** At 19:21:45, Deck `net-takeover`
acknowledged `SetPlayer`, `ClientRestart`, and the view-target call. A probe
was still acknowledged at 19:21:54, but the Deck crashed before any camera
or movement verification. Its dump
`unreal-v0-2026.10.23-19.16.08.dmp` was modified at 19:22:02 and records
`0xc0000005` at `DaysGone.exe+0x264ee02`, reading address `0x350`.
SHA-256:
`dfa13f2fb5ee36e942a59c447b437c95ec95001af022920861eb5be858057f68`.
The Deck executable matches the host PC's recorded executable hash.

The guest's final probe still showed both replicated Bend pawns as
`Role=1` (simulated proxies), while the remote controller was `Role=2`
and its `PlayerState` was null. These are additional initialization/
ownership concerns, not proof that guest inputs reach the host. The host
remained running after the guest crash. No movement, combat, or stable
guest camera result was established.

**The guest crash is now localized to navigation.** The dump and
disassembly give the path:

- Door initialization at `+0x436f40` contains explicit
  `ABendDoor::...` delegate strings. It reaches the state-change path at
  `+0x440d0c`, then `+0x43f0b0`.
- At `+0x43f168`, the code obtains the class whose registration names
  `UNavArea_ClosedDoor`, then calls `+0x2668380` through the door's link
  component.
- That function checks its world, loads `[world+0x480]` at `+0x26683ca`,
  and tail-calls `+0x264edb0` without checking the loaded pointer.
  Reflection identifies `World.NavigationSystem` at `0x480`.
- The helper derives container pointers from its null argument (`R9=0x328`,
  `R11=0x338`) and faults reading `[R11+0x18]` at `+0x264ee02`.

Thus a door navigation-area update assumes a navigation system exists on
the client. The crash occurs after takeover exposes this path; the evidence
does not establish that the takeover call itself directly causes the null
system. The reflection dump also exposes the config property
`NavigationSystem.bAllowClientSideNavigation`, but its runtime value and
whether enabling it preserves/creates the required system were not tested.

**Cleanup:** the Deck reporter was dismissed with **Don't Report** (no report
submitted). Restored both original INIs, including their UDP settings; hashes
verified. Saves were not edited. No plugin code was deployed during Run C.

### Run D: instrumented native-pair retest (2026-10-23)

`ProbeNetwork` in `src/coop/research.cpp` now records, for each live world,
its `NavigationSystem` pointer and, when present, the subsystem class,
`bAllowClientSideNavigation`, and `MainNavData`. Each player-controller
record also includes `Player`, `MyBendPawn`, pawn role/remote role, owner,
controller, PlayerState, and `RideVehicleComponent`. This should show when
the client world or autonomous ownership is absent across connect,
possession, and takeover. The diagnostic build (`TheysGone.asi` SHA-256
`c87dae666fcc51682022ad0adfdfa3155416e81de69660c815f63e5acd023ed8`)
was deployed for this approved run. Both machines were backed up outside
the repo (`20261023T180214Z-diag-pre`). Their original
UDP transport was temporarily set to `menu` to isolate engine replication;
the host used an empty `ControllerClass`, native Bend pawn classes, and
`SpectatorJoin=1`.

**The guest NavigationSystem disappears during `net-connect`.** Before
connecting, both main `ORWorld` instances had a live `BendNavigationSystem`,
`MainNavData=RecastNavMesh-Default`, and
`bAllowClientSideNavigation=false`. After `net-connect`, the host retained
its system but the Deck's main world reported `NavigationSystem=null`.
Subsequent Deck probes after host possession and guest takeover still
reported null. This pinpoints the loss to the client join/map-transition
path, rather than a system that was absent at process startup. The runtime
value of `bAllowClientSideNavigation` was false on both before the join;
changing it was not part of this run.

**Native pawn replication succeeds, but the guest PlayerState references are
unset.** Host `net-possess` spawned and possessed
`BendDefaultPlayerPawn_C_1`; the Deck received its local
`BendDefaultPlayerPawn_C_2`. On the host, the joined controller and pawn
had `PlayerState_1`. On the Deck, the replicated controller's
`PlayerState` and the pawn's `PlayerState` remained null before and after
takeover. The Deck did have the replicated pawn as `Pawn`/`MyBendPawn`,
with its `RideVehicleComponent`.

Offline reinspection of the saved Deck probe clarifies that the PlayerState
actors themselves did arrive: it reports `PROXY 2 PlayerState role=1`.
Therefore, this is an unresolved controller/pawn-to-PlayerState association,
not evidence that the PlayerState actors were absent. The saved `PawnRole`
and `PawnRemoteRole` fields were printed as `<stale>` because the probe read
these byte properties as object pointers; those two Run D values are invalid.
The follow-up diagnostic build corrected the byte reads, listed each
PlayerState identity and the GameState `PlayerArray`, and logged the world
plus `WorldSettings.bEnableNavigationSystem` immediately before and after
`MovePendingLevel`. It also used the existing `trace-on`/`trace-off` commands
to check whether `OnRep_PlayerState` ran during join.

At 20:09:34, `net-takeover` acknowledged switching the Deck's local player
to the replicated controller and setting the view target. The Deck probe
at 20:09:47 still showed `NavigationSystem=null`; it crashed at
`DaysGone.exe+0x264ee02` at 20:09:52, matching the previously analyzed door
navigation-area update and null dereference (`R9=0x328`, `R11=0x338`).
No camera or movement verification passed. The Deck dump is
`unreal-v0-2026.10.23-20.05.02.dmp`, SHA-256
`9da91af90b3765b7be5ec436f21023c4aedd40029d92ef34b27711770c6967f6`.

The host PC remained responsive through the guest failure, then produced a
separate dump at 20:10:23 with an access violation at
`DaysGone.exe+0x1abfd5d`; its stack includes plugin frames. That host-side
failure has not been localized and should not be conflated with the Deck's
navigation fault. Its dump is SHA-256
`c6c24b7a5cfa2d4b0b087a404d7932358567b4011359b89fa8e9c2c7f4702b58`.
Both crash reporters were dismissed with **Don't Report**; no report was
submitted.

Both games were stopped. Restored both original INIs and `0.3.0-dev` ASIs;
both ASIs again hash to
`6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51`. Saves were
not edited. Dumps, logs and probe files are kept outside the repo.

## Run D follow-up: transition and PlayerState diagnostics (2026-10-23)

This approved diagnostic-only run used the matching Bend controller and pawn
classes, `Transport=menu`, and the updated research ASI
(SHA-256 `a7bcdfb80c0ea0dee9bf51516f811ecf95ce635897e5f5eac68c39fc5feac31d`).
Both PCs were backed up outside the repo
(`20261023T183152Z-diag-followup-pre`). The host
listened in its live world, the Deck joined, and no possession or takeover
command was run.

**The navigation loss is an explicit effect of `MovePendingLevel`.** The Deck
log records the same `/Game/Maps/ORWorld/ORWorld` world, persistent level and
`BendWorldSettings` before and after the call. Before it, `World.NetDriver` is
null and `World.NavigationSystem` is `BendNavigationSystem_0`; afterward the
SteamNetDriver is assigned, `World.NavigationSystem` is null, and
`bEnableNavigationSystem` remains true. The transition is bracketed at
20:45:01.765–20:45:02.340. The join continues with `notify-repointed=0`.

Offline disassembly of the saved build identifies the cause more narrowly:
the engine vtable target at RVA `0x2c036f0` tail-jumps to RVA `0x2c57e80`
with the current `UWorld` and a null second argument. The latter helper reads
the world field at offset `0x480`, calls an internal routine on the old
navigation object when it is present, then writes the supplied pointer to
that field. The reflection dump identifies `UWorld.NavigationSystem` at
offset `0x480`; therefore this call explicitly clears the existing system.
This is not just a later observation that the pointer disappeared. The
old-system callback target is at RVA `0x262faf0`; its exact symbol and
semantics, and the reason this join path passes null, are not established.
`WorldSettings` still
has `bEnableNavigationSystem=true`, and the host does not take this client
transition path. Do not paper over the clear by manually assigning a
NavigationSystem or suppressing door updates. Establish the Bend-fork
lifecycle and safe reconstruction path first.

A second call-graph pass supports a world-transition-cleanup interpretation.
The helper at `0x2c57e80` also has a direct caller at `0x2631456`, which
passes a non-null value returned by a preceding call; that function's
identity and trigger are not recovered. The old-system callback at
`0x262faf0` is also called by routines at `0x2c4c490` and `0x2c4ee20`, both
of which read `UWorld+0x480`. `UEngine::LoadMap` at `0x2c013a0` directly calls
`0x2c4c490`. This is consistent with navigation teardown being part of the
engine's normal world-transition cleanup, with a separate path able to
install a non-null system. The experimental `HookedLoadMap`, however, keeps
the already-running world and persistent level while invoking
`MovePendingLevel`; the live post-call probe confirms no replacement is
installed on this path. This same-world/transition-cleanup mismatch is the
best-supported explanation for the guest's null system, but it does not
prove that retaining or manually reinstalling the old object would be safe.
*Superseded by the offline follow-up below: the non-null caller is stock
`CreateNavigationSystem`, and a stock client clears navigation the same way
unless `bAllowClientSideNavigation` is set.*

**The guest PlayerState mismatch is stable and asymmetric.** At both the
34.80-second and 49.15-second Deck driver probes:

| Deck object | Role / identity | Association |
|---|---|---|
| `PlayerState_0` | local, Role 3, PlayerId 256, guest account | In `GameState.PlayerArray`; linked to local controller/pawn |
| `PlayerState_1` | proxy, Role 1, PlayerId 256, host account | In `GameState.PlayerArray` |
| `PlayerState_2` | proxy, Role 1, PlayerId 257, guest account | Not in `GameState.PlayerArray`; not linked to joined controller |
| joined `BendDefaultPlayerController_C_1` | Role 2, SteamNetConnection | `Player=LocalPlayer`, but `PlayerState=null`, `Pawn=null`, `StateName=Spectating` |

The host's joined controller is associated with its `PlayerState_1` for the
guest account (PlayerId 257), while its Pawn remains null because this run did not
possess one. On the Deck, the local controller and its original PlayerState
remain in place while the joined controller is retained by
`HandleClientPlayer`; the joined controller's `PlayerState` was null both
before and after that handler. Reflection marks `Controller.PlayerState` as a
network property, while `GameState.PlayerArray` has no `net` flag. The trace
ran for 60.2 seconds (20:44:42.873 to 20:45:43.050), recording 812 unique
class/function pairs. It recorded one `PlayerState_2.OnRep_Owner`; it did not
record `PlayerState_2.ReceiveBeginPlay` or `OnRep_PlayerState`. It did record
`PlayerState_1` name/UniqueId RepNotifies and `ReceiveBeginPlay`. These are
ProcessEvent-trace observations, not proof that every native replication or
initialization path was observed. The missing `PlayerArray` entry is an
association/lifecycle question, not evidence that the array itself failed
network serialization; the missing `Controller.PlayerState` remains
unexplained despite that property being networked and the matching proxy
actor being present. *Correction (offline follow-up below): the table's
`PlayerArray` column covers only the Deck's own `BP_BendGameState_C_0`, not
the replicated `BP_BendGameState_C_1`. The missing `ReceiveBeginPlay` is a
trace-aggregation artifact. Only the null `Controller.PlayerState` stands.*

The connection remained open through the post-join probes; neither game
crashed. No camera, movement, enemy behavior, mission progression or
interaction synchronization was tested. The games were closed without
running `net-possess`/`net-takeover`; no save restore or edit was performed.
Restored both PCs' original ASIs and INIs; hashes verified:

| Machine | Original ASI SHA-256 | Original INI SHA-256 |
|---|---|---|
| Host PC | `6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51` | `06244831ebaaa517a736449b64e8dfb7be6892983aa2f56faeb4fcbdf275b1e3` |
| Steam Deck | `6512772bdadfd94ff7f54dc6dbf1e171c82746717b73938ca6449d2f1647fb51` | `01c062dca61049d9d3e15c7b3bc6d3662248c8cfec070bef7bd3aa1d3ee1d2a0` |

Evidence (post-join probes from both PCs, the Deck trace and log, plus the
offline executable and reflection dump) is kept outside the repo.

## Offline follow-up: client navigation lifecycle and probe artifacts (2026-10-23)

This pass used only the saved executable, reflection dump and Run D
follow-up evidence. No PC was touched.

**The non-null installer is stock `UNavigationSystem::CreateNavigationSystem`.**
RVA `0x2631456` is a `.pdata` fragment of the function at `0x26313f0`
(fragments `0x26313f0`, `0x2631408`, `0x2631456`). Its body matches the
UE 4.10 reference path; the runtime metadata observed in Run H reports
`4.11.1-0+UE4`:

1. It reads `GEngine->NavigationSystemClass` (`[0x144d493c0]+0x150`;
   reflection: `Engine.NavigationSystemClass @336`) and checks that it is a
   child of `UNavigationSystem`.
2. It tests bit `0x2` of the class default object at `+0x38`. Reflection
   puts `bAutoCreateNavigationData` and `bAllowClientSideNavigation` at
   `@56`; the latter is a config property (`CPF_Config`).
3. If that bit is clear, it calls `GetNetMode` (`0x2c50300`) and returns
   null when the result is `3` (`NM_Client`).
4. It tests `WorldSettings.bEnableNavigationSystem` (`+0x350`, reflection
   `@848`).
5. It runs `NewObject` (`0x1ac6d30`) and installs the result through
   `0x2c57e80`, the same setter `MovePendingLevel` calls with null.

`CreateNavigationSystem` has two callers. `UWorld::InitWorld` (`0x2c51040`,
call at `0x2c51314`) calls it when `bEnableNavigationSystem` is set.
`UNavigationSystem::InitializeForWorld(World, Mode)` (`0x263ed10`) calls it
only when `World+0x480` is null, then either calls the new system's
`OnWorldInitDone(Mode)` (vtable `+0x258`) or, for mode 2 (editor), jumps to
`0x2632240`.

**`UEngine::LoadMap` uses the stock client order.** Inside `0x2c013a0`:

| Call site | Call |
|---|---|
| `0x2c0288b` | `UWorld::InitWorld` (`0x2c51040`); no net driver yet, so navigation is created |
| `0x2c0289e` | `MovePendingLevel` through engine vtable `+0x4c0`, only with a pending net game; clears navigation |
| `0x2c02b0e` | `UWorld::InitializeActorsForPlay` (`0x2c51c40`) |
| `0x2c02b1d` | `InitializeForWorld(world, 1 = GameMode)` |

So a normal client join also clears the system in `MovePendingLevel`. The
later `InitializeForWorld` recreates it only if the class default object
allows client-side navigation. The probes recorded
`BendNavigationSystem.bAllowClientSideNavigation=false` on both PCs, so
**a full native LoadMap join would also leave the guest with a null
`World.NavigationSystem`**. This behavior is directly observed in this
binary and matches the UE 4.10 reference path; it is not a defect of the
same-world join shim. This corrects the interpretation in the previous
section. The real defect is that Bend's door navigation-area
path (`+0x2668380` → `+0x264edb0`) dereferences the system without a null
check, because Days Gone never ran as a client.

The candidate repair stays inside the engine's own lifecycle:

1. Before or during the join, set `bAllowClientSideNavigation` on the
   configured navigation-system class. That class is `BendNavigationSystem`,
   a subclass of `NavigationSystem`.
2. After `MovePendingLevel`, call `InitializeForWorld(world, GameMode)`,
   as `LoadMap` does.

The same setting would be needed in a full thin-client design. It is
untested. Open questions:

- whether `OnWorldInitDone` on an already-running world registers
  `RecastNavMesh-Default` and the navigation octree correctly;
- the cost of client-side navigation on the Deck;
- whether door and other Bend navigation paths then behave.

The research build now has an opt-in switch for this, `[Research]
ClientNavigation=1`. It is read at `net-*` command time and defaults to 0.
When enabled, the LoadMap hook records the pre-join navigation class, sets
its default object's `bAllowClientSideNavigation`, calls `0x263ed10` with
mode 1 after a prologue check, and logs the resulting
`World.NavigationSystem` and `MainNavData`.

**Two Run D PlayerState findings were probe artifacts.**

- The ProcessEvent trace keys entries by (class, function) and keeps only
  the first object seen. `PlayerState.ReceiveBeginPlay`,
  `OnRep_PlayerName` and `OnRep_UniqueId` each had count 2 but were shown
  "on" `PlayerState_1`. Only `PlayerState_1` and `PlayerState_2` arrived
  during the trace, so those counts most likely include `PlayerState_2`.
  "No `PlayerState_2.ReceiveBeginPlay`" is therefore unsupported.
- The Deck has two GameStates: its own authoritative
  `BP_BendGameState_C_0` (Role 3) and the host's replicated
  `BP_BendGameState_C_1`, which received `ReceiveBeginPlay` and its
  RepNotifies. The probe printed `PlayerArray` only for the first one found
  (`_0`). In the UE 4.10 reference behavior, `AGameState::PostInitializeComponents` makes the
  newest GameState `World->GameState`, and later PlayerStates add themselves
  to that one. Whether `PlayerState_2` is in `_1`'s array was never
  observed.
- Every `Owner=<stale>` line was also a probe bug. `Actor.Owner` is a
  `WeakObjectProperty` (`@148`) and the probe read it as a raw pointer.

**What remains real:** the joined controller's `Controller.PlayerState`
(`@872`, flags include `CPF_Net` and `CPF_RepNotify`; native
`OnRep_PlayerState` at `0x13b6450`) stays null on the Deck, and
`OnRep_PlayerState` never fired for any controller class. The controller
channel itself works. On the joined `BendDefaultPlayerController_C_1` the
trace recorded:

- `ClientSetHUD`, `ClientCapBandwidth`, `ClientEnableNetworkVoice`,
  `ClientVoiceHandshakeComplete` and four `ClientReceiveLocalizedMessage`
  calls, one of them carrying `RelatedPlayerState_1=PlayerState_2`;
- the server RPC `ServerShortTimeout`.

The `PlayerState` string is referenced by `AController`'s replication
registration (`0x2820010`: Pawn and PlayerState, added unconditionally),
`APawn`'s (`0x2a54e40`) and reflection-registration code. No Bend override
that disables the property was found. The cause is still open. Likely
candidates are an unresolved object reference that is never remapped, and
something on the hybrid guest overwriting the field.

**Probe and trace changes (local, not deployed):**

- `ObjectProp` resolves `WeakObjectProperty` values through `ResolveWeak`
  and returns `?` for a dead object.
- `WORLD` lines add `GameState=`.
- Every GameState gets `GAMESTATE_OBJECT` and `PLAYERARRAY <state>[i]`
  lines.
- The trace counts `OnRep_*`, `ReceiveBeginPlay` and `ClientRestart` per
  object.

`make build` produced ASI SHA-256
`acf8e12fa4ac84d81bfd7b0954c08aa85d8a82dd9a71218bf6aceeb9355d9402`.
`make test` and `git diff --check` passed.

## Run E: ClientNavigation join-only run (2026-10-23)

**Setup.** The user approved the run. Both PCs were backed up outside the
repo (`20261023T19460{2,3}Z-clientnav-pre`: ASI, INI, game `Saved`, Proton
`Saved`), and both received ASI `acf8e12f…`.

- Both INIs: `Transport=menu`.
- Host: `ControllerClass=` and `PawnClass=` empty (matching Bend pair),
  `SpectatorJoin=1`.
- Deck: `ClientNavigation=1` added above the existing `ConnectUrl`.

Both games continued the existing save into `ORWorld`.

Sequence:

1. Deck `net-probe` and host `net-probe` (pre-join).
2. Deck `trace-on`, host `net-listen`, Deck `net-connect`.
3. Post-join probes on both.
4. A late Deck probe about three minutes after the join.
5. `trace-off` (191.6 s, 10,923 unique entries).
6. Deck `dump-objects`.

No `net-possess` or `net-takeover` was run.

**Deck join log:**

```
21:54:07.516 LoadMap before MovePendingLevel: navigation=BendNavigationSystem_0 bEnableNavigationSystem=true
21:54:08.099 LoadMap after MovePendingLevel: navigation=null bEnableNavigationSystem=true
21:54:08.100 client navigation: BendNavigationSystem.bAllowClientSideNavigation set to true; running InitializeForWorld(GameMode)
21:54:08.101 client navigation: World.NavigationSystem=BendNavigationSystem_1 class=BendNavigationSystem MainNavData=null
21:54:09.536 HandleClientPlayer before: PC=BendDefaultPlayerController_C_1 Player=null PlayerState=null Pawn=null
21:54:09.538 HandleClientPlayer after: ... Player=LocalPlayer_0 PlayerState=null Pawn=null
```

**Join-only results:**

| Question | Result |
|---|---|
| 1. Navigation after join | `World.NavigationSystem=BendNavigationSystem_1` with `bAllowClientSideNavigation=true` and `MainNavData=null`, still null in the late probe. The Deck ran stably for over three minutes and both games closed without dumps. The census still shows 2 `RecastNavMesh`, 16 `RecastNavMeshDataChunk` and 5 `AbstractNavData` objects, so the nav mesh exists but is not registered with the new system |
| 2. Active GameState and PlayerArray | `World.GameState` is the replicated `BP_BendGameState_C_1` (Role 1). Its `PlayerArray` holds `PlayerState_0`, `PlayerState_1` and `PlayerState_2`. The Deck's own `BP_BendGameState_C_0` (Role 3) holds only `_0` and `_1`. "Absent from PlayerArray" is confirmed as a probe artifact |
| 3. PlayerState linkage | `PlayerState_2` (PlayerId 257, guest account, Role 1) has `Owner=BendDefaultPlayerController_C_1`. Its per-object trace shows `ReceiveBeginPlay`, `OnRep_Owner`, `OnRep_PlayerName` and `OnRep_UniqueId`. The joined controller's `PlayerState` stays null in every probe, and no object received `OnRep_PlayerState`, `OnRep_Pawn` or `ClientRestart`. On the host the same controller has `PlayerState=PlayerState_1` (PlayerId 257) |

`PlayerState_1` (the host persona) reports `Owner=<stale>` because the host's
controller is not replicated to the guest (weak pointer; see the `Actor.Owner`
note in the offline follow-up above).

The trace does capture native RepNotifies: 64
`StateMachine_Animal_C.OnRep_AttachmentReplication` calls, plus GameState
notifies such as `OnRep_MatchState`. So the missing `OnRep_PlayerState` is
not a tracing gap.

**Door crash path with a live navigation system.**
`0x2668380` is a custom nav-link area update: it stores the new area class,
gets the world, then calls `0x264edb0(World.NavigationSystem, link+0x100)`.
`0x264edb0` is the stock `UNavigationSystem::UpdateCustomLink` loop:

- It iterates the TMap at `navsys+0x328` (`AgentToNavDataMap`, 0x38-byte
  pairs, value at `+0x28`).
- For each entry it calls the nav data's `UpdateCustomLink` (vtable
  `+0x790`).

The old fault at `+0x264ee02` was the read of the map's element count from
a null system. With a live system and an empty map, the loop does nothing.
`ClientNavigation=1` therefore removes the takeover crash path even though
`MainNavData` is not registered. Client-side pathfinding stays unavailable.
That is acceptable for a host-authoritative thin client, but any guest UI
that queries the nav mesh (for example a route display) will get no data.

**Replication registration.** `L"PlayerState"` has six references. Three
are UHT property constructors. `0x2820010` is `AController`'s replication
registration. `0x2a54e40` is `APawn::GetLifetimeReplicatedProps`: it calls
the `AActor` super (`0x2639600`), then appends `FLifetimeProperty` entries
with no active-override call. No `DOREPLIFETIME_ACTIVE_OVERRIDE` for
`PlayerState` was found, so the host sends the property. The gap is on the
client: the reference is either never mapped, or mapped and then cleared.
The trace order is consistent with the first case. The controller channel
opens and `HandleClientPlayer` runs before `PlayerState_2` exists, so the
controller's first bunch would carry a reference the client cannot resolve
yet. The binary has no surviving unmapped-reference log strings to confirm
this.

**Cleanup.** Both games closed without crash dumps. Restored both PCs from
the fresh backups; hashes verified (ASI `6512772b…`, INIs host `06244831…`
and Deck `01c062dc…`). Evidence (probes, trace, log, object census,
screenshots) is kept outside the repo.

**New instrumentation (local, not deployed).** While a trace runs:

- The controller passed to `HandleClientPlayer` is watched. Every change of
  its `PlayerState` or `Pawn` is logged as
  `research: watch +<s> <PC>.PlayerState old -> new`.
- The first `OnRep_*`, `ReceiveBeginPlay` or `ClientRestart` on each
  PlayerState or Controller is logged with its trace offset, to give the
  arrival order.

`make build` produced ASI SHA-256
`3b7f0629af8f9d9658b15f277e88e91f1706518a58cbc1459dd6bfaea640a479`.
`make test` (67 Python tests) and `git diff --check` passed.

## Run F: first takeover with ClientNavigation (2026-10-23)

> **Correction (Run G):** both Run F blockers below were misread. The
> trace counts per class and function, not per object, so the "no tick"
> reading was wrong: `BendDefaultPlayerController_C.ReceiveTick` and the
> `InpAxisEvt_*` events ran 2× per frame, which means the joined controller
> ticks too. The SimulatedProxy role came from Bend's empty
> `GetLifetimeReplicatedProps` on character classes, so pawns replicated
> nothing after spawning. See "Run G" below for the real causes and fixes.

**Setup.**

- ASI `3b7f0629…` on both PCs, deployed with `clientnav-deploy.sh`. Backups:
  host `20261023T202031Z-clientnav-pre`, Deck
  `20261023T202032Z-clientnav-pre`.
- Both INIs use `Transport=menu`.
- Host: `ControllerClass=` and `PawnClass=` are empty (Bend's own classes),
  with `SpectatorJoin=1`.
- Deck: `ClientNavigation=1` and `ConnectUrl=steam.<host SteamID>`.
- Both games were launched through the Steam pipe and loaded into gameplay.

**Timeline (local time).**

| Time | Action | Result |
|---|---|---|
| 22:26:30 | pre-probes | both in gameplay |
| 22:26:40 | Deck `trace-on` | |
| 22:26:42 | host `net-listen` | listening |
| 22:26:58 | Deck `net-connect` | same as Run E: `BendNavigationSystem_1` with `MainNavData=null`; `PlayerState_2` OnReps fired; `HandleClientPlayer` ran |
| 22:28:37 | host `net-possess` | spawned `BendDefaultPlayerPawn_C_1`, possessed by `BendPlayerController_C_1` |
| +117.5 s trace | Deck `ClientRestart` on `_C_1` | watcher: `_C_1.Pawn null -> BendDefaultPlayerPawn_C_2`; `PlayerState` unchanged (null) |
| 22:29:55 | Deck `net-takeover` | `SetPlayer`, `ClientRestart` and view target done, **no crash** |
| 22:53:49 | Deck re-takeover (after a baseline check) | view target on the guest Deacon `_C_2`, HUD visible, **no camera or movement response** |

**Result 1: the door-path crash is gone.** With `ClientNavigation=1`, both
PCs stayed up for over 30 minutes through possession, takeover, a revert to
the Deck's own controller and a second takeover. No crash dump was written
on either PC. This confirms the Run D root cause (null
`World.NavigationSystem` on the client) and the fix.

**Result 2: the taken-over controller processes no input.**

- Baseline: after a second `net-takeover` returned the Deck to its own
  controller `_C_0`, mouse and W moved the Deck's own Deacon. Remote input
  delivery works.
- After re-takeover, mouse, W and both gamepad sticks moved neither the
  camera nor the pawn.
- Trace (`rf-deck-trace.txt`, 1083 s; `rf-deck-trace2.txt`, 124 s after
  re-takeover):
  - `_C_1` got `ReceiveBeginPlay`, `ClientSetHUD`, `ClientRestart` ×2,
    `ClientSetViewTarget`, `OnPawnSet`, `ServerAcknowledgePossession`,
    `ServerCheckClientPossessionReliable` and `ServerVerifyViewTarget`.
    The RPC path in both directions works.
  - `_C_1` has **zero `ReceiveTick` and zero `InpAxisEvt`**. `_C_0` keeps
    ticking and evaluating input axes every frame. So the actor tick of the
    joined controller never runs, which means `PlayerTick` and the input
    stack never run either. Input keeps going to `_C_0`.
  - The replicated pawns (`_C_1`, the host's Deacon proxy, and `_C_2`, the
    guest Deacon) also got `ReceiveBeginPlay` but never `ReceiveTick`.
    Their components do tick: `_C_1`'s `VehicleAimAssistTargeter` 2264
    times, and `_C_2`'s CharacterMovement fired `OnLanded` and
    `MovementModeChanged`.
  - The GameState's `OnRep_ReplicatedWorldTimeSeconds` fires about every
    5 s, so property updates on existing actors keep flowing.

**Result 3: the guest pawn arrives as a simulated proxy.**

| Side | Object | Role / RemoteRole | Owner / links |
|---|---|---|---|
| Host | pawn `_C_1` | Authority / AutonomousProxy (2) | Owner `BendPlayerController_C_1`; controller has `PlayerState_1`; connection ViewTarget is this pawn |
| Deck | controller `_C_1` | AutonomousProxy (2) | `Player=LocalPlayer`, `Pawn=_C_2`, `MyBendPawn=_C_2`, `PlayerState=null` |
| Deck | pawn `_C_2` | **SimulatedProxy (1)** / Authority (3) | `PlayerState=null` |

The host marks the pawn autonomous, but the Deck holds it as simulated. In
the UE 4.10 reference implementation, the actor channel sends `Role` as
`ROLE_SimulatedProxy` when the connection is not the net owner (`bNetOwner`),
and swaps the roles on receive. So the host most likely computed
`bNetOwner=false` for this pawn,
for example because `GetNetConnection` or Bend's owner chain did not resolve
to the guest connection at replication time. Even if the actor ticked, a
simulated proxy's CharacterMovement would not send `ServerMove`. This is
the second blocker for thin-client movement. The cause is still unknown.

**Result 4: `Controller.PlayerState` is still null.** The watcher saw no
`PlayerState` transition for `_C_1` during the whole run, and
`OnRep_PlayerState` never fired. The pawn's `PlayerState` is null as well.

**Gotcha: Steam Deck focus and captures.** The first screenshots after
takeover showed other game art. This was the SteamOS idle screensaver with the
Steam overlay focused (`GAMESCOPE_FOCUSED_APP=769`), not a game fault. Gamepad
B (east) restored focus to app 1259420. Before trusting an input test or a
capture, check `DISPLAY=:0 xprop -root | grep FOCUSED_APP` is 1259420 and keep
sending input so the screensaver does not return. Desktop or Gamescope
captures can show another application; use game-owned logs and probes as the
evidence. (This lesson applies to every later Deck entry.)

**Probe note.** `Owner=<stale>` lines in this run are not evidence; see the
`Actor.Owner` weak-pointer note in the offline follow-up and Run G (G7).

**Cleanup.** Both games closed on the first Alt+F4. Restored both PCs from the
`-clientnav-pre` backups; hashes verified. No crash dump was newer than the
backup. Evidence (screenshots, both traces, probes and logs) is kept outside
the repo.

**Conclusion.** The engine path now survives a full guest takeover. A thin
client still has two concrete blockers, both on the guest side of the
possession handoff:

1. Actors created by the net driver (the joined controller and replicated
   pawns) never run their actor tick on the Deck. Without it there is no
   `PlayerTick`, no input processing and no client movement prediction.
2. The guest pawn is a simulated proxy on the Deck instead of autonomous,
   so CharacterMovement would not send moves even when ticking.

## Run G: thin-client movement and look (G1–G21, 2026-10-23/24)

Host PC and Steam Deck guest, both in gameplay, user away with standing
approval. Every run used the `-clientnav-pre` backups; afterwards both PCs
were restored and hashes verified (ASI `6512772b`, INIs `06244831` and
`01c062dc`). Evidence is kept outside the repo.

**Result: a guest can drive a host-owned Deacon through the engine's own
replication.** Walking and turning work with mouse and keyboard. The host
sees the guest's position exactly. The host survives the guest quitting.
The final pipeline:

1. Both: `[Research] PawnReplication=1`. Host: `ClientAuthoritativePosition=1`.
   Guest: `ClientNavigation=1`, `ClientPossess=1`.
2. Host `net-listen`, guest `net-connect`, host `net-possess`, guest
   `net-takeover`.

### Causes found and fixes, in order

| # | Symptom | Cause (offline RE) | Fix |
|---|---|---|---|
| G1 | Guest pawn is SimulatedProxy on the Deck, W moves the Deck's own Deacon | Host-side ownership is correct (`bNetOwner` code in `UActorChannel::ReplicateActor` `0x2831ee0` is stock). Forcing Role=2 on the Deck (`net-auto`) starts the full prediction loop: about 9.5k `ServerMove`, `ServerUpdateCamera` and `ClientAckGoodMove`. The host applies the moves | led to G6/G7 |
| G2–G4 | After takeover keys and mouse do reach the taken-over `_C_1`, but the pawn does not move; `ControlInputVector` accumulates | Bend's CMC consumes input only when `APawn::IsPlayerControlled` (`0x2a57490`) is true, which needs `PlayerState`. The net pawn's `PlayerState` was null | `WalkConsume` (diagnostic only) made it walk on the client |
| G6 | Deck crash in `CancelCurrentPlayerNavigation` (`exe+0x25b199`) | `PC+0x2078` (player navigation object) is created only in `ABendPlayerController::Possess` (`0x799ea0`, vtable `+0x700`), which a replicated client PC never runs | `ClientPossess=1`: run Bend `Possess` on the client during takeover |
| G7 | No pawn `OnRep_*` ever fires, pawn `PlayerState`, `Controller` and `Owner` null | **Bend character classes override `GetLifetimeReplicatedProps` (vtable `+0x198`) with an empty function (`0x1b2340`).** Pawns replicate nothing after spawning. (Bend also made `Actor.Owner` a weak property; `ownerWeak=00000000ffffffff` is null, not stale) | `PawnReplication=1`: restore stock `ACharacter` `0x275b770` on 10 Bend character vtables. The guest pawn then arrives natively as AutonomousProxy with Controller and PlayerState, and walks on the client without forcing |
| G7–G8 | Host's copy of the guest stays at spawn; client is corrected back | Bend moves by animation root motion (`RootMotionFromEverything`), which the server does not reproduce for a remote pawn. `ClientAuthorativePosition` alone is not enough: `ServerMoveHandleClientError` (`0x27a9be0`) only trusts the client when `ServerCheckClientError` (`0x27a97c0`) passes the `MAXPOSITIONERRORSQUARED` check (GNM `@896`, default 3.0) | `ClientAuthoritativePosition=1` sets GNM `+0x390` and raises `MAXPOSITIONERRORSQUARED` to 1e12 |
| G9 | **Movement sync works**: real W on the Deck walks the guest, host copy matches exactly (-28486 → -25554). But the guest always walks +X and the camera does not turn | see G10–G21 | |
| G10–G11 | `_C_1` gets MouseX, but the look value lands on the Deck's old pawn `_C_0` | Pawn look handlers (`0x77c640`, `0x77c6f0`) run from input bindings in `ProcessInputStack` | |
| G12–G14 | Rebuilding `_C_1`'s stack has no effect | Engine `ProcessPlayerInput` (`0x2aa84e0`) uses one **static** stack (`0x4d36680`) shared by all PCs, rebuilt when the PC's dirty byte `+0x5d8` is set. Both local PCs process input every frame, and `_C_0` rebuilt the stack after `_C_1` | |
| G15 | | | Hook Bend `ProcessPlayerInput` (PC vtable `+0xcc0`, `0x79b1c0`) and skip the own PC during a takeover; hook BuildInputStack (`+0xcc8`) to drop other pawns' components |
| G16 | Map, pause, mission and cheat menus missing from the stack | Bend pushes Blueprint input components on the own PC's `CurrentInputStack` (`+0x5c8`/`+0x5d0`). Elements are pointers to a handle whose first qword is `component+0x30` | Adopt all 6 into the taken-over stack (via FWeakObjectPtr constructor `0x1aceb20`) |
| G17–G20 | Guest turns 0.9° per 800 px, host 19.9° | Look sums, input scales, AddYaw and RotationInput sums and camera manager setup are identical. Only the camera's `AddRotationInput` (camera vtable `+0x248`) differs: -0.015 vs -0.348 | |
| G21 | | Bend `UpdateRotation` (`0x7a5f90`) takes the mouse path `0x45d610` (RotationInput × 0.008 × sensitivity → camera `+0x248`) only if gate `0x5b6040` sees look input on **GetPlayerCharacter(0)** (`0x5ad4b0`, the first entry of `World+0x560` PlayerControllerList, pawn `+0x2a78`/`+0x2a7c`). Otherwise it takes the slow camera manager path (vtable `+0x740`). Player 0 was still `_C_0` | `PromoteController`: move the taken-over PC to index 0 of the world's PlayerControllerList (undo restores the own PC). The guest then turns 20.0° per 800 px, walks in the camera direction and the minimap rotates |

### Other observations

- **Host survives the guest leaving.** After the Deck game was closed, the
  host kept running more than 2 minutes, and `net-diag` showed the guest PC
  and pawn cleaned up. The G6 host crash (`exe+0x1abfd5d`, Blueprint VM)
  did not recur once the guest pawn replicated properly.
- **Final roles.** Host: guest pawn Role=3, RemoteRole=2, Controller=`_C_1`
  with `SteamNetConnection_0`. Deck: `_C_2` Role=2 under `_C_1`, which holds
  `LocalPlayer_0`. The Deck's old controller `_C_0` and Deacon stay alive
  but idle.
- **Gamepad does not work for the guest.** The virtual pad (ydotool and
  game-remote) never produces UE `InputKey`/`InputAxis` events on either PC,
  and after the takeover sticks move neither the camera nor the pawn (G21,
  G21 screenshots). Bend most likely reads pads through Steam
  Input (`BendInputManager`, `SteamInputTable`,
  `WasLastInputKeyFromSteamInput`) and routes them to player 0's pawn or
  the own controller. This needs its own investigation.
- **Player 0 dependency.** Bend's camera gate, HUD, missions and many
  Blueprints use `GetPlayerController(0)` or `GetPlayerCharacter(0)`. The
  promotion fixed rotation, but its other effects are not checked yet:
  which pawn the HUD and minimap show, Blueprint actors now resolving
  `_C_1`, and the menus.

### What this means for native co-op

Thin-client movement and look work with five small engine-level patches in
`src/coop/research.cpp`; this is not a full co-op game. Open items for the
native path are summarized in [REPLICATION-HANDOFF.md](REPLICATION-HANDOFF.md).

## Run H: AI spawn probe and host crash (2026-10-24)

**Purpose.** Check whether a host-spawned AI actor and its changing
properties reach the guest over the engine driver, after Run G restored
native pawn replication.

**Setup.**

- Test ASI SHA-256 on both PCs:
  `48664ec6c3e552d92145894e98d46d2a1d23112870ff4d956a4f6703f488e67c`.
- Host settings: `Transport=menu`, `DebugTools=1`, empty
  `ControllerClass` and `PawnClass`, `SpectatorJoin=1`,
  `PawnReplication=1`, `ClientAuthoritativePosition=1`.
- Guest settings: `Transport=menu`, `DebugTools=1`, `ClientNavigation=1`,
  `ClientPossess=1`, `PawnReplication=1`,
  `ConnectUrl=steam.<host SteamID>`.
- Fresh backups were made before deployment:
  host `20261024T043724Z-clientnav-pre`, Deck
  `20261024T043725Z-clientnav-pre`.
- Both games loaded their existing worlds. `begin` succeeded on both and
  blocked saving. The host started `net-listen`; the guest joined with
  `net-connect`.

**Timeline (local time).**

| Time | Action | Result |
|---|---|---|
| 06:43:43 | Host `begin` | Saving blocked; previous state was unblocked |
| 06:45:27 | Guest `begin` | Saving blocked |
| 06:45:29 | Host `net-listen` | `SteamNetDriver` listen succeeded |
| 06:45:35 | Guest `net-connect` | Connection established; guest navigation recreated |
| 06:46:03 | Host `spawn-single` | Spawned `SwarmerPawn_C_30` with a `SwarmerController_C_30` |
| 06:46:06 | Host `status` | Test swarmer health 200 → 160, moved 505.6 cm; Deacon health 121.875 |
| 06:46:12 | Host and guest `net-probe` | Host had 31 replicated `SwarmerPawn_C`; guest reported 30 proxy `SwarmerPawn_C` actors and 222 open channels |
| 06:46:15 | Host debug session ended itself | Owned test actor cleaned up; saving state restored |
| 06:46:18 | Guest log | First `ServerMove` on `BendDefaultPlayerPawn_C_2` |
| 06:46:22 | Host | Access violation; game exited to the crash reporter |

**What this establishes.** The host spawned and simulated a real swarmer:
its health changed and its location advanced. The guest's aggregate proxy
count is consistent with swarmer replication, but `net-probe` groups
objects by class; it did not identify `SwarmerPawn_C_30` on the guest or
record that actor's health/location transitions. The test therefore does
**not** yet prove the spawned actor's AI state or damage replicated. The
guest screenshot showed the host and guest Deacons, but that does not
identify the test enemy.

**Host crash evidence.** The saved
host dump reports `0xc0000005` at
`DaysGone.exe+0x359dc9`, an invalid read from address `0x20d0`. Disassembly
shows the faulting routine iterating a 16-byte delegate array. Reflection
identifies the caller at `0x12e5a60` as
`ABendAmbientGenerator::OnPlayerRespawn(PlayerController)`; it calls the
delegate helper at `0x591930`, which references
`&ABendAmbientGenerator::OnPlayerTeleported`. The helper follows the
ambient generator's cached controller at `+0xcf0`, then reads
`BendPlayerController.MyBendPawn` at `+0x8d8` and forms a delegate address
at `+0x20d0`. The `MyBendPawn` pointer was null, so the helper passed the
invalid address `0x20d0` to the delegate-array routine.

This resolves the immediate null to the same missing Bend-specific pawn
cache identified in Run B. The post-spawn host probe shows the local
controller still had its Bend pawn, while the joined controller was
`StateName=Spectating` with both `Pawn=null` and `MyBendPawn=null`. The
guest-side probe likewise showed an unpossessed controller. Separately, the
host's Deacon health fell from 121.875 to 56.25 after the swarmer spawned.
The debug session auto-ended shortly afterward; the plugin reported
`local pawn: none` 2.5 seconds later, and the host crashed about four seconds
after that.

The call path therefore matches a missing Bend-pawn cache during a
respawn/possession transition, but there are two plausible null-controller
states in this run: the unpossessed guest controller and the host controller
after its pawn disappeared. The timing is consistent with the swarmer
damaging and possibly killing the host, but does not prove that it caused the
crash. The test did not isolate guest join, enemy damage, and player
respawn.

The host crash reporter was dismissed without submitting a report. The
dump, host/guest logs and network probes are kept outside the repo. No Deck
dump was created.

**Engine-version correction.** The host dump's runtime metadata says
`UE4 BendGame` and `4.11.1-0+UE4`. Earlier handoff and project documentation
called the game UE 4.10.1 based on source-pattern comparisons. Treat those
UE 4.10 references as behavioral analogies, not the exact engine version;
all offsets and conclusions remain specific to executable build 19221447.

**Cleanup.** Restored original ASIs and INIs on both PCs; hashes verified.
The host debug session ended on its own after its pawn changed, cleaned its
test actor and restored the save-block state; the guest was closed while its
save block was still active.

## Run I: join-only and protected AI replication (2026-10-24)

**Purpose.** Separate the unpossessed guest controller from the Run H crash,
then test one host-spawned AI with a valid Bend pawn and host damage
protection.

**Setup.**

- Test ASI SHA-256 on both PCs:
  `48664ec6c3e552d92145894e98d46d2a1d23112870ff4d956a4f6703f488e67c`.
- Host: `Transport=menu`, `DebugTools=1`, `HostSave=1`,
  `PawnReplication=1`, empty `ControllerClass` and `PawnClass`,
  `SpectatorJoin=1`, `ClientAuthoritativePosition=1`.
- Deck: `Transport=menu`, `DebugTools=1`, `HostSave=1`,
  `PawnReplication=1`, `ClientNavigation=1`, `ClientPossess=1`,
  `ConnectUrl=steam.<host SteamID>`.
- The host and Deck original INI/ASI files and save folders were backed up
  before deployment. `begin` succeeded on the host but failed on the Deck
  because its gameplay guard did not find a settled local pawn; therefore
  only the host's save block was active.

**Timeline (local time).**

| Time | Action | Result |
|---|---|---|
| 07:11:11 | Host `begin` | Save block active; previous state was unblocked |
| 07:11:17 | Host `net-listen` | SteamNetDriver listen succeeded |
| 07:13:24 | Deck `begin` | Rejected by the local gameplay-pawn guard |
| 07:14:43 | Deck `net-connect` | Connected without reloading the map |
| 07:14:50 | `HandleClientPlayer` | Local Deck player kept its own Bend controller; joined controller remained unpossessed |
| 07:17:17 | Host `net-possess` | Spawned and possessed `BendDefaultPlayerPawn_C_1`; host `Pawn` and `MyBendPawn` became valid |
| 07:18:53 | Host `status` | Debug session active; Deacon health 121.875 |
| 07:18:59 | Host `god-on` | `bCanBeDamaged=0`, measured mask `0x02` |
| 07:19:07 | Host `probe-player` | Native 5-point damage probe left health unchanged at 121.875 |
| 07:19:44 | Host `spawn-single` | Spawned `SwarmerPawn_C_30`, health 200 |
| 07:19:47 | Host status and both probes | Host swarmer health 160, moved 557.2 cm; host/guest connection remained open |
| 07:20:51 | Second host status and both probes | Host health remained 121.875; swarmer moved 724.7 cm total; connection remained open |
| 07:21:16 | Host `end` | Owned test actor destroyed; original damage and save-block state restored |

**Controller and connection result.** The joined host controller remained
unpossessed for about 2 minutes 27 seconds after the Deck joined, without an
AI spawn or crash. After `net-possess`, the host probe showed its controller
in `Playing` with `Pawn` and `MyBendPawn` set. On the Deck, the joined local
controller was also `Playing`; its pawn was an `AutonomousProxy` with
`MyBendPawn` set. Its controller `PlayerState` remained null, although the
pawn referenced the host's `PlayerState_1`. The Steam connection stayed open
through more than six minutes of join, possession, AI spawn, and cleanup.

**AI replication result.** The immediate pre-spawn baseline was 30 host
`SwarmerPawn_C` actors and 15 guest simulated-proxy (`Role=1`) swarmers.
After exactly one isolated host spawn, the host count became 31 and the
guest proxy count became 16; the guest's total replicated class count also
increased by one. The connection's open channel count changed from 73 to 74.
After host cleanup destroyed the owned test actor, host and guest counts
returned to 30 and 15, and open channels returned to 73. This controlled
one-for-one increase and decrease is strong evidence that the spawned host
actor and its destruction reached the guest. The host measured the actor
moving and taking damage, but the current probe aggregates by class. It does
not identify the exact guest-side actor or record its health/location, so
enemy property replication and AI behavior on the guest are **not yet
proven**.

**Crash isolation.** No crash occurred during the join-only period or the
protected AI test; host health remained 121.875. No new dump was created
(the newest host dump remains the Run H dump at 06:46:22; the Deck has no
dump from this run). This makes an unpossessed remote controller alone less
likely to explain Run H. The fact that Run I stayed stable after assigning
`MyBendPawn` and enabling verified protection is consistent with a host
death/respawn transition having contributed to Run H, but it does not prove
that diagnosis.

**Cleanup.** Both games were closed. Restored the exact pre-test save
archives (the host had three changed saves, the Deck two), ASIs
(`6512772b…7fb51`) and INIs; hashes verified.

## Network RPC surface census (offline, 2026-10-23)

Counted from `TheysGone-reflection.txt` (FUNC_Net = 0x40, FUNC_NetServer = 0x200000):

| Package | Functions | Net RPCs | Server RPCs |
|---|---|---|---|
| Engine/other | 3828 | 132 | 50 |
| `/Script/BendGame` | 8182 | 11 | 10 |
| `/Game` Blueprints | 14513 | 0 | 0 |

The 11 BendGame RPCs are listed under "Bend's gameplay is almost entirely single-player code" above; 10 are server RPCs. None of the 14,513 Blueprint functions (missions, interactions, UI, gameplay scripts) are RPCs. This is leftover early-development multiplayer scaffolding (movement, bike, hitscan, weapon equip), not a networked game. With a thin-client guest, almost every guest action other than moving, riding and shooting has no path to the host. The mod would have to add its own guest-to-host channel for interactions, looting, crafting, mission triggers, dialogue and menus, and its own host-to-guest sync for anything not carried by replicated properties.

## Run J: actor-specific movement and health replication (2026-10-24)

**Purpose.** Extend Run I's aggregate swarmer count test with a per-actor
identity, transform, and health comparison between the host and guest.

**Setup.** Both PCs ran the instrumented ASI
(`3eb22864318c65741e177e4ef429e149c6f4a60f19755a350f626c422f5b2dec`).
The host used `HostSave=1`, `PawnReplication=1`, an empty controller/pawn
class override, and `ClientAuthoritativePosition=1`; the Deck used
`HostSave=1`, `PawnReplication=1`, `ClientNavigation=1`, and
`ClientPossess=1`. The host's debug `begin` succeeded and blocked saving.
The Deck's `begin` was rejected by the living, settled gameplay-pawn guard,
though its game process remained running and later joined the host. No Deck
UI input was sent.

**Timeline (local time).**

| Time | Action | Result |
|---|---|---|
| 07:33:44 | Host `begin` | Saving blocked |
| 07:33:48 | Host `net-listen` | `SteamNetDriver` listen succeeded |
| 07:36:04 | Deck `begin` | Rejected by the gameplay-pawn guard |
| 07:36:39 | Deck `net-connect` | Guest connected to the host without a map reload |
| 07:37:11 | Host `net-possess` | Joined controller possessed a matching Bend pawn |
| 07:37:22 | Host `god-on` and `probe-player` | Native damage probe left host health at 121.875 |
| 07:37:51 | Host `spawn-single` | Spawned `SwarmerPawn_C_30` at health 200 |
| 07:38:35 | Host `status` | Swarmer health 160, moved 627.4 cm; host health 121.875 |
| 07:39:32 | Host `probe-enemy` | Swarmer health changed from 160 to 156.25 |
| 07:39:59 | Paired `net-probe` | Host and guest actor-specific state captured after damage |
| 07:40:54 | Host `end` | Owned test actor destroyed; saving and damage state restored |

**Movement result.** In the paired host and Deck probes, the host actor
`SwarmerPawn_C_30` had `Role=3`, `RemoteRole=1`, and
`bReplicateMovement=true`. The corresponding guest object,
`SwarmerPawn_C_60`, had `Role=1`, `RemoteRole=3`, and
`bReplicateMovement=true`, identifying it as a simulated proxy. At the
paired sample, the host location was `(-29917.4, -206043.8, -9916.2)` and
the guest location was `(-29917.0, -206044.0, -9916.0)`, a difference of
about 0.5 cm. Earlier samples also tracked closely while the host swarmer
moved. This is strong evidence that engine actor movement replication is
working for this spawned enemy.

The suffixes are not a cross-peer identity: the Deck already had a different
local `SwarmerPawn_C_30` at `(100, 100, 100)`, while the received host actor
was `_60`. Future comparisons must use the full object identity together
with a controlled spawn delta and transform, not the numeric suffix alone.

**Health and AI limits.** The host-owned swarmer's health fell from 200 to
160 during its first seconds of simulation; the later native host damage
probe reduced it from 160 to 156.25. At the paired sample, the guest proxy
still reported health 200. Its controller was null, as expected for the
simulated proxy; the probe does not establish that guest-side AI behavior,
damage reactions, animations, or death are synchronized. No enemy death was
tested. The result therefore demonstrates movement replication, while
guest health remained stale under this configuration. Other Bend-specific
properties were not independently tested.

**Offline registration lead.** The archived reflection dump lists the class
chain `SwarmerPawn_C : BendSwarmerPawn : BendFreakerPawn : BendAIPawn :
BendPawn`. It marks `BendPawn.Health` with `CPF_Net` (`pflags=0x18001141000225`)
and the class has `OnRep_Health`; the Run J probe also reports five
`CPF_Net` properties declared on `/Script/BendGame.BendPawn`. Thus the
simple explanation that Health lacks the replicated-property flag is not
supported. The current `PawnReplication` patch replaces empty Bend character
vtable entries with stock `ACharacter::GetLifetimeReplicatedProps`, which
chains `APawn` and `AActor`. A leading hypothesis is that the stock function
does not register Bend-specific properties such as Health, despite their
`CPF_Net` flags. `bReplicateHealthToAll` is a non-net bool adjacent to Health
in `BendPawn`. Runs K and L tested both leads: the flag was already true, and
the stock lifetime list omits Health.

The new save-blocked `enemy-health-all-on` command sets this flag only on
live test enemies owned by the host, and the per-actor `net-probe` output
records the flag on each peer. The command is idempotent; `end` destroys the
owned actor, so the experiment does not persist the change.

**Cleanup.** Host `end` destroyed the owned test actor and restored damage
and saving; the post-cleanup guest probe no longer contained the proxy.
Restored the pre-run save archives (three changed files on the host, two on
the Deck), ASIs and INIs; hashes verified.

## Run K: health-all flag is already enabled (2026-10-24)

The user granted control of both PCs for the current away session. Fresh
save/config/plugin backups were verified on each PC before
deploying ASI `248a006143bdaa678946dc31c8e98500dedd051c04f23b8028ad7c8ccedc1dcc`.
Both debug `begin` calls succeeded. The host's native damage-protection probe
kept health at 121.875. Engine join and matching Bend possession succeeded;
no takeover was needed for this property test.

At 17:29:52 the host spawned owned `SwarmerPawn_C_30`. A native damage probe
changed health 200 -> 196.25; the baseline probe later measured 157 while the
guest simulated proxy `_60` stayed at 200. **Both already reported
`bReplicateHealthToAll=true`.** At 17:30:09, `enemy-health-all-on` explicitly
read back `1 -> 1`; another native hit changed host health 157 -> 153.25.
The host probe at 17:30:13 measured 153.25 and the guest probe at 17:30:17
still measured 200. Thus enabling the flag is not sufficient; this was not
a false-to-true transition experiment. The sampled actor moved between the
sequential probes, so their positions are not a new sub-centimeter sync
measurement.

Host `end` destroyed the owned actor and restored damage/saving state; guest
`end` restored its debug session. Restored saves, config, ASIs and INIs on
both PCs; hashes verified. No new crash dumps. Evidence is kept outside the
repo.

Offline disassembly of stock `ACharacter` registration confirms 12-byte
lifetime entries (16-bit RepIndex at +0, condition at +4, RepNotify condition
at +8) and UProperty RepIndex at +0x40. Run L's diagnostic wrapper preserves
stock registration and reports whether Health's RepIndex is present.

The native `OnRep_Health` thunk (`0x12e3a50`) dispatches to vtable `+0xb00`.
Offline reads of the BendPawn, BendSwarmerPawn, and BendPlayerPawn vtables
resolve that slot to the same folded empty `ret` (`0x1b2340`). Thus even a
successful Health property repair must not be described as restored native
damage reactions or death handling. A property callback can execute while
its game-specific virtual implementation does nothing.

## Run L: actual lifetime list excludes Health (2026-10-24)

Both PCs ran the diagnostic wrapper build
`f550962a68e903bf4288da0bcfef548fecef572e66ecc478fa2f3d93897c9d3a`.
It called the original stock Character registration without adding anything.
After engine join, at 17:35:07 on the host and 17:35:07-08 on the guest,
the wrapper observed `Health@8148 RepIndex=22 registered=0`. The swarmer,
player, and other loaded Bend pawn classes each returned 17 lifetime entries:

```text
index:condition = 1:0,7:0,3:0,4:0,0:0,2:0,8:0,6:8,9:0,5:6,
                  10:0,12:0,11:3,17:4,13:4,14:4,15:4
```

This directly confirms the registration gap; it is no longer inferred from
`CPF_Net` flags. Host possession also succeeded. No enemy spawn or damage
was needed. Restored both installs; hashes verified.

The following build (Run M) adds disabled-by-default
`[Research] BendHealthReplication=1` (requires `PawnReplication=1` on both
peers). It preserves every stock entry and adds only Health's reflected
RepIndex with `COND_None` and `REPNOTIFY_OnChanged`, using the engine
allocator if the array must grow. The option freezes when the vtable wrapper
is installed; changing layouts requires restarting both games. Unit tests
cover entry layout, duplicate preservation, no-condition/no-notify-override
values, growth, allocation failure, invalid arrays, and capacity bounds.

## Run M: native Health updates now replicate (2026-10-24)

Both PCs ran ASI
`378d8f851bd8f53870d5b4d76efc5fbfd4d39784f3dbc5551d255f3589e16eab`
with `PawnReplication=1` and `BendHealthReplication=1`, using the previously
verified/restored Run K originals as the pre-run baseline. Both save-blocked
sessions started, host protection was measured (121.875 unchanged), engine
join and matching Bend possession succeeded. Both lifetime logs showed
`stock-count=17 Health@8148 RepIndex=22 stock-registered=0 added=1 total=18`,
with the added entry `22:0`.

The host spawned owned swarmer `_30` at 17:41:01; its identified guest proxy
was `_60`. The host's health settled from 200 to 160. At 17:41:14 a native
hit changed 160 -> 156.25; host and guest probes at 17:41:18 and 17:41:22
both reported 156.25. A second hit at 17:41:30 changed 156.25 -> 152.5;
host and guest probes at 17:41:34 and 17:41:39 both reported 152.5. The
guest ProcessEvent trace recorded **three `SwarmerPawn_C.OnRep_Health` calls
on proxy `_60`** during the spawn-and-two-hit interval.

This verifies host-to-guest Health property updates after spawn, not merely
the initial spawn value. It does not prove guest-to-host damage, enemy death,
animation, appearance, or authoritative interaction/story handling. The
native Health notification virtual remains empty. The separate
`OnRep_LastTakeHitInfo` thunk (`0x12bed60`) also jumps directly to the folded
empty function, so adding that property alone would not restore hit reactions.

Both debug sessions ended and the host-owned enemy was destroyed. Restored
both installs; hashes verified. Logs, paired probes and the guest trace are
kept outside the repo.

## Run N: appearance gap and a guarded lethal probe (2026-10-24)

Both peers used ASI
`76df55d79b4de0192ff78864ab33c47ba9f9045b6960ca215d2d6d2f8402834b`
with Health registration enabled, protected/save-blocked sessions, and a
possessed guest controller. The host spawned owned swarmer `_30` at
17:48:22. Paired probes included mesh and death-state telemetry.

The host swarmer had the assigned `swarmer_horde_c` skeletal mesh and a live
`SwarmerBVim_C` animation instance. The corresponding guest proxy `_60`
had **`SkeletalMesh=null` and `AnimInstance=null`**, despite `bHidden=false`.
Actor movement and Health replication therefore do not produce a rendered,
animated enemy for this bare-spawn case. The host debug spawn assigns its
look locally; that assignment is not automatically transmitted to the proxy.

At 17:48:38 the bounded lethal `ApplyDamage` call reduced host health
160 -> **1**, not zero. The helper correctly returned an error instead of
claiming death. Both probes then showed Health=1, IsAlive=true,
bIsDying=false and bTearOff=false. **This was not a completed enemy-death
test and says nothing decisive about corpse synchronization.**

Offline tracing resolved `TakeDamage` to `0x753480`. Its lethal path has a
specific Health=1 write at `0x7543ce`. One incoming branch tests
`m_bAttemptMeleeDeathBlow` (`+0xc7d`), another tests the actor's
`BendGrappleComponent` (`+0x1aa8`) state through `0x72bf60`. The host trace
contained the swarmer/player grapple kill animation. This supports a
paired-animation death guard as the explanation, not an immortal enemy or
replication failure. Retry with a fresh owned enemy and damage before it
can engage a player; do not patch out the game's death guards.

The reflected `GameplayStatics.ApplyDamage` in this Bend build is void;
there is no `ReturnValue` property. Earlier diagnostic `returned=0` output
was the reflection helper's absent-field default, not an engine damage
return value. The probe now logs only directly measured Health.

Both sessions ended and the owned actor was destroyed. Restored both
installs; hashes verified. Paired probes and host/guest traces are kept
outside the repo.

## Run O: native enemy death reaches the guest, presentation does not (2026-10-24)

ASI `4eb28055b5cb52bed3bcbfd1ee6b29e0e8cac4c3591db46cebe0101b27225bd4`
removed the invalid damage-return diagnostic; lifetime behavior was unchanged
from N. Both peers again used `PawnReplication=1` and
`BendHealthReplication=1`. Host protection was verified at Health=121.875,
saving was blocked on both PCs, and the joined controller possessed its
matching Bend pawn before the enemy experiment.

The host spawned owned swarmer `_30` at 17:56:37.824 and applied lethal
native damage at 17:56:39.352, before a grapple could start. The measured
Health changed **160 -> -320**, and the command verified `IsAlive=false`.
No direct Health write, death-guard patch, or speculative `Die` call was
needed. This distinguishes N's paired-animation guard from the native
death path.

| Measurement | Host owned swarmer `_30` | Guest received proxy `_60` |
|---|---|---|
| Health | -320 | -320 |
| IsAlive | false | false |
| bIsDying | true | **false** |
| bTearOff | true | true |
| Role / RemoteRole | 3 / 1 | 3 / 0 |
| bReplicates | true | false |
| bReplicateMovement | false | false |
| SkeletalMesh | `swarmer_horde_c` | **null** |
| AnimInstance | `SwarmerBVim_C` | **null** |

The guest recorded two `OnRep_Health` calls for `_60`. The final Health
update and native tear-off arrived, after which the guest's role became
authority and its actor stopped replicating, as expected for a torn-off
actor. **That role change does not mean the guest should own combat or
story decisions.** The missing local dying state and absent mesh/animation
prove that property delivery alone is not a complete client death handler
for this **native Unreal pawn proxy**.

At 17:57:24 both debug sessions ended. The host owned swarmer was absent
from the 17:57:28 cleanup probe, but the guest's torn-off `_60` remained.
Once an actor channel has torn off, destroying the host copy does not
automatically clean up its detached native client copy.

### Scope correction: the production enemy visuals were not exercised

Runs N/O used `Transport=menu` to isolate the engine's SteamNetDriver
experiments. The regular co-op enemy visuals are a separate ASI-owned stream:
`DMEN` sends up to four skeletal-mesh paths, and `DPOS` sends host-evaluated
bone poses at 15 Hz. The guest builds non-colliding poseable-mesh replicas;
its `alive` bit gates guest hit requests, and those replicas expire after
1.5 seconds without pose or appearance traffic. The host's native enemy pawn
remains authoritative.

The saved Run O host/guest logs show zero custom pose traffic and contain no
`perf: enemies` counters or `enemies:` replica lifecycle logs. The native
SteamNetDriver's `_60` pawn is not the ASI's poseable visual replica. Thus
the empty native mesh/animation, guest `bIsDying=false`, and surviving
torn-off native proxy are valid findings about the experimental engine
path, but **do not establish a defect in the production `DMEN`/`DPOS` layer**.
The production enemy appearance, death pose and timeout behavior were
unverified live at the time (see the 2026-10-25 live-save fixture).

No visual corpse correctness is claimed. Restored both installs against the
pre-K manifests; hashes verified, and no new crash dump. Evidence
(`runO-host-*`, `runO-deck-*`, including paired death and cleanup probes and
notification traces) is kept outside the repo.

## Steam Deck isolated Run 1 bootstrap (2026-10-24/25, summary)

Both installs were copied to isolated `run1` test directories (excluding
`BendGame/Saved/`), each with its own Proton prefix; each copied executable
matched build SHA-256 `17c2fca0…37730b3`. Test INIs used `Transport=udp`,
port 27777, `SyncEnemies=1`, `Discovery=1`, `DebugTools=1` and `HostSave=1`.
ASIs across these attempts: `4eb28055…`, `832eef44…`, `e3627902…` (UI probe)
and `6315e1de…`. Live installs and saves were not modified, and only
processes started by each run were stopped.

- **Launch.** Direct Proton launches need
  `WINEDLLOVERRIDES=version=native,builtin` (exit 53 without it). On the Deck,
  Proton 11 always reported a failed copy of `amdxcffx64.dll` into the prefix;
  the game ran anyway and the significance is unknown. A direct launch on
  `DISPLAY=:0` (the Steam UI display) exited with X11 `BadWindow`
  (`X_UnmapWindow`); `DISPLAY=:1` created the game window.
- **First host DMEN/DPOS send (2026-10-24).** The guest connected and
  installed host snapshot `81a5efc1` (3 files, 225,546 bytes) under
  `TheysGone-guest-saves`. During the host's opening mission the host log
  reported `perf: enemies streamed=4` with nonzero `DMEN` and `DPOS` send
  rates (peaks 107.9 pose packets/s and 3.4 appearance infos/s;
  `leon_head_standard` and crows). The guest had no `perf: enemies` line and
  no replica application, so this verified host collection/transmission only.
  `DebugBegin` correctly refused the opening-mission state.
- **Captures.** Deck captures repeatedly showed other applications or the
  Steam launch screen instead of the test copy (see the focus gotcha under
  Run F); none is used as evidence.
- **Crash-report upload risk (2026-10-25).** The Deck's game crash reporter
  automatically uploaded a minidump and returned `Discarded=1`, so a report
  was transmitted. `crs-handler.exe` (`Engine/Binaries/ThirdParty/CRS`)
  supports `--no-uploads`, and `BendGame/Saved/Logs/CRS/settings.dat` is a
  Crashpad settings file (magic `CPds`, version 1, options bit 0 = uploads
  enabled). Clearing that bit (Deck `42dd9010…` → `2da42106…`, host
  `d965b633…` → `5edd21ab…`) did not hold: the next launch reset it to 1 and
  started the handler with an upload URL. The working guard was renaming
  `crs-handler.exe` and `crs-uploader.exe` in the isolated copies
  (`.disabled-no-upload-20261025`); the game runs without them (a non-crash
  check only). References: [Crashpad `settings.h`](https://github.com/chromium/crashpad/blob/main/client/settings.h),
  [`settings.cc`](https://github.com/chromium/crashpad/blob/main/client/settings.cc),
  [Days Gone CRS network-blocking guide](https://steamcommunity.com/sharedfiles/filedetails/?id=2490873667).
  A user-level systemd `IPAddressDeny=any` filter was accepted but not
  enforced, so it is not a guard.
- **Empty main menu.** With the mod, the Deck reached `ORWorld` with a
  runtime `UI_MainMenuWidget_C` that had no options (`MaxMenuOptions=0`,
  `mainPageActive=false`) and no gameplay pawn. The only
  `UI_TitleScreenWidget_C` was the collapsed template in
  `Debug_UXTesting_Screen_C`'s `WidgetTree`, not a runtime screen, so the
  UX-testing-screen clue was a dead end. The mod's CO-OP row injection and
  the guarded `continue-title` neither clear nor create menu rows.
- **Steam Linux Runtime 4 requirement.** Proton 11's `toolmanifest.vdf`
  requires AppID 4183110 (Steam Linux Runtime 4), but the isolated launcher
  ran Proton directly. Wrapping it in the runtime's
  `_v2-entry-point --verb=waitforexitandrun --` removed missing
  multimedia-library warnings but did not by itself fix the menu.
- **Initialized-profile requirement.** A no-ASI baseline (same prefix and
  runtime, Desktop Mode) rendered the first-run Initial Setup screen about
  100 s after its 16:15:49 start. Completing Initial Setup and the Game Data
  Collection prompt (the user chose Limited Data) gave the native NEW GAME /
  CHALLENGES / OPTIONS / QUIT TO DESKTOP menu. With that initialized profile
  the mod-enabled run under Runtime 4 showed a real title splash, and
  `ui-probe` at 16:25:55 reported `max=5`, `mainPageActive=true` and first
  label NEW GAME, with CO-OP inserted at row 3. The Deck launcher was then
  changed to enter Runtime 4 (SHA-256
  `dc3a9cf42f9676303ed4b5e2c587ca4e56f41c74462bb503f05250c6e4a96a53`).
- **Startup root cause.** The blocker is resolved operationally by an
  initialized profile plus Steam Linux Runtime 4. The exact first-run
  mechanism is not proven; a candidate is the guest save sandbox being
  enabled before gameplay while pre-adoption wildcard listings enumerate the
  original folder.

### Paired production load and fresh-guest menu failure (2026-10-25)

The persistent Deck launcher directly reproduced the populated mod menu.
The isolated host launcher was also backed up and wrapped in its installed
Steam Linux Runtime 4, as required by Proton Experimental's manifest.
The host's prior ASI was backed up and replaced with the same tested ASI as
the Deck (`6315e1de8a3fae210f9d2ca3ea253f86e88b2602e9d820ee9901bb798e8b17bb`).
Its isolated Saved tree was backed up, and only the isolated CRS handler and
uploader were reversibly disabled. Live installs/saves were not changed.

At 16:31:18 the guest adopted snapshot `8389696f`: four files, 638,649
bytes. Its already-open menu nevertheless remained NEW GAME first with five
options, both at 16:33:33 and after an ordinary Options round-trip at
16:35:01. This is a reproduced production bootstrap failure, not a failed
network transfer. The guarded Continue command was not used on NEW GAME.
The host's Continue-first menu loaded a health-135 pawn and opening cinematic.
Setup-only native cinematic-skip input later exposed the opening bike mission.

For isolated QA setup only, the stopped guest's transferred bundle and
original isolated SaveGames were separately backed up, then the transferred
bundle was copied into that isolated SaveGames. This is a workaround, not a
seamless-joining fix. On restart the production transfer re-adopted snapshot
`94ed2cea` (638,622 bytes). The guest menu then genuinely offered CONTINUE
first, with seven options, at 16:38:11. Guarded Continue loaded a health-135
pawn; the save guard observed the adopted load and released its pins.

**Observed production-path progress:** at 16:39:06 the guest created three
Crow replicas (100 bones each) and a Leon replica (475 bones, three parts).
Its 16:39:08 telemetry reported four replicas, 38.9 pose applications/s and
zero rejected poses; 16:39:13 reported three replicas and 118.9 applications/s.
Replicas subsequently logged expiry. The paired host log reported four
streamed AI pawns and nonzero enemy packet traffic. These are the first
guest production enemy creation/application observations in this run, not
native-engine proxy evidence. They do not assert mesh fidelity, correct
per-entity transforms, damage/death presentation, or timeout semantics.

**Controlled QA remains BLOCKED:** the in-game `begin` fixture gate refused
the host's opening-mission bike state: it requires a settled living pawn on
foot. The mission restriction also remains intact. No guard was bypassed and
no owned-enemy spawn/hit/death test ran. Desktop captures were setup
diagnostics only, not the automated co-op oracle. Both exact test units were
stopped, with no DaysGone.exe left, and paired logs kept outside the repo.

**Refresh investigation:** the runtime reflection dump identifies
`UI_MainMenuWidget_C.RecheckSaves()` with zero parameters. Adoption previously
never requested that native recheck. A candidate change now queues it after
successful adoption, waits for the visible native main page rather than an
open CO-OP submenu, and discards the request once gameplay starts. It retains
the Continue-first guard and the existing native CO-OP insertion logic.
Invocation alone is not proof that Continue appears: validate against the
original fresh isolated SaveGames, without the QA bootstrap workaround.

### Exact-order refresh regressions reject the candidate (2026-10-25)

`make build` and `make test` passed for the first candidate (all 67 Python
tests and the C++ checks). The original isolated guest SaveGames was restored;
its three files had no autosave. Candidate ASI `12f31a1b...` was hash-verified
on both stopped test installs before launch.

**Early adoption, insufficient oracle:** snapshot `06156201` (638,595 bytes)
arrived before the native menu opened. At 16:43:34 the queued recheck ran;
the menu had Continue first and seven rows at 16:43:44. Guarded Continue
loaded the adopted save at 16:44:20, and a health-135 pawn was measured at
16:44:40. The original isolated SaveGames compared byte-identical to its
backup afterward. This proves that ordering can bootstrap the fresh guest,
not that an already-open menu refreshes.

**Exact failure order, FAIL:** with the host stopped, the same original
guest profile opened NEW GAME first with five rows at 16:46:37. The host
then came online and transferred snapshot `46762642` (638,595 bytes).
Adoption completed at 16:47:24; the recheck was invoked immediately afterward.
At 16:47:49, the visible native main menu still had five rows and NEW GAME
first. An Options return did not fix it. No Continue action was attempted.

**Native redraw follow-up, FAIL:** a second built candidate additionally
called the existing `UpdateSelectedPageOptions`/`MainLabelUpdate` redraw
helper and extended `ui-probe` with the cached save flag and pure native
`HasAnySaves()` query. Before the donor started, the guest menu at 16:54:27
had five rows, NEW GAME first, cached=false, queried=false. Snapshot
`70b2ab8e` (638,635 bytes) was adopted at 16:55:06; the recheck/redraw ran.
At 16:55:34, cached=true and queried=true, but the menu still had five rows
and NEW GAME first. Therefore these calls update save availability but do
not reconstruct the already-initialized menu labels/options.

A black setup capture during the second run was resolved by a one-pixel,
non-click pointer motion; the title splash then rendered. The screensaver
reported inactive. This does not reproduce the earlier game startup failure;
do not diagnose a black idle desktop capture as an engine failure alone.

**Persistence and safety:** both exact units were stopped and both isolated
ASIs restored to the pre-experiment `6315e1de...` build, hash-verified. No
DaysGone.exe remained. Both ineffective production refresh candidates were
removed from source, rather than shipping an invocation-only false fix.
Only the diagnostic cached/fresh-query logging remains. The Continue-first
guard, mission fixture gate, original guest saves, and live installs/saves
were preserved. Final source build and all regression tests passed again.

### Late-adoption title menu rebuild: PASS (2026-10-25)

**Where the rows come from:** the reflection dump shows that
`UI_MainMenuWidget_C.MenuOptionNames_Text` is not a class default. At
runtime the default object's array is empty (`num=0 max=0`), while the
instance has capacity 22. Of all the widget's functions, only
`WaitForInput(bool bForced)` holds `K2Node_MakeArray`, `Array_Add`,
`Array_RemoveItem` and a `HasAnySaves` result. That is the menu's own
"press any key" step: it builds the root rows from the game's labels and
keeps CONTINUE / LOAD GAME only when saves exist. `RecheckSaves` and the
redraw helpers never re-run it, which explains both earlier FAILs. A first
candidate that copied rows from the default object was rejected at runtime:
there was nothing to copy, so it logged that and left the menu unchanged.

**Fix:** the false-to-true edge of `SaveGuardAdopted()` marks the title menu
dirty. On the next tick where the native main page is active, the CO-OP
submenu is closed and the first row is not CONTINUE, the mod calls
`RecheckSaves`, confirms `HasAnySaves`, then calls `WaitForInput(bForced=true)`.
It then clears its CO-OP tracking so the existing in-place injection adds
exactly one CO-OP row to the rebuilt array. No labels are invented. The
Continue-first guard is unchanged and now shares one label check.

**Exact-order verification (ASI `e84995de…`, both isolated copies):**
- Guest started alone with the original isolated SaveGames. At 17:26:28 the
  menu showed 5 rows, NEW GAME first, and saves were false
  (cached and queried).
- Host started at 17:26:38. Snapshot `e8d0d67c` (4 files, 638,618 bytes) was
  adopted at 17:27:12.104.
- At 17:27:12.234 the menu was rebuilt:
  `CONTINUE | LOAD GAME | NEW GAME | CHALLENGES | OPTIONS | QUIT TO DESKTOP`,
  then CO-OP was added at row 5 of 7.
- At 17:28:41 the probe showed 7 rows (instance and active page), CONTINUE
  first, saves true. A desktop capture showed one CO-OP row.
- At 17:29:02 the guarded `continue-title` ran the game's Continue. At
  17:29:19 the save guard reported the host save loaded. The guest despawned
  local hostiles (the host owns enemies) and moved to the host. Status
  reported `playerHealth=135`.

Setup input was limited to a pointer nudge and one Enter at the "PRESS ANY
KEY" splash. Assertions come from the in-game log and probe; the capture is
a diagnostic only.

**After the run:** both exact test units are stopped. The guest's real
isolated SaveGames compared identical to
`SaveGames.before-host-bootstrap-20261025`. Logs are kept as
`run1/logs/{guest,host}-saverows-pass-20261025.log`. Both isolated copies
keep the passing ASI; the previous one is `TheysGone.asi.6315e1de`. `ui-probe`
now also lists the instance and default text arrays of the main menu.
`make build` and `make test` (67 tests) passed. Live installs and saves
were not touched.

## Live-save fixture: enemy, story and reconnect QA: PASS (2026-10-25)

**Fixture.** With the user's permission, the isolated host SaveGames on the
host PC was replaced by a copy of the host account's live saves (autosave01–05,
checkpoint, missionstart, profile, slot01, slot02). The previous isolated
opening saves are kept as `run1/SaveGames.host-opening-20261025`, and the
live copy as `run1/SaveGames.live-host-copy-20261025`. The live install and
live saves were only read. Host `continue-title` loaded an on-foot open-world
state (health 121.875), and the `begin` gate accepted it. ASI `e84995de…` ran
on both sides with Transport=udp (production path).

**Join.** The guest adopted snapshot `0d932691` (11 files, 7,718,422 bytes,
about 14 s) before its menu was built. The menu showed CONTINUE first with 7
rows. Guest Continue at 17:53:11 loaded the host save, then teleported to the
partner at 17:53:43 (health 121.875).

**Enemy cycle** (host `begin`, `god-on`, `spawn-single`):
- The host spawned `SwarmerPawn_C_16` (health 200). About 1 s later the guest
  created replica 1 (`swarmer_horde_c`, 136 bones), applying about 35 poses/s
  with 0 rejected.
- Enemy → guest: the host logged "swung at the partner … forwarded 12", and
  the guest logged "host enemy hit you for 12.0" on each hit (health
  121.9 → 73.9).
- Guest → enemy: two guest `hit-enemy` (25 each) arrived as "partner shot
  hit SwarmerPawn_C_16 for 25.0: health 141.2 -> 122.5". The game scales each
  hit to 18.75.
- Host kill (`kill-owned-enemy`): the lethal probe went from 122.5 to −245,
  and the host controller dropped to none. The guest replica stayed, receiving
  the corpse pose (health 0, kPoseAlive cleared). A later guest `hit-enemy` was
  correctly refused ("needs a guest with a live enemy replica").
- Cleanup: host `end` (17:57:52) restored damage and saving and logged
  "streaming 0". The guest expired replica 1 at 17:57:53.656, within the 1.5 s
  timeout. The guest ended at health 73.875 with owned=0.

**Story.** `story-probe` gave the same result on both peers: 3 active jobs
(IND, CA_AZ_01, IZ_CrazyWillies), tracked IND, signature `6071903c` (0 of
203, episode 2). Guest `story-diverge` (17:58:49) changed its local signature
to `8a7410f1`. The guest detected the mismatch, fetched snapshot `6044d8ec`,
adopted it at 17:58:58 and reloaded through `ReloadBecauseOfJobFailure`. The
host save was loaded at 17:59:06, guest writes went to the sandbox, and the
guest teleported back to the host at 17:59:15. Health was 121.875 and the
signature was back to `6071903c`. The whole resync took about 26 s with no input.

**Reconnect.** At 18:00:54 the guest unit was stopped while the host kept
running. The host logged the guest's disconnect and removed the guest
stand-in. A fresh guest launch adopted the host save at 18:02:05 (before the
menu). The menu was `CONTINUE | LOAD GAME | NEW GAME | CHALLENGES | OPTIONS |
CO-OP | QUIT TO DESKTOP`. Continue loaded the host save at 18:02:55 and
teleported to the host at 18:03:08. The host status was streaming the partner
again, with health 121.875 and signature `6071903c`.

**After the run:** all test units were stopped. Logs are kept as
`run1/logs/{host,guest}-fixture-20261025.log` and
`guest-reconnect-20261025.log`. The guest's real isolated SaveGames compared
identical to `run1/SaveGames.before-host-bootstrap-20261025`. The isolated
host SaveGames still holds the live-save fixture.

Not verified here: the visual fidelity of enemy death on the guest (logs
only show the corpse pose streaming until host cleanup; see the next
section). Mission sync and interactions are covered by later sections.

## Enemy pack replication and death-pose observation (2026-10-25)

The same isolated live-save fixture was used on both PCs, with the guest's
SaveGames sandbox enabled. Both peers had the production UDP transport.

**Pack:** host `begin` and `spawn-pack` created eight independently controlled
swarmers at 18:39:06. The guest created replicas 1–8 at 18:39:07; each used
`swarmer_horde_c` with 136 bones, and none was rejected. Host cleanup at
18:39:30 stopped streaming; all eight guest replicas expired at 18:39:32,
within the 1.5 s timeout. During the attack, host health fell from 121.875 to
56.250. This validates replication and cleanup for a pack, not a balanced
eight-enemy encounter; the run exposed high incoming damage and should use a
safer fixture/controlled invulnerability before further combat-load tests.

**Death pose:** a fresh host swarmer spawned at 18:40:43 and was killed by the
host at 18:40:45 (health 200 to −400). The guest created replica 9 with 136
bones at 18:40:44.536. The host continued streaming one dead enemy at about
30 packets/s; the guest applied about 35.5 poses/s with zero rejected. The
diagnostic guest screenshot at 18:41 showed the player and the partner avatar,
but did not clearly show the enemy corpse. Therefore the screenshot is
inconclusive: pose transport after death is verified, but ragdoll/frozen-corpse
visual fidelity is still unverified.

**Cleanup:** host `end` restored its original saving/damage state and removed
the owned enemy. Both isolated game units were stopped. Logs are kept on each
PC as `run1/logs/{host,guest}-pack-20261025.log`; the guest's isolated
SaveGames still compare identical to
`run1/SaveGames.before-host-bootstrap-20261025`.

## Read-only mission discovery and bike-interaction probe (2026-10-25)

`MissionDiscovery=1` was enabled only in the isolated host and guest INIs,
with originals backed up in `run1/TheysGone.{host,guest}.ini.before-mission-discovery-20261025`.
Both configurations were restored to `MissionDiscovery=0` after the test.
The production UDP pair loaded the same fixture; `story-probe` on both still
reported three active jobs and signature `6071903c` (0 of 203 complete,
episode 2).

The host's read-only tracer recorded the `IND` checkpoint actor's
`TRG_PlayerNearCheckpoint` `ActorBeginOverlap` delegate at 18:46:26, along
with `IND_Jobscript_C.UpdateJobObjectiveStatus` and
`UpdateJobObjectiveProgression` signatures. The signature did not change.
This is evidence that the checkpoint trigger and objective functions exist
and execute, not evidence of mission progression or guest synchronization.

The desktop captures showed the host standing beside a bike-like interactable
with an E prompt and the guest nearby. Keyboard E and controller X did not
produce a confirmed host mount; the host remained on foot. The controller
helper changed the visible prompt to an Xbox-style X, and its keyboard W input
moved the guest about 1 m, confirming those input events reached gameplay.

On the guest, `ride-test` spawned the native interact actor and set its label
to `Ride with <host>`. Neither controller X nor keyboard E produced an
`OnInputSucceeded`/`interaction completed` event, even after moving toward the
prompt. The screenshot showed no active interaction hint, so the probe may
still have been outside the actor's interaction range. This is not a pass or
a confirmed defect in the production passenger path. No mission or pickup was
activated.

**Cleanup:** both isolated units were stopped; both INIs show
`MissionDiscovery=0`. Logs are kept as
`run1/logs/{host,guest}-missiontrace-20261025.log`. The guest's isolated
SaveGames still compare identical to the pre-bootstrap backup.

### Follow-up: passenger prompt input trace (2026-10-25, 19:12 CET)

The safe `ride-test` probe was subsequently brought into range. Its screenshot
showed the E prompt, and pressing E logged both `interaction completed` and
`test interaction completed`. This verifies the safe test actor and input path;
it does not verify production passenger boarding.

For the production path, the host mounted its bike and the guest visibly showed
`Ride with <host>` with an E prompt. Pressing E did not produce
`OnInputSucceeded`, `ride prompt: interaction completed`, or a passenger
boarding log. A three-second guest `ProcessEvent` trace recorded 229 unique
calls. The custom actor's `InteractComponentHandler` returned
`CanRecieveFocus=false` 45 times and `GetInteractLocation=(0,0,0)` 47 times.
The same trace showed `BP_BikeRepair_C.CheckCanInteractBike` returning
`CanInteract=false` while `ResettingBike=true`; this may be unrelated and is
not established as the cause. That run did not confirm the guest was inside
the actor's overlap volume. The sampled `CanRecieveFocus=false` and zero
interact location are not by themselves proof of a defect; the controlled
follow-up below observed those values near a successful interaction.

The guest's isolated unit was stopped, its INI still has `MissionDiscovery=0`,
and its isolated SaveGames compare identical to
`run1/SaveGames.before-host-bootstrap-20261025`. The guest log and trace are
archived as `run1/logs/guest-passenger-interaction.log` and
`run1/logs/guest-passenger-interaction-trace-20261025.txt`. The host's debug
save gate was ended, the isolated host unit is inactive, and its log is
archived as `run1/logs/host-passenger-interaction.log`.

### Follow-up: production passenger boarding and bike follow (2026-10-25)

The opening-bike-mission fixture was unsuitable for this test: the host was
mission-gated and the guest remained about 3.3 km away. Both isolated units
were stopped, the known on-foot fixture from
`run1/SaveGames.live-host-copy-20261025` was restored to the isolated host,
and the guest adopted its 11-file, 7,717,801-byte snapshot. Continue loaded
both clients into the same on-foot open-world area; the host's `begin` gate
accepted the state and later restored its original damage/saving settings.

The host mounted the parked bike. The guest spawned the production native
interaction labeled `Ride with <host>`. An initial E press did not
complete because the guest was not yet overlapping the prompt actor. After
moving closer, the guest trace recorded
`BP_BasicInteractBase_C.ReceiveActorBeginOverlapComponent` and
`InteractComponent.InteractGainFocus`. A subsequent single E press recorded
`BP_BasicInteractBase_C.OnInputSucceeded` and
`BP_BasicInteractBase_C.StartTheInteraction`; the guest log at 20:01:05
reported `ride prompt: interaction completed` and
`passenger: boarded using socket SOCKET_PassengerSeat and pelvis bone hips`.
The prompt changed to `Get off`.

For a short follow check, the host received 800 ms of forward input. The guest
continued to track the moving bike and updated its passenger seat transform;
captures from both clients showed the two characters seated on the bike.
Therefore production passenger interaction and short-distance passenger
follow pass in this controlled open-world fixture. This does not establish
long-distance stability, dismount behavior, or mission synchronization.

The successful trace still sampled `CanRecieveFocus=false` and
`GetInteractLocation=(0,0,0)` for the native interaction component. The safe
prompt trace also contained those values before its successful
`OnInputSucceeded`. They are not sufficient to diagnose focus failure without
checking the overlap and input events.

**Cleanup:** both isolated units are inactive. The host's post-run SaveGames
were preserved as `run1/SaveGames.host-passenger-postrun-20261025`, then its
known on-foot fixture was restored. The guest's real isolated SaveGames still
match `run1/SaveGames.before-host-bootstrap-20261025`; its writes remained in
the sandbox. Both INIs retain `MissionDiscovery=0`. Final logs are
`run1/logs/host-passenger-production-pass-20261025.log` and
`run1/logs/guest-passenger-production-pass-20261025.log`; the successful
interaction trace is
`run1/logs/guest-production-passenger-overlap-input-20261025.txt`.

## Live mission lab: observe and drive job transitions (2026-10-26)

**Setup.** Host PC, isolated game copy, live-save fixture (story
signature `6071903c`, episode 2, tracked `IND-JobData` at objective 5,
"Locate sterile bandages"). Saves were backed up to
`SaveGames.host-before-20261026-missionlab` and restored afterwards, because the
game autosaved the changed objective. `[Research] MissionActions=1` was set
only in the isolated INI.

**Live job surface.** `mission-state` found 203 jobs and missions, 3 active
(`CA_AZ_01-JobData`, `IND-JobData`, `IZ_CrazyWillies-JobData`), none complete.
The live managers are the Blueprints `BP_JobManager_C` (base
`BendJobManager`) and `BP_MissionManager_C` (base `BendGameMission`); each job
has a spawned script actor such as `IND_Jobscript_C_0`. The per-job
`JobClassInfo` data asset holds `JobCurrentState`, `CurrentJobObjectiveIndex`,
`StoredRowName` (`IND-ImNoDoctor`) and the objective lists.

**Results.**

| Action (`mission-act`) | Result |
|---|---|
| `TrackAJobOrMission IZ_CrazyWillies-JobData OverrideCurrentTracked=1` | Returned true; tracked job changed immediately; tracking back to `IND-JobData` also worked |
| `DebugCompleteAllJobObjectives IZ_CrazyWillies-JobData` | Returned true, no state change |
| `DebugCompleteAllJobObjectives IND-JobData` | Returned true, no state change: the `Debug*` job functions appear to be compiled out of this shipping build |
| `IND_Jobscript_C.MedBoxObtained` | Objective 5 → 6 immediately, old objective removed from the HUD, new objective "Take sterile bandages to Boozer" with a 440 m waypoint, and the game autosaved |
| `IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression(ObjIdentifier=MedBoxObtained, ObjState=3)` | No state change; `MedBoxObtained` is an event name, not a confirmed objective identifier, so this does not show whether the generic updater works |
| `IND_Jobscript_C.CompleteTheJob` | Returned true; IND changed from active/incomplete/state 2 to inactive/complete/state 4, and tracking moved to `CA_AZ_01-JobData` |

After adding objective indices to the story hash, the host-only live check
reported signature `efeda779` at IND objective 5. Calling
`MedBoxObtained` advanced it to objective 6, triggered a save, and changed the
reported signature to `94993472`. This verifies host-side detection and
persisted-signature capture; the paired save-resync reaction is validated
below.

**Observation limits.** With `mission-watch-on` active through the whole
transition, the ProcessEvent filter logged **zero** mission calls. The
objective chain (`UpdateJobObjectiveStatus`, `UpdateJobObjectiveProgression`,
HUD updates) runs as Blueprint-to-Blueprint calls inside the VM and never
passes through `ProcessEvent`. Only events that native code raises, such as
the checkpoint overlaps seen earlier, are visible there. The 0.5 s state poll
of `CurrentJobObjectiveIndex`, `JobCurrentState` and completion did catch the
change, so polling is the reliable host-side observer.

**Objective IDs and updater follow-up (2026-10-26).** `mission-state` now
reflects the `BendJobObjectives` elements in each active job's current and
default objective arrays. On the saved IND fixture, objective index 5 was
`IND3` in state 1, with earlier objectives in state 2 and the next objective
in state 0. Calling
`IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression(IND3, 2)` advanced
the index from 5 to 6 and set `IND3` to state 2. Repeating the same call left
the index at 6 and reported zero immediate state changes. The first call
changed `autosave01.sav`; the isolated save set was preserved and the
pre-test backup restored byte-for-byte. This verifies the host-side generic
objective updater and repeat-call idempotence for a completed objective. A
paired test subsequently verified guest application for this state-2
objective.

**Host-only non-completed objective-state probe (2026-10-26).** Starting from
the isolated host fixture (`efeda779`), setting the next objective `IND4`
from state 0 to state 1 through `UpdateJobObjectiveStatusAndProgression`
changed the live objective list and autosaved, without changing the then-v2
story signature. That exposed a gap: the guest would see neither a DMOB packet
(which intentionally carries only state 2) nor a story mismatch to request the
new save. Story hashing now includes each active job's current objective IDs,
array indices and state bytes; the DMST version is bumped to 3. On the updated
host, the same state-0-to-1 mutation changed the signature from `fa97ef49` to
`1e6f784a`, confirming host-side detection. A separate call requesting
`ObjState=0` for the current objective `IND3` resulted in `IND3` state 3,
advanced the objective index 5 -> 6, changed the signature to `94993472`, and
autosaved. The updater's input state is therefore not a reliable direct
assignment for every value; direct DMOB application remains limited to the
verified idempotent state 2. The Deck was unreachable during this probe;
paired state-1 save-resync validation was subsequently completed below.
The isolated host ASI, INI and saves were restored and compared with the
pre-test backup.

**Implications for mission sync.**
- `ReadStory` now includes each job's objective index and the
  identifier/index/state of active jobs' current objectives; the host's
  periodic `DMST` packet is version 3 and sequenced (stale or duplicate
  numbers are rejected). A saved transition is caught by the six-second
  reconciliation, which reloads the host save: save-backed, not immediate.
- Job scripts expose the Blueprint-callable primitives
  `UpdateJobObjectiveStatusAndProgression(Name ObjIdentifier, Byte ObjState)`,
  `GoBackToJobObjectiveStage(Int)`, `CompleteTheJob` and `FailTheJob`, plus
  `BP_JobManager_C.StartJobAtID`/`UnlockJobAtID`.
- Opt-in `MissionObjectiveSync=1` (default off, both peers) sends completed
  objectives in sequenced `DMOB` v1 packets every 3 s; the guest applies them
  after host-save adoption with `GetObjectiveState` and the idempotent
  updater, with save resync as the fallback.
- **Host-only packet validation (2026-10-26).** Deployed build
  `7a8e81fb567b606dd34892935add89e173690c099b2db0eba0b5a91c81ee4a72` to the
  isolated host copy and enabled the option only in its test INI. In gameplay,
  the fake peer observed 130 `DMOB` packets across repeated snapshots for
  `IND-JobData`: `IND0`, `IND1`, `IND5`, `IND6` and `IND2`, all state 2. The
  live objective report showed `IND3` state 1 and `IND4` state 0, confirming
  that only completed objectives were sent. This validates host extraction,
  encoding, transmission and observation.
- **Paired guest-application validation (2026-10-26).** With both peers
  configured for UDP, `HostSave=1` and `MissionObjectiveSync=1`, the Deck
  connected to the isolated host and installed its 7,719,152-byte save
  snapshot. Both `story-probe` reports initially matched at `efeda779`. After
  invoking the verified `IND_Jobscript_C.MedBoxObtained` event on the host,
  the host signature advanced to `94993472`; the Deck logged
  `objective sync: applied IND-JobData.IND3 from host`, and its subsequent
  `story-probe` matched at `94993472`. This verifies one state-2 objective
  application after host-save adoption and gameplay readiness. The Deck needed
  to be foregrounded for the large save transfer to make progress. The
  additional objective states still need paired validation; job
  start/completion are covered below. Both game
  processes were stopped; the Deck and isolated host ASIs, INIs, and SaveGames
  directories were restored and compared with their pre-test backups.
- **Paired save-resync fallback validation (2026-10-26).** With
  `MissionObjectiveSync=0`, both peers first matched at `efeda779`. The guest's
  `story-diverge` aid unlocked `IZ_LoggingCampReset-JobData`, changing its
  signature to `ef97a934`; the guest then fetched and loaded the host save and
  returned to `efeda779`. A second run used the host's
  `IND_Jobscript_C.MedBoxObtained` event. The host autosaved signature
  `94993472`; the guest detected its `efeda779` mismatch, fetched the
  7,722,010-byte host snapshot, adopted 11 save files, and reloaded in place.
  The guest's subsequent `story-probe` matched `94993472`, with no DMOB
  application. This verifies fallback for forced divergence and one real host
  objective autosave; broader campaign progression remains untested. Both
  game processes were stopped, and the Deck and host ASIs, INIs, and SaveGames
  were restored and compared with their pre-test backups.
- **Paired job start/completion validation (2026-10-27).** Both peers ran
  `MissionObjectiveSync=1` and matched at `efeda779`. Job start: the host's
  `BP_JobManager_C.StartJobAtID BE_AZ_01-JobData OnlyLoadIfUnlocked=1
  UseSelectionScreen=0` made `BE_AZ_01` active (state 1 -> 2) but did not
  autosave, so the guest correctly stayed on the host's saved signature. The
  next host autosave (`IND_Jobscript_C.MedBoxObtained`) carried both changes,
  signature `1a89e029`. The Deck had already applied `IND3` through DMOB
  (`94993472`), then detected the difference, fetched the 7,735,902-byte
  snapshot, reloaded in place and matched `1a89e029` with `BE_AZ_01` active.
  Job completion: `IND_Jobscript_C.CompleteTheJob` completed IND (state 4,
  signature `6b68ee72`) and opened the native MISSION COMPLETE and trust
  reward screens. While they are open, `BendGameMode.IsSafeForOWSave` returns
  false with `ReasonForFailing=12`, and `BendGameplayStatics.SaveGameOW` and
  `BendQuickSave` do not save. After the host pressed Continue through the
  screens, the game autosaved; the Deck detected `6b68ee72`, fetched the
  7,762,538-byte snapshot, reloaded and matched about 33 s after the host
  save, with IND no longer active. No DMOB errors were logged. So job
  start/completion propagate through save resync at the host's next save,
  not immediately. Both peers were restored and compared with the
  `before-20261027-jobpair` backups.
- **Paired DMST v3 state-1 save-resync validation (2026-10-26).** Both
  isolated copies ran build
  `b12bf60e963a0cc9c69ea8468e271451976fe07ac9ceac3f1910c6b53198dd1a`
  with `HostSave=1` and `MissionObjectiveSync=1`. After host-save adoption
  and job initialization, both peers matched at `fa97ef49`, with `IND4`
  in state 0. The host's
  `IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression - ObjIdentifier=IND4 ObjState=1`
  changed the current objective state to 1 without advancing the index.
  The host autosaved `1e6f784a` at 22:39:43.940; the Deck detected the
  mismatch and requested the new save at 22:39:53.339. It installed the
  7,726,839-byte snapshot (11 files) at 22:40:38.789, invoked the automatic
  in-place reload and logged the host save loaded at 22:40:46.440. Its
  22:41:14.609 probe matched `1e6f784a`, and its current objective array
  confirmed `IND4` state 1. No direct DMOB applications, objective-application
  failures or objective-snapshot failures were logged. This verifies the
  saved state-1 fallback, not direct non-completed objective application or
  broader campaign progression. Both games were stopped, and both isolated
  ASIs, INIs, SaveGames, prior guest sandboxes and debug mailboxes were restored
  and compared with `before-dmst-v3-pair-20261026-2234`. Post-test logs and
  saves remain under that backup's `after` directory.
- **Paired objective failure and reload follow-up (2026-10-26/27).** Both
  peers started at `fa97ef49` with IND active at objective 5 and `IND3` in
  state 1. The host's
  `IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression - ObjIdentifier=IND3 ObjState=0`
  changed `IND3` to failed (state 3), advanced IND to objective 6 and
  autosaved `dc795cfb`. The Deck received snapshot `00790ac5` (7,722,608
  bytes) and adopted all 11 files, but
  `ReloadBecauseOfJobFailure` returned false; its later probe still reported
  `fa97ef49`, objective 5 and `IND3` state 1. On the host,
  `IND_Jobscript_C.GoBackToJobObjectiveStage - TheStage=5` returned true and
  restored objective 5 / `IND3` state 1. This verifies host-side rewind, not a
  paired retry from the failed state.

  A follow-up isolated Deck test staged the host's failure snapshot with the
  host stopped. Continue loaded `dc795cfb`, with IND at objective 6. Invoking
  `ReloadBecauseOfJobFailure` from that loaded state returned false and left
  the signature at `dc795cfb`. This shows the archived host-only snapshot
  contains the failed state and loads through Continue. It does not prove that
  the exact bundle from the paired run was identical, so transfer, sandbox
  routing or save-selection differences are not ruled out.

  For a resync with an expected signature, the guest keeps adopted files
  pinned until a post-load story signature matches host progress; it marks
  progress resynced only after that check. A mismatch is logged and surfaced
  rather than accepted as a successful catch-up. An initial load with no saved
  host signature is still allowed but explicitly logged as unverified. The
  first paired retry failed while both games were running at roughly 0.6
  updates/s during the transfer; this unusual runtime condition is a possible
  contributor, not an established cause. Both isolated copies' ASIs, INIs and
  SaveGames were restored and verified against the
  `before-fail-retry-20261026-2250` backups. Logs and post-test saves are
  archived under those backups' `after-objective-failure-retry/` directories.
- **Paired save-slot trace and verified reload (2026-10-27).** A controlled
  rerun started with both peers matched at `fa97ef49` (IND objective 5,
  `IND3` state 1). The host's
  `IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression - ObjIdentifier=IND3 ObjState=0`
  advanced IND to objective 6, set `IND3` to state 3, and saved `dc795cfb`.
  The host offered snapshot `ae67fc0a` (11 files, 7,725,789 bytes). On the
  Deck, `ReloadBecauseOfJobFailure` was invoked but returned false. The new
  bounded save-open trace showed the game opening the adopted saves from
  `TheysGone-guest-saves`; after enumerating the files, it opened
  `autosave01.sav` again successfully. At 09:19:10 the asynchronous load
  verifier released the pins and confirmed `dc795cfb`. Final host and guest
  probes both reported `dc795cfb`, and both mission reports showed `IND3`
  state 3. Thus the false function return is not proof that the reload failed;
  the post-load signature check is the reliable result. This demonstrates one
  successful paired failure-state resync, but does not explain the earlier
  slow-transfer failure or establish behavior for every transition.

  Both test units were stopped, and each isolated ASI, INI, SaveGames folder
  and guest sandbox was restored and compared with the
  `before-save-slot-trace-20261027-0904` backup. Final logs, mission reports
  and save artifacts remain under `after-save-slot-trace-20261027-0904/` on
  each machine.

**Tooling fixes found during the run.** `Parameters()` printed Blueprint
locals that lie past `ParmsSize`, which read outside the caller's buffer; it
now stops at the parameter block. `mission-act` gained Name parameters, then
static functions on function libraries (run on the class default object, for
example `BendGameplayStatics.SaveGameOW`) and a post-call parameter line that
shows out values such as `ReasonForFailing`.

## Repeated paired resync attempt blocked at guest startup (2026-10-27, 09:41 CET)

**Build and safety.** `make test` passed (C++ checks and 75 Python tests), and
`make build` produced ASI SHA-256
`4886282040b94cb1c23ff0dba9d296aabc35a14937d8526958ccf5bf5b12bf0e`.
The same build was staged on both isolated clients after creating fresh
rollback copies. Crash-handler and uploader executables remained disabled in
the isolated game copies. No live install or save was accessed.

**Host baseline.** The host loaded the isolated on-foot fixture. Its first menu
row was verified as `CONTINUE`; the in-game Continue command loaded story
signature `fa97ef49` with player health 121.875.

**Guest blocker.** The Deck initially launched with `DISPLAY=:1`, where no
usable X11 socket was available and the ASI did not load. That isolated unit
was stopped. Retrying under the active Desktop Mode display (`:0`) loaded the
ASI and connected its UDP client to the host. The guest downloaded and installed snapshot `cd2ee32d` (7,717,293 bytes). One
Return key was sent to each client only as startup setup, not as a QA action.
Afterwards, `ui-probe` still found no runtime main menu or visible Continue
row, and the guest log said to continue from the main menu to load the
snapshot. No host story mutation was issued, so this is **BLOCKED before a
resync trial**, not a failed trial or another pass.

Both game units were stopped. The isolated ASIs, INIs, SaveGames, guest
sandboxes and CRS settings were restored and compared with the fresh backups.
The host and Deck evidence is archived under
`run1/after-repeat-resync-20261027-0935/`; rollback copies are under
`run1/before-repeat-resync-20261027-0935/`.

**Guest-only UI follow-up.** A separate Deck-only launch on `DISPLAY=:0`
loaded the ASI and showed a viewable `Days Gone` window. The configured
`game_remote.py` input helper accepted one bounded Enter setup action, but a
subsequent `ui-probe` still found only the collapsed title-widget template,
with no runtime main menu or visible Continue row. No host was running and no
story action was issued. That diagnostic was also archived, and the Deck
state was restored and hash-checked against the same backup.

## Independent roaming: native streaming path (2026-10-27)

**Question.** What would an independently roaming second player need beyond
the existing close-range partner and enemy streaming?

**Current production limitations established from source.**

- `FinishEnemyScan` selects already-existing host AI near either player's
  absolute position. It does not request level loading, navigation coverage
  or population simulation around the guest.
- `SpawnProxy` creates a `SwarmerPawn_C`, stops its brain and changes its
  faction. `UpdateGuestProxy` moves it to the guest avatar. This provides an
  AI damage/target stand-in, not a second registered Bend player controller
  and pawn.
- Consequently, passing the existing close-range enemy tests must not be
  described as independent-world simulation or unrestricted free roam.

**Read-only native analysis.** Used the host PC's isolated
`run1/game/BendGame/Binaries/Win64/DaysGone.exe` and retained
`precopy-artifacts/TheysGone-reflection.txt`. The executable SHA-256 matched
the supported build:
`17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`.
Analysis used bounded `objdump` ranges and direct-call references; no game
was started, no binary patched, and no install, save or configuration changed.
All addresses below are RVAs, not portable engine APIs.

| Boundary | Static evidence |
|---|---|
| Reflected `SetStreamingPosition` | Thunk `0x13c8750` decodes world context, one vector and two bools, then calls `0x5bdd70` at `0x13c888a`. |
| Native position setter `0x5bdd70` | Resolves the world, writes one vector to `world+0x32c`, reads `world+0xc38`, and tail-calls `0x2c65b10`. Reflection identifies `WorldComposition` at decimal 3128 (`0xc38`); the vector's field name is not established. |
| Composition adapter `0x2c65b10` | Forwards the position pointer to `0x2c65b30`, sets the third argument to 1 and forwards two flags. |
| Composition update `0x2c65b30` | Reads the first position, updates cached vectors at `composition+0x28` and `+0x34`, can write `world+0x32c`, and invokes `0x2c60250` with one copied vector and output-array addresses `composition+0x68` and `+0x78`. The inspected body does not consume the incoming third argument as a viewpoint count. |
| Selection `0x2c60250` | Clears both output-array counts, reads world-origin X/Y at `world+0xc18/+0xc1c`, iterates tile records and performs distance-to-bounds comparisons using the input position. The full classification and LOD rules remain to be mapped. |
| Application in `0x2c65b30` | Iterates 24-byte records from both outputs and calls `0x2c5fde0` with different load/visibility flags. Do not infer the complete record layout from stride alone. |
| Normal update entry `0x2c65d30` | Iterates entries obtained through engine helpers, accumulates viewpoints and computes their average for origin rebasing. At `0x2c661b3` it passes a viewpoint count with the array pointer to `0x2c65b30`. Exact player inclusion/filtering still requires runtime confirmation. |

`BendStreamingManager` is not the world-tile manager in this path: its
reflected `StreamManager` member and async asset-load functions identify a
different responsibility. Hooking that class based on its name alone would
not address the traced world-composition boundary.

**Implication, not yet a fix.** The traced path has a single-position
selection bottleneck despite its caller's array/count interface. Calling the
position setter once per player is not a two-focus solution: it overwrites
the world's shared position and recomputes classifications. Calling the
selector twice into the same arrays also discards the first result because
the selector clears their counts. A candidate hook must preserve the host's
focus and origin semantics while producing consistent combined tile/LOD
decisions, not merely alternate positions or increase a radius.

**Follow-up status.** The dual-focus hook and paired free-roam tests below
supersede the static investigation's pending hook and startup-validation
gates. Tile streaming, ground collision, regional AI simulation, reconnect,
and reunion were exercised. Navigation parity, gameplay interactions, stable
enemy identity across unload/reload, and full performance/memory profiling
remain separate validation tasks.

## Free roam: dual-focus streaming and regional enemy authority (2026-10-27)

**Result: PASS for separation, guest-region simulation, reunion handover and
death recovery on the isolated host PC / Steam Deck guest fixture.** Opt-in
with `FreeRoam=1` on both peers; protocol v7 at the time.

### Native dual-focus streaming hook

`streaming_hook.cpp` follows on from the static trace above. Build guard:
executable timestamp `0x68754d46`, plus byte checks at every patched site.

- It detours the composition update `0x2c65b30` and redirects the selector
  call whose return address is `0x2c65c60`.
- The replacement selector runs the original `0x2c60250` once for the host's
  position, then once for the second focus into scratch arrays.
- The two selections are merged per tile:
  - a tile is kept if either focus selects it;
  - the finer LOD wins;
  - the one-shot visibility bit `0x100` is preserved;
  - scratch arrays are grown with `FMemory::Realloc` (`0x19740c0`).
- Tile records live at `composition+0x50`, with count at `+0x58`, stride
  `0xe0` and flags at `+0xa0`. The refresh threshold, about 15 m squared, is
  at `+0x60`.
- The selector takes a position relative to the world origin, so the second
  focus is converted from absolute coordinates each tick.
- The merge logic itself is portable (`streaming.hpp`) and unit-tested.

Host-only measurements (debug focus via `stream-focus`):

| Focus | Extra tiles | Loaded levels | Ground at focus |
|---|---|---|---|
| none | 0 | 127 | — |
| 1.2 km west | 43 | 170 | yes, z≈-2985 |
| towards the map centre | 181 | 295 | yes |
| 3 km east / 1.5 km south (off the map) | 0 / 12 | 127–139 | no |

The host's ticks stayed around 0.6–1 ms with the hook active, and there were
no crashes. Clearing the focus returned the host to 127 levels.

### Regional enemy authority

Streaming tiles alone did not populate AI around a distant focus on the host:
about 1 AI near the focus, versus about 15 in the guest's own world. So when
the players are apart, enemy ownership is split by region:

- **Who decides.** The host decides separation, with hysteresis
  (`streaming::NextSeparated`): over 250 m means separated, under 150 m
  means reunited. A lost partner counts as reunited. The decision goes out as
  state flag `kSeparated` (bit 10).
- **While separated.**
  - The host streams only enemies near itself.
  - The guest releases its local AI suppression, so its own game spawns and
    simulates the enemies around it.
  - The guest streams its nearby enemy appearance and poses to the host using
    the existing `EnemyInfoPacket` and `kPoseEnemy` messages. The host renders
    these as poseable replicas; the guest remains authoritative for their
    simulation and health.
  - The host also keeps the guest's region streamed through the hook, for
    terrain and collision.
- **On reunion.** The guest's existing suppression despawns its local
  hostile AI, the host stops accepting guest-region replicas, and the host's
  streamed enemies take over.

Bug found live: `DecodeState` rejects unknown flag bits, so the first paired
run silently dropped every host packet once `kSeparated` was set. The guest
then timed out after 5 s. The flag mask now includes `kSeparated`, the
protocol version was bumped to 7, and a regression test covers both the
round-trip and rejection of unknown bit 11.

### Paired live evidence (host PC, Steam Deck guest, `move-by` relocation)

- **Separation.**
  - At 1200 m and 401 m the host logged "players separated", and kept 43
    extra tiles around the guest.
  - The guest kept receiving 20–24 packets/s, logged "local AI resumed", and
    had 11–15 controlled AI within 150 m.
- **Guest enemies visible on host.**
  - At 401 m, the guest streamed three local AI pawns (wolves and a deer);
    the host created three poseable replicas with 93-bone rigs and applied
    pose frames continuously (about 70–165 applications/s).
  - A controlled guest-side Swarmer spawn also arrived as a host
    `swarmer_horde_c` replica with 136 bones; the host applied about
    190 pose frames/s for four replicas with no rejected packets.
  - Moving the guest away stopped updates; replicas expired after the
    existing 1.5 s timeout. The guest remained their authority.
- **Guest-region combat is live.** A guest left idle 1.2 km away dropped from
  81.9 to 71.9 health, then to -526 within about 66 s, killed by its own
  region's AI. This happened twice; it is game behaviour, not a sync error.
- **Death recovery.**
  - The host logged "partner gone; the host owns all enemies".
  - The guest respawned with world sync about 15 s later and reconnected.
  - It re-suppressed local AI ("the host owns enemies; despawning local
    hostile AI").
- **Reunion.**
  - Walking back in 200 m steps, the host logged "players reunited (1 m)"
    with no flip back. The guest despawned its local AI the same tick.
  - Health stayed 121.9 throughout the final run, which was without god mode.
- **Test-tool artifacts, not co-op faults.**
  - A single 1200 m jump back into terrain the guest had unloaded made the
    game relocate the pawn about 625 m into the air, and it fell to its death.
  - A complex visibility line trace once placed the pawn on geometry it fell
    through, about 9 m.
  - `move-by` now uses a capsule sweep (simple collision, as the pawn uses);
    the final run placed the pawn instantly with no damage.
  - A navmesh projection attempt never resolved in this build and was
    dropped.

### Open limitations

At the time (protocol v7), guest-region enemies were replicas on the host,
with health, AI and combat guest-authoritative; the gradual handoff below
(protocol v8/v9) changed hit routing. The 600–800 ms frame peaks seen while
paired predate free roam and were later largely removed (see "Paired mission
copies, frame peaks and save reloads"). Open items: see
[COOP-ROADMAP.md](COOP-ROADMAP.md).

## Gradual enemy ownership handoff (2026-10-27)

**Result: PASS for protocol-v8 handoff in both directions on the host PC /
Steam Deck guest fixture.** At the time, protocol v9 added a guest-side host
proxy whose retarget and damage path was not paired-validated (see the
2026-10-30 second attempt, also inconclusive). The design follows Multivoid
and SifuCoop: each enemy has one owner at a time, and ownership changes
gradually.

### Design

- **One owner, symmetric hits.** Entity IDs belong to the owner, so each
  side's replicas are only the other side's enemies. The existing `DMEH` hit
  packet now goes to the owner in either direction; the receiver applies
  `ApplyDamage` to its own pawn after a range check (melee 8 m, shots 150 m).
  The host now also accepts guest enemies whenever the guest has
  `SyncEnemies`, not only while separated.
- **Keeping fights.** Every 0.5 s each side records which of its streamed
  enemies target the guest (`GetCurrentTargetPawn`; on the host, the stand-in).
  On a split the host keeps those engaged within 6 s; on a reunion the guest
  does. Kept enemies are always streamed (sorted first, even beyond 80 m),
  and the guest's suppression skips them and defers the crowd/ambient
  despawn until none remain. Release: death, 6 s without targeting the
  guest, or 180 s (`KeepHandedEnemy`).
- **Stand-in rebuilds.** A host teleport rebuilds the avatar, which removes
  the stand-in for about 5–15 s. The first live split therefore kept 0. The
  fix samples engagement continuously and, while the stand-in is absent,
  judges the fight as of its last presence (`FightingAtHandoff`, up to 30 s);
  the calm clock also waits while it is absent.
- **Guest-side host proxy (protocol v9).** While the guest keeps enemies
  through a reunion, it spawns an AI-less pawn at the host avatar and makes
  nearby guest-owned enemies aware of it. `DMPX` strikes are accepted by
  either player's owner. Experimental at the time; see the 2026-10-30
  second attempt.

### Paired live evidence

- **Reunion (guest keeps).** The guest's `spawn-pack` gave 8 Swarmers; the
  host showed 8 replicas. A host hit at 300 m was rejected ("out of range").
  On reunion (101 m) the guest logged "keeping 8 enemies that are fighting
  the guest", despawned only an uninvolved pooled wolf, and deferred the
  generator despawn. A host hit at 100 m applied (160.0 → 141.2). After
  `cleanup`: 8 releases, "ownership handoff complete", then the deferred
  ambient despawn; host replicas expired 1.6 s later.
- **Split (host keeps).** With 8 host Swarmers on the stand-in, three 100 m
  host moves split the players at 312 m: "keeping 6 enemies that are
  fighting the guest (of 8 sources: 0 dead, 2 not)". The rebuilt stand-in
  appeared 5 s later, and the kept Swarmers kept swinging at it, with strikes
  applied on the guest. Two guest `hit-enemy` calls landed on a kept enemy
  (160.0 → 141.2 → 122.5). Host `cleanup` released all 6 and completed the
  handoff; guest replicas expired about 2 s later.
- **Final-build regroup retest (protocol v8).** On 2026-10-27 the guest moved
  away 299 m, spawned 8 Swarmers, then regrouped. It kept 8 of 10 sources
  (the two uninvolved sources were not kept); cleanup released all 8 and
  completed the handoff. A subsequent host hit was correctly rejected at
  292 m. Test logs are archived outside the repo
  (`handoff-*-regroup-final-20261027.log`).
- **Protocol-v9 guest-proxy attempt (inconclusive).** The guest spawned 8
  debug Swarmers, but they never entered the streamed enemy-source list: the
  host received no replicas, and reunion logged `0 sources`. With no kept
  enemies, the guest-side proxy was not exercised; no retarget or host-damage
  result is claimed. A valid retry must first confirm streamed sources and
  host replicas, then keep the guest alive through reunion and verify both
  proxy targeting and a host health change. Logs are archived outside the
  repo (`v9-guest-proxy-attempt-{host,deck}.log`).

### Limitations

`GetCurrentTargetPawn` may not exist on every controller, and such enemies are
never kept; identities are not carried over at release, so the new owner's
own AI takes over. Open items: see [COOP-ROADMAP.md](COOP-ROADMAP.md).

## Story mission catalog (2026-10-27, single PC, read-only)

Goal: map internal mission and job codes to the names the game shows, as
input for per-mission co-op policy ([STORY-COOP.md](STORY-COOP.md)).

**Static pass.** The pak index of the isolated `run1` copy lists every
`<CODE>n-MissionData` asset, the streamed mission sublevels
(`Maps/ORWorld/Missions/Part<n>/<code>…`, usually with a `<CODE>1_Weather`
level) and per-actor cinematic tracks
(`Cinematics/Act<n>/<mission>/<scene>/<actor>`). Pak contents are
Oodle-compressed, so display names are not readable statically.

**Live pass.** `mission-state` gained a catalog section. Backups of the
isolated prefix's `Saved` tree, the INI and ASI (28 files, SHA-256 list) were
taken in `run1/before-catalog-20261027`, the new ASI
(`e18956ba…7d8a`) was staged only in `run1`, and the copy was started with
`launch-host-test.sh` as a transient unit. At the title menu (no gameplay
pawn, `active=0`) `mission-state` wrote the catalog: 203 jobs and 118
missions. `BendGameMission.GetMissionDataFromIDNew(0..255)` returned all
story missions except `WBB1-MissionData` (found by scanning loaded
`BendMissionData`). The game was stopped, the backup restored, and every
hash verified. Output is archived in `run1/logs/catalog-20261027/`.

Findings:

- `BendMissionData.MissionNameText` and `BendJobData.JobNameText` hold the
  English display names; objective texts name the companions ("Ride With
  Boozer to Crazy Willie's", "Get Lisa to Your Bike", "Protect Rikki").
- `MissionsAct` 2–7 is the story episode (`IND` act 2 matched the story
  signature's episode 2). `GetChapterNameFromEpisode`: 2 "The Drifter
  Road", 3 "Wings Of Angels", 4 "A Camper's Life", 5 "The Forsaken",
  6 "Lost Life", 7 "Rest In Peace". Act 12 is post-credits, 17 the E3 demo,
  18 DLC challenges and test missions.
- Several walkthrough-based inferences were wrong (for example `OBR` is
  *I Say We Head North*, not *We'll Make It Quick*; `BMB` is the latter).
- `BendGameMission.ActiveMissionData` and `CurrentTrackedMission` were null
  at the title menu; reading them during a mission is still untested.

### Active mission and passenger seat (2026-10-27, single PC)

Same backup, staging and restore procedure (`run1/before-policy-20261027`,
28 files). After Enter on the title splash and `continue-title`, the pawn
loaded (`playerHealth=121.875`) with no story mission running:
`status` reported `mission='' missionFlags=0x000`. `mission-act
"BendGameMission.StartMissionFromID - MissionID=3 OnlyLoadIfUnlocked=0"`
restarted the completed *I Say We Head North*; 0.6 s later the log read
`mission: active 'OBR' (policy flags 0x023); passenger seat reserved for the
story`, and the OBR intro cutscene with Boozer was on screen. The game was
stopped, the backup restored and all hashes verified; the log, catalog and
screenshot are in `run1/logs/policy-20261027/`.

Not tested: no partner was connected, so the cleared `kAcceptPassengers` bit,
the hidden prompt and the forced dismount were not observed; the mission was
not completed, so returning to `mission=''` afterwards was not observed.

### Passenger seat with a simulated partner (2026-10-27, single PC)

Backup in `run1/before-onepc-seat-20261027` (28 files); the isolated INI was
pointed at `fake_peer.py --speed 0` on `127.0.0.1:27778`, and the PR build
(`172aefb7…7dac`) staged. The fake peer logged the game's state flags
(`kAcceptPassengers` is bit 32):

| Moment | Game log | Flags seen by the peer | Seat offered |
|---|---|---|---|
| Gameplay, no mission | `mission='' missionFlags=0x000` | 737 | yes |
| `StartMissionFromID` 3 | `mission: active 'OBR' (policy flags 0x023)` | 709 | **no** |
| `FinishEndingMission` | `mission: active 'OBT' (policy flags 0x001)` (chained) | 739 | yes |

During `OBR` the screen showed Deacon riding behind Boozer, the case the
pillion flag describes. `StartEndingMission` alone did not end the mission.
The game was stopped, the backup and INI restored and every hash verified;
the game log, peer log and screenshot are in `run1/logs/onepc-seat-20261027/`.

Not tested: the guest-side reaction (hidden *Ride with* prompt, forced
dismount) needs a second game; it uses the existing permission-removal path.

### Passenger seat in a paired session on one PC (2026-10-28)

Two games on the host PC, each a disposable reflink clone of `run1` in its own
headless gamescope (`tools/lab/lab.sh`, introduced with the test lab). The
host used the desktop Steam client; the guest ran in a bubblewrap sandbox
with a second Steam client signed in to another account. They paired over
loopback UDP (`127.0.0.1:27777` / `27778`) and each showed the other's
avatar. This build adds a guest-side log line when the partner's seat offer
changes.

1. Guest log on connect: `passenger: partner offers the passenger seat`.
2. Host mounted its bike (`E`); the guest saw **Ride with Host**, held F9 and
   logged `passenger: boarded using socket SOCKET_PassengerSeat`.
3. Host `StartMissionFromID` 3 (*I Say We Head North*): host
   `09:13:01.942 mission: active 'OBR' (policy flags 0x023)`; guest
   `09:13:01.944 passenger: partner no longer offers the passenger seat` and
   `09:13:01.951 passenger: dismounted; native body, movement, collision, and
   saving restored`. The dismount followed the withdrawn offer, before any
   cutscene moved the host.
4. Guest F9 during the mission: `passenger: boarding prerequisites not
   satisfied`.

**Side finding: the guest reloads the host's mission-start save.** Starting
the mission made the host write its mission-start save (`story: saved
progress aace70ce`). Six seconds later the guest logged `host progress
aace70ce differs from ours fa97ef49; fetching the host's save`, reloaded,
and reported `mission: active 'OBR'`. *Correction (2026-10-29):* the
screenshots taken as the guest's were captures of the host, and later paired
runs showed that the mission does not start on the guest (no mission script;
its start fade stays black). There is no second copy of the mission. Logs and
screenshots are archived outside the repo (`<archive>/paired-seat-20261028/`).

Not tested: a mission whose pillion character joins mid-mission (Lisa in
`RBC`), the guest-side policy (the guest applied the same flags, but only the
driver's matter for the seat).

## Stealth missions and the partner stand-in (2026-10-28, paired, one PC)

Question: does the host's hidden partner stand-in alert enemies in stealth
missions? Every 0.5 s the host calls `SetAwarenessOfPawn(stand-in, 1)` and
`SetFactionValueOfPawn` for streamed hostile AI within 40 m that is nearer
the partner than the host, whether or not anyone has been seen.

Setup: lab pair (host on the desktop Steam, guest in the sandbox Steam
account, UDP over loopback), fresh clones per run. The host started `AON1`
(*I Kept My Name*, Ripper compound, detection fails the checkpoint) with
`StartMissionFromID 59`; the guest followed through the mission-start save
and stood about 3 m from the host. Neither player moved after the escape
began.

| Run | Build | Rippers streamed | Reports with Rippers targeting the partner |
|---|---|---|---|
| Control | main (`0192238c…a933`) | 13 | 10 of 10, each `13 living streamed enemies target the partner 9, the local player 0` |
| Fix | stealth rule (`c8c59a14…2caa`) | 13 | 0 of 9, each `target the partner 0`, with `225 awareness updates for the partner withheld from enemies that are not fighting` |

In the control run nine Rippers hunted the invisible stand-in for over a
minute although nobody had been seen. Within that window neither player left
the starting room, and the host's checkpoint did not reload. With the fix,
enemies in `kMissionStealth` missions are only told about the stand-in once
they already have a target. Logs and screenshots are archived outside the
repo (`<archive>/stealth-control-20261028/`, `<archive>/stealth-fix-20261028/`).

Not tested: a full mission failure caused by the stand-in (the control run
shows alerted enemies, not the fail screen); enemies that are already
fighting picking the partner as a target in a stealth mission; the enemies'
native sight of the stand-in, which the fix does not change.

### Partner avatar during mission cutscenes (2026-10-28, paired, one PC; inconclusive)

INCONCLUSIVE: all twelve intro-cutscene screenshot pairs captured the host
(see "Lab corrections" below), so they say nothing about the guest's view.
The mod does not hide the partner avatar during cinematics; whether it shows
in a cutscene remains untested.

## Paired mission copies, frame peaks and save reloads (2026-10-28/29, paired, one PC)

Lab pair (host on the desktop Steam account, guest in the sandboxed second
account, UDP over loopback). The host started `OBR` with
`StartMissionFromID 3`; the guest followed through the mission-start save.
With `DebugTools=1` both games logged `mission progress:` lines (checkpoint
and objective states). Ten screenshot pairs were taken 45 s apart.

**Full object scans froze the game.** A first version of the progress log
fell back to `FindInstance("BendMissionScriptActor")`, a scan of every
object, once a second whenever `ActiveMissionScript` was empty. On the build
before #15 the host's tick mean went from 4–7 ms to about 1.9 s (0.5
updates/s) as soon as the mission started, and the mission never ran: one
full scan, with `IsLive` → `Readable` → `VirtualQuery` per object, cost about
1.8–2 s under Proton. The fallback was removed.

**Frame peaks (gap 4).** The same logs showed a recurring 610–645 ms peak in
almost every 5 s window (45 of 55 windows in the 2026-10-28 passenger run).
With #15 (`ReadableRegionCache`) and #17 the 2026-10-29 run had one window at
or above 500 ms out of 120 on the host and none of 107 on the guest; most
peaked below 100 ms.

**Endless reload of an adopted save.** In one run the guest adopted the
host's mission-start save, but each in-place `ReloadBecauseOfJobFailure`
loaded its older checkpoint (`fa97ef49`, not the host's `aace70ce`), and it
retried every 30 s for 20 minutes. With the new limit the guest logged
`3 in-place reloads did not load the host's progress; stopped retrying`.

**Mission copies (2026-10-29 run, current build).** The host's `OBR` ran
on its own: `Obj_1` 0 → 1 → 2 and `Obj_2` 0 → 1 within two minutes, ending
at the roadblock. The guest verified the host's progress `aace70ce` and
reported `mission: active 'OBR'` 18 s after the host, and its mod ticked at
about 60/s, but every guest screenshot was the same black frame and the
guest logged no mission progress (`ActiveMissionScript` empty). The two
copies were therefore not in step; why the guest stays black is not yet
known.

**Lab corrections.** Until this run, the lab's guest screenshots were
captures of the host (`gamescopectl` reads `GAMESCOPE_WAYLAND_DISPLAY`), and
after a reboot the desktop Steam client signed in to the sandbox's account,
which left the host without Continue; both are fixed in `tools/lab/lab.sh`.
Logs and screenshots are archived outside the repo (`sync-20261028-1139/`,
`sync-20261029-2054/`, `reload-loop-20261028/`).

## Partner on the minimap and world map (2026-10-29, paired, one PC)

`minimap-probe` lists every `MiniMapLocationComponent`. The minimap and map
draw `MapLocation` objects (`MapLocationMgr.GetMiniMapLocations`), one per
registered component, using `MapLocation.IconTexture()` and `Position()`.
The player's bike uses icon `MAP_bike`, location type 1, display rule 0.

The partner marker is a spawned native `MapLocationActor`, configured before
`FinishSpawningActor`: icon `RADAR_player_on_foot` (found loaded), location
type 1, display rule 0, edge display 1. Its `MapLocation` was registered and
in the minimap list (`displayOnMinimap=1`, `IconTexture()` correct), but
`Position()` stayed (0,0,0): the actor has no root component, so moving it
does nothing and `bGetPositionFromOwner` reads the origin. With that flag off
and the component's `Position` written every tick, `Position()` followed the
partner on both games (guest marker at the host's exact coordinates).

- World map, partners 280 m apart: the host's map showed the partner icon (a
  white-and-black triangle) at the partner's offset.
- Minimap, partners 35 m apart: with `PartnerMarker=1` the host's minimap
  showed an extra triangle at the partner's offset; with `PartnerMarker=0`
  it did not. On the guest the host's marker overlapped the guest's own bike
  icon, so it was not separately visible.
- The colour tint (`MinimapColor`, `MarkerColor`) is not applied to this
  icon; the partner triangle resembles the game's player icons.

Archives (`map-*`, `mm-off-*`, `mm-on-*`) are kept outside the repo.

## Host's story companion on the guest (2026-10-29/30, paired, one PC)

The host's enemy scan now also streams pawns whose controller is a
`BendBuddyController` (`BuddyController_C`; Boozer is `BoozerPawn_C`, a
`BendAIPawn`), marked friendly in `DMEN` (version 2, `flags` bit 0). Friendly
sources are excluded from the stand-in aggro loop, the 15 s target report,
ownership handoff and incoming guest hits; friendly replicas are skipped by
the guest's shot and melee tests.

In `OBR` the host logged `streaming companion BoozerPawn_C_0` once Boozer
spawned after the intro. The guest's first replica attempt failed because
Boozer's meshes are not loaded on a game that does not run the mission
(`replica 1 skipped; .../boozer_up_thermal_burned_full... is not loaded`).
The guest now requests missing meshes through
`BendStreamingManager.Get().RequestAsyncLoadBPCallback(TAssetPtr, delegate)`
(TAssetPtr: weak pointer, tag, path string; 32 bytes) and rebuilds a replica
that was built without some parts once they have loaded: `replica 1
boozer_head_boozer with 486 bones and 1 parts; rebuilt once the rest has
loaded`, then `... and 3 parts` 5 s later.

With the guest teleported to the host (F7) and its camera turned to the
replica (`look-companion`), the guest's screenshot showed a Boozer-shaped
figure walking 12 m away at Boozer's position; the host's screenshot showed
Boozer at the same spot. The replica rendered grey and blue, not textured.

Materials and Boozer's bike: see "Companion materials on the guest" and
"Companion vehicles on the guest" below. Archives (`buddy-*`) are kept outside
the repo.

## Time and weather during host missions (2026-10-29, paired, one PC)

Time and weather sync used to pause while either game was in a mission. The
guest never runs the host's mission, so the host now keeps sending during
missions (pausing only for cinematics), and the guest applies them unless it
runs a mission script or a cinematic itself. During `OBR` the guest went to
the host's 12.5 h. The mission's fog did not follow: the host's
`WorldWeather` stayed 0 (clear); the fog comes from the mission's weather
sublevel (`OBR1_Weather`), which is streamed on the guest in "Host mission
weather on the guest" below.

## Protocol-v9 guest-side proxy, second attempt (2026-10-30, paired, one PC; inconclusive)

Lab pair with `FreeRoam=1` on both games. The guest moved about 350 m away
(both logged `regions split`), started a debug session, enabled god mode and
spawned a pack: this time the guest streamed its 8 swarmers (`streaming 8
local AI pawns`) and the host showed 8 replicas, which the first attempt never
reached. Moving the guest back to about 26 m from the host merged the regions;
the guest created its stand-in for the host (`partner stand-in
SwarmerPawn_C_24 ...`). Over the next three minutes, with the guest moved
35 m and then about 146 m from the host (still merged), every 15 s report
read `8 living streamed enemies target the partner 0, the local player 8`,
and the host's health stayed 121.875.

Likely reason: the pack consists of debug-spawned pawns owned by the guest's
debug session, which may stay locked on the local player, so the stand-in is
never chosen. A valid test needs naturally spawned enemies that the guest owns
and that are fighting it at the regroup. Logs are archived outside the repo
(`v9proxy-20261030/`).

## Host mission on the guest, flashbacks and a marker crash (2026-10-30, paired, one PC)

Protocol v10 adds one byte to the state packet: the `MissionID` of the story
mission the sender's game runs (0 without a running mission script). Each
game resolves the partner's mission with its own
`BendGameMission.GetMissionDataFromIDNew` and applies the policy table.
While either game runs a flashback mission (`kMissionFlashback`), the partner
avatar and its map marker are hidden.

The host started `WNG` (*What's a Nice Girl*, ID 9, a flashback) with
`StartMissionFromID`:

- The first run crashed the host's game about 2 s after the start, right
  after the host travelled into the flashback and the mod destroyed the
  partner's map marker (`map marker: partner marker removed (partner
  unavailable)`). A control run with the previous build, and a run of the new
  build with `PartnerMarker=0` on the host, did not crash. The marker is now
  hidden with `SetVisibility(false, false)` and kept until the world goes.
- With that change and the marker on: no crash. The host logged `mission:
  active 'WNG'` and `avatar: partner hidden (flashback mission)`; the guest
  logged `mission: partner runs 'WNG' (id 9, policy flags 0x042)`, lifted
  the stuck fade, and hid the host's avatar.

Not tested: that the hidden avatar shows again after the flashback ends.

## Host mission weather on the guest (2026-10-30, paired, one PC)

`level-probe --arg obr` during the host's `OBR` showed the same
`LevelStreamingKismet` entries in both games; on the host
`/Game/maps/ORWorld/Missions/Part1/obr/OBR1_Weather` was loaded and visible,
on the guest not loaded. Setting `bShouldBeLoaded`/`bShouldBeVisible` on the
guest's entry did nothing in 110 s. `GameplayStatics.PerformActionOnStreamingLevels`
(a Bend addition, not latent) loaded it: `streaming the partner's mission
weather .../OBR1_Weather (ok)`, then `loaded=1 visible=1`.

The weather level alone turned the guest's view nearly white: the guest kept
the host's synced `WorldWeather` 0 (clear) while the host's mission uses its
`TempDefaultWeather` (4). With the guest applying the mission's preset while
the level is streamed (`world sync: weather 0 -> 4`), the guest's screenshot
showed the same dark, misty overcast as the host's.

The level is released with `ClearActionOnStreamingLevels` when the host's
mission changes or ends; that release was not observed in this run.

## Region transition and the guest's mission state (2026-10-30, paired, one PC)

The host started `RNA1` (*Riding Nomad Again*, ID 70) out of order from the
lab's act-2 save.

1. Following the host's mission-start save put the guest at the mission's
   staging point (about (249658, 234496)), 4.2 km from the host's gameplay
   start. The post-load teleport fired while the host was still in its intro
   cinematic; it now waits until the host sends world state again (the host
   sends none during cinematics).
2. A later F7 teleport across 1.1 km dropped the guest far below the host
   (z -17243 against -1669): the ground there was not loaded. Long teleports
   (over 200 m) now hold the player at the destination until a capsule sweep
   finds ground, as `move-by` does: `holding 1143 m away until the ground
   there loads`, `placed on ground z=-1759 after 2.5 s`.
3. The start fade turned black after the post-load check; it is now watched
   once a second and lifted after 5 s (follower only: the local mission must
   be the one the partner runs).
4. 1.5 s after the teleport the game replaced the guest's pawn and respawned
   it at the staging point. Because the guest's game treats the host's
   mission as active (failure zones, staging point) without running it, the
   guest now defers story resync while the host runs a story mission
   (`story: waiting for the host to finish mission 'RNA1' before syncing`)
   and catches up at the host's first save after it.
5. With resync deferred, the guest stayed on its own act-2 save; the F7
   teleport into the Lost Lake encampment was still followed by a respawn at
   the guest's save position. That act-2 save has not unlocked Lost Lake, so
   this is most likely the game resetting a player in a locked region, an
   artefact of starting `RNA1` out of order. Region transitions need a test
   save that has reached them.

## Companion materials on the guest (2026-10-30, paired, one PC)

Follow-up to "Host's story companion on the guest". The host's Boozer
renders with runtime `MaterialInstanceDynamic`s; the new `DMMT` datagram
(own version 1, every 2 s per streamed companion mesh) carries, per slot, the
asset behind each instance (`Parent`, walked up to the first asset) and up to
two of its scalar overrides. `material-probe` lists each slot on both games.

- Host, `OBR`: every Boozer slot is a dynamic instance with `HC_ON=0`
  (the hands also have `wrinkleInfR1=1.88 wrinkleInfG1=1.88`), for example
  `boozer_up_thermal_burned_full` → `mi_boozer_thermal_burnt`.
  `FScalarParameterValue` is 0x20 bytes in this build; the first probe read
  it with a 28-byte stride and printed garbage entries (`<bad-name>`).
- Setting only the asset materials on the guest textured the head and
  pants, but the thermal shirt stayed invisible, so the head floated above
  the legs. With a dynamic instance per slot and the host's `HC_ON=0`, the
  guest's crops (`buddy-20261030-1736`, `g1.png`) showed the shirt.
- The hand materials have 99-character paths (`.../hand/mi_boozer_hand_burnt_not_bloody...`)
  and were dropped by the 96-byte slot limit; it is now 120 bytes (packet
  1,416 bytes).
- One run (`buddy-20261030-1744`) built the replica with only the head, and
  it was never rebuilt: the loaded meshes were apparently collected before the
  1 s completeness check, and assets were requested only once. Requests are
  now repeated after 10 s and the replica is rebuilt in the same tick the
  meshes are found. In `buddy-20261030-1752` the hand material was requested
  twice (10 s apart) before it stayed loaded. All four meshes were built with the host's
  materials (`companion replica materials applied (4 meshes)`). Three guest
  crops show Boozer fully textured: shirt, burnt hands, pants and boots.

Not tested: other companions, Boozer's bike, a two-PC run.

## Companion vehicles on the guest (2026-10-30, paired, one PC)

`vehicle-probe` (all live `VehiclePawn`s with their parts). In free roam
the only live vehicle is the player's own bike. In `OBR` the host gets
`BP_bike03Boozers_C` (`/Game/Vehicles/Bikes/BP_bike03Boozers.BP_bike03Boozers_C`):
Boozer drives and the host rides as a passenger, so the host's
`GetVehicle` (its "local bike") becomes Boozer's bike for about a minute.
Later the bike is parked 1 m from the host. It has 20 mesh components:
skeletal parts on sockets, parts that share the chassis skeleton, and static
wheels.

`spawn-actor` with that class on the guest (`spawn-20261030-2320`) built
the bike with the same 20 mesh components, fully textured. The guest's own
bike did not change. With physics off it hovered at the spawn height, and a
marker icon shows above it, as on the host's real bike.

`DMVH` (own version 1) streams every vehicle near the host except its own
bike; the guest spawns the class and interpolates the transform.
`vreplica-20261030-2332` and `-2338`:

- The host logged `vehicles: streaming BP_bike03Boozers_C_0` when Boozer's
  bike appeared, and the guest logged `vehicles: replica 1 is a
  BP_bike03Boozers_C` 0.1 s later.
- While the host rode on Boozer's bike, the guest did not clone its own
  bike there. The clone came back when the host dismounted, at the host's
  parked bike.
- One guest frame during the ride shows Boozer and the host on the bike,
  driving off across a bridge.
- Three guest frames after parking show Boozer's bike standing on the road
  next to the host, as in the host's frame.

Not tested: whether the guest can interact with the replica (ride prompt),
mission trucks, frame time with several vehicles, two PCs.

## Co-op review scenarios (2026-10-31, paired, one PC)

Two real games on the host PC, disposable `host`/`guest` reflink clones of
`run1` created by `pair.sh`, loopback UDP, `HostSave=1`, `FreeRoam=1` (base
INI). Both ran ASI `49b4311d…f9144`, the shared-pause build. Scripts, logs and
screenshots are archived outside the repo (`review-20261031-2337/`,
`review2-20261031-2350/`). This is **not** a separate-PC or Steam test.

| Scenario | Evidence | Result |
|---|---|---|
| Host time skip (`time-shift`, sleep analog) | Host `23:40:48.382` time 10.970 → 16.970; guest `23:40:49.000` world sync 10.971 → 16.972 | Pass |
| 16 debug enemies at the host | Host `23:40:56.967` streaming 16 local AI pawns; guest created 16 replicas; tick peaks 23–30 ms | Pass (debug cap is 16; no horde) |
| Host checkpoint reload (`reload-save`) | Host `23:42:33.287` `ReloadBecauseOfJobFailure invoked=1 returned=0`; no reload followed on either side | Inconclusive; host reload untested |
| Guest game killed (SIGKILL) | Host `23:43:55.035` marker hidden, stand-in removed; `sha256sum` of the guest's real `.sav` files identical before, after crash and at the end | Pass |
| Guest rejoins after the crash | Host `23:45:41.299` peer connected; guest adopted the host save, first load `ced003fb` ≠ `fa97ef49`, one retry, `23:47:06.115` verified `fa97ef49`, `23:47:12.956` moved to the host | Pass, with one reload retry |
| Host game killed | Guest `23:48:25.387` Host disconnected; local AI resumed (20 spawn areas, 7 crowd generators); own time/weather restored; Escape `23:48:45.370` `paused=1 managed=0` | Pass. The guest's saves stay in the sandbox until restart, with no in-game notice |
| Passenger | Run 2: `23:54:13.787` boarded on `SOCKET_PassengerSeat`; `23:54:25.244` dismounted, body, movement, collision and saving restored. Run 1's attempt pressed F9 6 s before the host's bike was streamed and was refused | Pass |
| Host 1.5 km jump (`move-by "1500 0"`) | `23:54:45.382` gave up, no ground at the destination | Not run; earlier 1.2 km free-roam tests remain the evidence |
| Guest teleport (F7) | `23:55:12.420` teleported; positions within ~1.5 m | Pass |

No `FATAL` lines in any log. The only errors were the `continue-title`
retries that `lab.sh enter` makes while the splash loads.

Game files: the host install and `run1` share `DaysGone.exe` SHA-256
`17c2fca0…37730b3`, Steam build 19221447 (Patch 1.13, 21 July 2025,
[SteamDB](https://steamdb.info/patchnotes/19221447/)), depot `1259421` only
(no DLC), one 30.7 GB `BendGame-WindowsNoEditor.pak` plus the branding pak.
The April 2025 *Remastered* update was build 18212596 (Patch 1.08); Steam's
`Classic` beta branch is Patch 1.07
([Bend](https://support.bendstudio.com/hc/en-us/articles/45621253674771-Steam-Beta-Branch-Option)).

## Native host load and fast travel (2026-11-01, paired, one PC)

Two real games on the host PC, disposable `host`/`guest` reflink clones of
`run1`, loopback UDP, `HostSave=1`, `FreeRoam=1`; both ran ASI
`49b4311d…f9144`. This was a one-PC lab run, not a separate-PC or Steam test.
Full logs are archived outside the repo (`travel-load-20261101/`).

| Scenario | Evidence | Result |
|---|---|---|
| Load an older host autosave from the native pause menu | At 09:07 the host loaded the Oct 24 autosave from the Load Game screen. Host world sync resumed at 09:08:02 (`time=10.377`); the guest restored local time `18.930 -> 10.386`. The host's position changed from `(-1445 -236761 440)` to `(-29960 -205984 -9908)`. The partner marker hid at 09:07:57 and returned at 09:08:07; the guest continued reporting the host, with no disconnect | Pass for session continuity, clock sync and marker rebuild; death and changed-story reloads not tested |
| Host fast travel to O'Leary Mountain Safehouse | At 09:10:58 the host synced at `time=12.356`, rebuilt its avatar, and hid/showed the partner marker (09:10:58–09:11:03). The guest synced `11.550 -> 12.356` at 09:10:58. The host arrived at `(2002 -239652 421)` while the guest remained at `(-30177 -205938 -9854)`, about 466 m horizontally away | Pass for host travel and time sync; guest did not teleport |
| Safehouse sleep | The host arrived at the camp and was navigated around its structures, but the bedroll interaction was not reached or activated | Not tested here; see "Death, sleep and travel follow-up" |
| Host death | No death was triggered in this run | Not tested here; see "Death, sleep and travel follow-up" |

After fast travel, the guest continued receiving host positions as the host
moved around the camp. The travel itself showed normal update timing afterward
(about 1.1–1.2 ms mean, 22.6–23.2 ms peak in the sampled intervals); this
does not validate streaming ownership handoff at the resulting separation.
The host did not carry the guest to the destination, so regrouping remains a
player-facing gap. The base isolated game executable and `.sav` hashes matched
before and after the run; both disposable clones were stopped and destroyed.

## Death, sleep and travel follow-up (2026-11-01, paired, one PC)

Two real games on the host PC used disposable clones of `run1`, loopback UDP,
`HostSave=1`, `FreeRoam=1` and ASI SHA-256
`49b4311def3b59db7e04ac0d6e869a4695252603b9317248f9989d970b3f9144`. Logs,
screenshots and setup scripts are archived outside the repo
(`death-sleep-20261101-t1/`, `death-confirm-20261101/`). These are not two-PC
or Steam-transport tests.

| Scenario | Evidence | Result |
|---|---|---|
| Host death | In the confirmation run, 16 debug-spawned swarmers attacked. Host health was `121.875` at 12:40:19.704 and `0.000` at 12:40:20.220; the debug session automatically cleaned up and restored saving. The host pawn disappeared at 12:40:21.659, a new pawn appeared at 12:40:26.732 and health was `121.875` at 12:40:39.332. On the guest, the marker hid at 12:40:21.688 and returned at 12:40:27.074; later host movement was received | Pass for this debug-enemy death/respawn and session continuity |
| Death clock | While the host pawn was absent, the guest restored its local time `11.630 -> 10.386` at 12:40:22.005; it recaptured local time/weather as host sync resumed at 12:40:27.073. An earlier low-health reload also briefly restored local time before resync | Visible time discontinuities are possible during host reload |
| Host and guest fast travel | At 11:41:37 host travel split the players at 446 m; host `stream-probe` reported the guest focus active, and the guest resumed local AI generators. Guest fast travel reunited them at 45 m at 12:16:33; the host focus became inactive. Guest time was corrected `9.228 -> 8.451` to the host at 12:16:32 | Split/merge transitions observed; no guest-owned enemies were retained or fought |
| Host sleep | The host used the O'Leary bed while the guest remained at its original location. Host time advanced `1.982 -> 7.013` between 12:12:52 and 12:12:56; guest corrections reached `6.496 -> 7.013` at 12:12:57. Both continued reporting the partner afterward | Pass for host sleep and guest clock in this separated run |
| Guest sleep | Two connected attempts showed the bed prompt and interaction progress, but no sleep animation or time advance. After the host stopped, the same guest used the bed: screenshots show the sleep animation and the map clock changing from 10:30 AM to 6:10 PM | Connected behavior needs investigation; time and exact position differed in the disconnected comparison |
| Indoor teleport | Guest F7 at 12:17:17, with the host beside the bed, placed the guest among ceiling supports; the host screenshot showed the guest's feet through the ceiling. Moving the host into open floor and retrying F7 recovered the guest | Unsafe placement observed once |
| Tutorial pause | With the host's native “Fight or Flight” tutorial displayed, `time-probe` at 12:39:18 reported host `paused=1`, `native-menu=0`, `local=0`, `peer=0`, while the guest reported `paused=0`. After dismissing the tutorial, the host reported `paused=0` | A tutorial can pause one side outside the shared-menu vote |

Both guest save guards reported active. In each run, both copies of the 11
guest real `.sav` files matched the isolated base's originals, including after
the guest's disconnected sleep. Restored base ASI, INI and `Saved` tree;
executable and file manifests verified; all four clones destroyed. Not tested:
guest death, natural guest-owned enemy combat, mission-time sleep/death, and
separate-PC behavior.

## Join block, no-INI v12 join and native PLAYER SETTINGS (2026-11-06, one PC paired, UDP)

- **Build:** mod commit `86564ad` (protocol v12; ASI SHA-256 `970f85d7…`), game build 19221447.
- **Setup:** two reflink lab clones on the host PC, guest under the sandbox
  Steam account. Each clone's old `TheysGone.ini` was deleted; the lab wrote
  only `Transport=udp`, `PeerHost`, `Port`, `PeerPort`, `PlayerName` and
  `DebugTools=1`. Scenario B added `DebugFailSaveGuard=1` on the guest.
- **Steps:** B: host into gameplay, guest started and auto-joined. A: same
  without the switch, then 150 s of play. In A the host then opened pause →
  CO-OP → PLAYER SETTINGS, cycled JACKET, pressed FRIENDLY FIRE three times,
  went BACK and chose TELEPORT TO PARTNER, then closed the pause menu.
- **Result:** PASS for every check below.
- **Observed:**
  - B: 3 ms after `peer Host … connected` the guest logged `save guard:
    sandbox unavailable; leaving the session so your real saves are not
    written`, then `session event: Join blocked: save sandbox failed`. It never
    requested the host's save, so its title menu had no Continue. The host
    logged `Guest disconnected`. The HUD notice failed at the title screen
    (`native ui: cannot display session notification; HUD unavailable`).
  - A: both logged `starting (protocol v12)` and `objective sync: enabled when
    hosting` with no such INI key. The guest enabled the sandbox right after
    the host's first packet, adopted snapshot `57b07cba` (11 files, 7,713,260
    bytes), reloaded and logged `verified loaded host progress fa97ef49`;
    story signatures then matched. All guest writes went to the sandbox.
  - PLAYER SETTINGS rendered in the pause menu with values in the labels.
    JACKET cycled to CRIMSON: the host's jacket turned red, the INI gained
    `JacketColor=1`, and the guest logged `appearance: deacon_up_standard
    palette=Crimson` for the partner at the same second. FRIENDLY FIRE went
    OFF → PRESS AGAIN TO ENABLE → ON - LETHAL (status: `Partner has not
    enabled friendly fire`) → OFF. TELEPORT TO PARTNER closed the CO-OP page
    and logged `teleported to partner Guest` after the pause menu closed.
- **Derived:** the join block and host-decided options work on one PC over
  UDP, and a player needs no INI beyond the LAN pairing keys. The native page
  replaces the F8 overlay for these rows. At the title screen the block is
  visible only in the CO-OP lobby log and status, not as a HUD notice.
- **Unknown:** the title-menu PLAYER SETTINGS page, the "sandbox stays active"
  notice on leaving, F9 / View+X, the guest-side page, gamepad navigation, the
  Steam transport and two-PC behavior.
- **Cleanup:** both clones destroyed; base saves hashed before, after and at
  the end, unchanged. Logs and screenshots archived outside the repo
  (`<archive>/v12-native-20261106T180216/`).

## Title-menu settings, F9 boarding and the leave notice (2026-11-06, one PC paired, UDP)

- **Build:** run 1 used the ASI from the previous entry (`970f85d7…`); run 2
  used the fixes below (ASI SHA-256 `2b99580e…`), game build 19221447.
- **Setup:** as in the previous entry: fresh reflink clones, no INI beyond the
  LAN pairing keys and `DebugTools=1`, guest under the sandbox Steam account.
- **Steps:** host at the title screen: CO-OP → PLAYER SETTINGS, select
  TROUSERS twice. Both into gameplay; host holds E to mount the bike, guest
  holds F9. Guest: pause → CO-OP, open PLAYER SETTINGS, BACK, then LEAVE
  SESSION. Run 2 repeated the title-menu and leave steps.
- **Result:** run 1 PASS for the title page, F9 and the guest page; two bugs
  found. Run 2 PASS for both fixes.
- **Observed:**
  - The title CO-OP lobby page listed START GAME | CLOSE SESSION | PLAYER
    SETTINGS | BACK. PLAYER SETTINGS had no FRIENDLY FIRE row outside
    gameplay. TROUSERS went ORIGINAL → CRIMSON → OCEAN and the INI gained
    `TrousersColor=1`, then `2`; the guest logged
    `deacon_lo_standard_jeans palette=Ocean` for the partner on joining.
  - Bug 1 (run 1): after each change the title highlight was drawn on JACKET
    while the cursor stayed on TROUSERS (the next press changed TROUSERS
    again). The reflection dump shows the title widget's
    `SetCursorPosition(Position, CallFunc_NotEqual_IntInt_ReturnValue)`, so
    restoring the same position after the label refresh does not redraw. The
    pause menu was not affected. Fix: step the cursor off the row and back.
    Run 2: the highlight stayed on `TROUSERS: CRIMSON`.
  - F9: `passenger: boarded using socket SOCKET_PassengerSeat`; the guest
    screenshot shows it seated behind the host.
  - The guest's pause CO-OP page listed LEAVE SESSION | TELEPORT TO PARTNER |
    PLAYER SETTINGS | BACK; its PLAYER SETTINGS page had `FRIENDLY FIRE: OFF`.
  - Bug 2 (run 1): LEAVE SESSION logged `save guard: left the session; the
    sandbox stays active until restart`, but the HUD notice was raised while
    the pause menu was open and had expired when it closed; nothing was
    visible. Fix: send it as a session event. Run 2: `session event: Saves stay
    in the co-op sandbox until you restart` appeared in the CO-OP status log
    right after leaving.
- **Derived:** the native settings page works in both menus. Session events
  raised while a menu is open are shown only in that menu's log, not later on
  the HUD.
- **Unknown:** gamepad navigation (the lab sends keyboard input only), the
  Steam transport and two-PC behavior.
- **Cleanup:** clones destroyed; base saves hashed before and after both runs,
  unchanged. Archives: `<archive>/v12-ui2-20261106T193522/` and
  `<archive>/v12-ui2b-20261106T194744/`.

## Two-PC Steam session without an INI (2026-11-06, two PCs, Steam)

- **Build:** run 1 ASI `2b99580e…`, run 2 `ff0d662a…` (the teleport and
  wording fixes below), protocol v12, game build 19221447 on both.
- **Setup:** host on the host PC (desktop Steam account), guest on the Steam
  Deck (its own account), real installs. Before the run, each PC's ASI, INI
  and whole Proton `Saved` tree were backed up with hashes; both INIs were
  moved aside so the run used built-in defaults (`Transport=menu`). The Deck
  had no branding pak. Run 1 was played by the user (Deck with its
  gamepad); run 2 was driven remotely with a temporary uinput keyboard and
  `gamescopectl` / `spectacle` screenshots.
- **Result:** joining, save transfer, settings, teleport (after the fix) and
  riding PASS; enemies and tutorial pause FAIL; riding has defects.
- **Observed:**
  - Host CO-OP → HOST ONLINE GAME opened a FRIENDS ONLY lobby; the Deck's JOIN
    A FRIEND listed the host and joined it (`Joined <host>'s lobby`).
  - The guest enabled its sandbox and received snapshot `10a18929` (10 files,
    7,547,924 bytes) in 36 s. The host logged 1,313 `steam: send failed
    (result 25)` lines; the guest pulls 24 × 1 KB chunks per tick, more than
    Steam's send rate. Run 2: 1,380 such lines.
  - The guest's CO-OP lobby said `Host save ready: press Continue` while its
    row was START GAME (JOIN HOST). The guest could load the host's save and
    enter the world while the host was still at its title menu.
  - In gameplay: both logged `status: partner … visible=1`, about 115–120 pose
    packets/s each way, and story `fa97ef49` on both. The Deck's mod tick ran
    at 37–41 updates/s (mean about 5 ms, peaks 180–195 ms) against 60/s on
    the host.
  - With the gamepad: PLAYER SETTINGS cycled JACKET to FOREST and SAND. TELEPORT
    TO PARTNER closed only the CO-OP page; the teleport ran when the user
    then closed the pause menu.
  - Riding: the native prompt read **Ride with <host>** with descenders cut
    off; boarding logged `boarded using socket SOCKET_PassengerSeat`. While
    seated the passenger could still attack, the held weapon looked
    misplaced, the logged **Get off** label never showed, and there was no
    mount animation.
  - The "Fight or flight" tutorial paused the host's game only.
  - A swarm attacked on the host. The host never logged `streaming N local AI
    pawns` in the whole session, so no enemy reached the guest, which had
    despawned its own AI (`the host owns enemies`). Host:
    `partner stand-in took 40.0; forwarded to the owner`; guest: `partner
    enemy hit you for 40.0`.
  - Run 2: `save transfer: host save installed; START GAME or Continue loads
    it`; TELEPORT TO PARTNER logged `pause CO-OP closed` and `teleported to
    partner <host>` 19 ms apart, and the Deck screenshot showed gameplay
    with no menu open.
- **Derived:** the no-INI Steam path from the native menus works on two PCs.
  Enemy sync is broken for natural enemies, which makes fights unplayable for
  the guest. `SwarmerPawn_C` derives from `BendAIPawn` through
  `BendFreakerPawn` and its controller from `BendFreakerController`, so the
  class filter should accept swarmers; the cause is unknown (suspect: horde
  swarmers driven by `BendCrowdGroupHorde` without their own controller,
  skipped as pooled). The reflection dump shows a native seat API
  (`TryEnterVehicle`, `ReserveSeat`, `AddRider`) and a passenger camera
  class (`BendVehiclePassengerCamFollow`).
- **Unknown:** why the enemy scan selected nothing; the cause of the Deck tick
  peaks; whether a virtual gamepad reaches the game on the Deck (the uinput
  keyboard did).
- **Cleanup:** both games quit through the menu. ASI, INI and `Saved` were
  restored on both PCs and their hashes matched (85 files on the host PC, 57
  on the Deck). Logs and the post-test `Saved` trees are kept in each PC's
  `~/TheysGone-backup-20261106-twopc/`.

## Anim mirror: can anim-instance variables replace bone streaming? (2026-11-06, one PC, one game)

- **Question:** Source-style games send animation inputs, not bones. Can a
  pawnless clone that runs the same AnimBP reproduce a freaker's pose from the
  source anim instance's reflected variables alone?
- **Build:** worktree `anim-mirror-probe`, final ASI SHA-256 `10d0d6d3…`,
  game build 19221447. Commands `anim-mirror-bare`, `anim-mirror-on` and
  `anim-mirror-off` ([debug tools](DEVELOPMENT.md#debug-tools)).
- **Setup:** one headless lab clone (`mirror`), `DebugTools=1`, no partner.
  `begin`, `god-on`, `spawn-single`; then 24 s bare control, `probe-enemy`,
  off; 24 s copy mode, `probe-enemy`, off; `end`. Four runs; the first three
  found tooling and probe bugs.
- **Result:** FAIL for the hypothesis. Copying the variables does not make the
  clone match: mean bone error median 59.0° (p90 136.9°) with copying against
  50.9° (p90 66.7°) for the bare control.
- **Observed:**
  - The clone `SkeletalMeshActor` got `SwarmerBVim_C` on `swarmer_horde_c`
    (136 bones) with `BendPawn=null`. Its native anim update did not crash
    and did not overwrite copied values: the clone's `Speed` equalled the
    source's on every copy-mode sample (0, 3, 85, 150, 500).
  - The copyable set (plain values, structs up to 48 bytes and anim-asset
    references declared from `BendCharacterAnimInstance` down, including the
    Blueprint class) is 273 fields, **1,267 bytes per frame** before any
    compression.
  - Run 2: `GetCurrentStateName(MachineIndex=0)` crashed the game.
    `MachineIndex` is an anim-node property index, not a state machine
    number; the probe no longer reads state names.
  - Run 3: without pinned LOD, both modes alternated between about 15–20° and
    about 90° mean error (medians 91.5° bare, 87.7° copying). Run 4 forced
    LOD 0, `MeshComponentUpdateFlag=0` and no update-rate optimization on both
    meshes; `PredictedLODLevel` then read 0/0 and the bare control was steady
    at 37–68°.
  - Run 4 copy mode had stretches of 122–144° mean error while the source
    stood at `Speed=3`, and 51–73° at `Speed=85`; it never stayed below the
    bare control.
- **Derived:** the variables reach the clone, but the pose depends on state
  they do not carry: which animation each state machine and asset player
  picked (random-sequence groups included), playback times, montages and
  probably native reads from the pawn. Copying event flags (attack, grapple,
  one-shot) without that state appears to drive the clone into wrong poses.
  The full variable set (1.3 KB) is also close to the streamed bones'
  ~1.7 KB, so this form saves no bandwidth either.
- **Unknown:** the error floor of the metric (no identical-pose reference was
  measured); whether syncing asset-player times, state-machine states or
  montages on top would close the gap; other enemy types; two-PC behavior.
- **Cleanup:** lab clone destroyed after each run; the base game copy is never
  written. `~/TheysGone-lab-tools/debug_control.py` was replaced by the
  worktree version (backup `debug_control.py.bak-before-anim-mirror`).
  Archives: `<archive>/anim-mirror-20261106-2112/` through
  `<archive>/anim-mirror-20261106-2128/`.

## Pawn mirror: native-style enemy animation from movement and state (2026-11-06, one PC, one game)

- **Question:** native Unreal clients animate another machine's enemy from its
  movement plus state events, on a real pawn. Can a guest-side swarmer pawn
  without AI animate correctly from the host's inputs alone, and which inputs
  are needed?
- **Build:** worktree `anim-mirror-probe`, final ASI SHA-256 `af1276ed…`, game
  build 19221447. New modes `anim-mirror-nodes` and `anim-mirror-pawn
  [--arg <options>]` ([debug tools](DEVELOPMENT.md#debug-tools)).
- **Setup:** as in the previous entry. From run 9 on, a chase pattern moved the
  player 10 m every 3 s (`move-by`) so the swarmer kept walking, turning and
  stopping instead of grappling the god-mode player.
- **Metrics:** bone error as before, plus a phase-insensitive **action match**:
  whether the highest-weighted body animation (facial `_face_` layers
  excluded) is the same asset on source and clone.
- **Result:** PARTIAL PASS. Locomotion works natively once the AI's movement
  request is sent; attacks and grapples do not yet.

| Run | Mode | Bone error median | Action match | Clone played |
|---|---|---|---|---|
| 5 | `nodes` (graph state copied) | crashed after ~10 s | – | – |
| 6 | `pawn` | 67.4° | – | idle |
| 7 | `pawn` + `move-tick`/`keep-controller` variants | 55.5–64.5° | – | idle |
| 9 | `pawn`, `pawn:intent`, `pawn:copy-vars` | 52.0–57.9° | 0–3 of 55–57 | idle |
| 10 | `pawn:state`, `pawn:intent,state` | 64.4–67.6° | 0–1 of 57 | idle |
| 12 | `pawn:intent,state` + movement request | 44.7° | 14 of 57 | movement, turns, walks |
| 13 | `pawn:move-request` (no anim variables copied) | 53.3° | **26 of 57** | movement, turns |
| 13 | `pawn:move-request,state` | 58.4° | 17 of 58 | movement, turns |
| 13 | `pawn:intent,state` (run 12 repeated) | 61.9° | 10 of 54 | movement; grapples missed |

- **Observed:**
  - Run 5: the graph has 12 state machines and 123 asset players; median
    3–5 players are active at once (max 11). Writing state-machine
    `CurrentState`/`ElapsedTime` raw crashed the game.
  - A pawn of the source's class (`SpawnAIFromClass`, look from the source,
    brain stopped, controller unpossessed and destroyed, collision off) gets
    its own `SwarmerBVim_C` with `BendPawn` set and a live
    `StateMachine_Swarmer_C`. Its anim `Velocity` follows the copied movement
    `Velocity` (for example 126 → 147, 58 → 59).
  - Anim `Speed` is not velocity: the source shows tiers (0, 3, 85, 150, 450,
    500) while its velocity is around 80. Run 9's divergence log (pawn fed
    velocity only) listed what the clone does not derive: `Speed`,
    `DesiredSpeedNotSlowedDownForTurn`, `DesiredVelocity*`,
    `DeltaToDesired*`, `DesiredTurnAngleAsFloat`,
    `WantsToTransitionIdleToMove`/`MoveToIdleNEW` and others (64 variables).
  - `BendPawn.AnimStateMachine` (`StateMachine_Swarmer_C : BendAnimStateMachine`)
    is Bend's gameplay anim state. `IsInStateEnum` and
    `RequestStateChange(State)` work on the clone: GroundMovement (0),
    MeleeAttack (5) and Grapple (6) were forwarded, 23 of 23 accepted in
    run 10. Forwarding alone left the graph idle.
  - Run 11 moved the clone without `bTeleport` and copied
    `bHasTouchedGroundAfterSpawningOrTeleporting`; still idle.
  - Run 12 also copied the movement component's `Acceleration`,
    `RequestedVelocity`, `bHasRequestedVelocity`, `desiredSpeed`,
    `DesiredRotation`, `DeltaToDesiredRotation` and `MaxWalkSpeed`. The clone
    then played `Swarmer_Movement`, `Swarmer_Idle_to_Move`,
    `BlendSpace2D_Swarmer_TurnInPlace` and `swm_h_walk_fwd_*`. 14 samples
    matched exactly; most others were the same kind of movement at another
    moment (`walk_fwd_a` vs `walk_fwd_d`, `TurnToMove` vs `TurnInPlace`,
    `Movement` vs `Idle_to_Move`).
  - Attacks (`swm_atk_low_run_5M`) and grapples were not reproduced; the clone
    played `Idle_to_Move` instead.
  - The `pawn:ai` control (clone keeps its AI, not fed) idled for all 57
    samples, so it did not establish what a working clone scores.
  - Run 13 (bisect): with the movement request but **no anim variables
    copied**, `Swarmer_Movement` matched in 23 samples and the clone played
    only locomotion assets. Its divergence log still listed 48 variables
    (`SmoothSpeedNotSlowedDownForTurn`, `DesiredVelocityInterpolated_*`,
    `DeltaToDesiredMovementDirectionYaw` and others), so the clone derives
    those differently without changing the action. Attacks (`swm_atk_*`)
    showed as `Swarmer_Idle_to_Move` on the clone in all variants.
  - Bone error did not follow the action match (53–62° in run 13).
- **Derived:** the swarmer's locomotion graph is driven by the AI's movement
  request (acceleration, requested velocity, desired speed and rotation), not
  by the resulting velocity. Native inputs alone (position, velocity,
  movement mode and that request, no anim-instance variables) are enough for
  locomotion on a pawn without AI: about 60 bytes before quantization,
  against about 1.7 KB for streamed bones. Forwarding the Bend anim state did
  not improve locomotion; each variant saw a different stretch of the fight,
  so the differences between run 13's variants are not significant. Attack
  and grapple animations need their own event data (which attack, its target
  and timing). Bone error is not a usable pass/fail measure for this approach.
- **Unknown:** the attack and grapple event data; hit reactions and death;
  the behavior of other enemy types; what a correct clone scores (no working
  control yet); two-PC behavior and the real wire format.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261106-2147/` through
  `<archive>/anim-mirror-20261106-2226/`.

## Pawn mirror: attacks and grapples as replayed slot montages (2026-11-06, one PC, one game)

- **Question:** the pawn clone walks natively but never attacks or grapples.
  What one-off event makes a pawn without AI play them?
- **Build:** worktree `anim-mirror-probe`, game build 19221447. New
  `anim-mirror-pawn` options `attack-data`, `start-attack` and
  `play-oneshot`; the clone's weapons get collision turned off.
- **Setup:** as before, plus a stand-still scenario for attacks: per mode, a
  fresh `spawn-single`, a `probe-enemy` hit to provoke it, 40 s with the
  player standing still. God mode stayed on throughout.
- **Result:** PASS in the lab for attacks and grapples as replayed
  montages; damage from the clone not yet measured.
- **Observed:**
  - A ProcessEvent trace of a fight showed no `StartMeleeAttack`,
    `AttemptDirectGrapple` or `ForceDirectGrapple` calls: the AI calls them
    natively. Visible were `AnimState_AIMeleeAttack_C.OnEnterState` per attack
    and anim notifies naming the attack assets.
  - `attack-data`: copying the source anim's `BendAttackData` (`AttackAnim`
    and the rest, minus its TArray) before forwarding MeleeAttack was
    accepted but the clone's graph played no attack. In one run the clone was
    locked after a forwarded `PerformAction` (4): every later request was
    refused. PerformAction is no longer forwarded.
  - `start-attack`: `StartMeleeAttack(target, name, IgnoreDistance)` on the
    clone returned no attack for every one of the ~25 `BendBTTask_Attack`
    names in loaded behavior trees (`Unarmed`, `Pursuit`, `Leap`, `Swipe`,
    `RunAttack` and others).
  - The graph has slots `UpperBody`, `FullBody` and `face`.
    `play-oneshot`: while the source is in MeleeAttack or Grapple, each new
    body `AnimSequence` it plays is played on the clone with
    `PlaySlotAnimationAsDynamicMontage(asset, FullBody)`. Every call returned
    a montage. The action match now counts the montage's asset while
    `Montage_IsPlaying`.
  - Final run, two modes of 41 s: **23 of 26** and **51 of 60** one-shot
    samples matched; overall action match 28 of 81 and 57 of 82.
  - Bone error confirms it independently: during matched grapple montages it
    fell to **3.2–20.3°** (`swm_b_grapple_01_loop_105frames_swm` 3.2–8.6°,
    `killdcn` 7.2–20.3°), against 30–70° medians elsewhere.
  - The looping `grapple_01_loop_105frames` montage was played once; when it
    ended the clone fell back to idle (59–73°) while the source kept looping.
  - Matched attacks such as `swm_atk_low_run_5M` kept a high bone error
    (59–84°).
  - The clone's weapons (3 per swarmer) had their collision turned off at
    spawn.
- **Derived:** native-style sync for a swarmer is movement plus the AI's
  movement request every update, and a one-off event per attack or grapple
  phase (the animation asset, played as a slot montage). That matches how
  native Unreal replicates one-off animations. Bone error is a usable check
  only when both sides play the same animation; its floor is about 3–20°.
  The high error on matched attacks is probably root motion or anchoring to
  the target, which the clone lacks.
- **Unknown:** whether the stand-in's attacks or claws damage the player
  (god mode was on); looping one-shots; hit reactions and death; anchoring
  and root motion of attacks; other enemy types; two-PC timing; the wire
  format.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/attack-trace-20261106-*/` and
  `<archive>/anim-mirror-20261106-2244/` through
  `<archive>/anim-mirror-20261106-2316/`.

## Pawn mirror: stand-in damage with god mode off (2026-11-07, one PC, one game)

- **Question:** does the guest-side stand-in, replaying attacks as slot
  montages, damage the player? Does turning off its weapons' collision stop
  that?
- **Build:** worktree `anim-mirror-probe`, game build 19221447. The mirror now
  logs every `ReceiveAnyDamage` on the player with its `DamageCauser` and
  instigator, attributed to the source, the stand-in or neither through the
  owner, instigator and controller chain, and counts both meshes' anim
  notifies. New `anim-mirror-pawn` options: `heal` (hold the player's health
  at 1000), `keep-claws` (leave the stand-in's weapon collision on) and
  `no-offset` (put the stand-in on the source instead of 3 m beside it).
- **Setup:** the stand-still scenario with `god-off`: per run, a fresh
  `spawn-single`, `anim-mirror-pawn` with `move-request,state,play-oneshot,heal`
  plus the options below, two `probe-enemy` provocations and 40 s.
- **Result:** PASS in the lab for the claw fix: with collision off, the
  stand-in swung and dealt no damage; with it on and overlapping the player,
  it did.
- **Observed:**

  | Stand-in | Weapon collision | Runs | Stand-in `MeleeArmed` | Stand-in hits | Source hits |
  |---|---|---|---|---|---|
  | 3 m beside the source | off | 1 | 5 | 0 | 5 (355) |
  | 3 m beside the source | on | 2 | 13, 2 | 0, 0 | 11 (542), 3 (250) |
  | on the source | on | 2 | 11, 13 | **6 (301), 6 (293)** | 8 (406), 10 (476) |
  | on the source | off | 2 | 5, 5 | **0, 0** | 6 (398), 5 (355) |

  - Every stand-in hit named one of the stand-in's own `Bend_WpnSwarmerClaw_C`
    weapons as the causer, with no instigator (the stand-in has no
    controller). Source hits named the source's claws and
    `SwarmerController_C`.
  - Holding health does not prevent death: an uncountered grapple ends in
    `swm_f_grapple_1_killdcn_v2_swm` and a 145 hit with the source pawn as the
    causer, and the player died in most runs. Every damage event logged the
    player's health as 135.0, although the probe held it at 1000.
  - The replayed montages fire the animations' gameplay notifies on the
    stand-in: `MeleeArmed`, `CanCounterMyAttack`, `CanCounterMyAttack_State`,
    `CounterIcon`, `AttemptGrapple`, `SetReactionState` and `BloodStainFX`.
    `CanBeThrown`, `SetMovementMode` and `SuppressAnchorDriven` fired on the
    source only.
  - One-shot matching held at 19 of 21 to 48 of 48 samples per run.
- **Derived:** the stand-in's claws are real weapons that hit whatever they
  touch. Three metres to the side they missed. Turning off their collision at
  spawn stopped every hit in the overlapping runs, so it is required. The
  notifies are a second channel: they run gameplay logic on the guest (a
  counter prompt, a grapple attempt), not just visuals.
- **Unknown:** what the stand-in's `AttemptGrapple`, `CounterIcon` and
  counter-window notifies do on a real guest (no grapple of the player by the
  stand-in was seen, but the source always grappled first); whether
  `BloodStainFX` and other cosmetic notifies should stay; why the logged health
  read 135.0; other enemy types; two-PC timing.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261107-0926/` through
  `<archive>/anim-mirror-20261107-0955/`.

## Pawn mirror: what the stand-in's anim notifies do, and muting them (2026-11-07, one PC, one game)

- **Question:** the replayed montages fire gameplay notifies on the stand-in
  (previous entry). What does each one do on the guest, and can the
  stand-in mute them without losing the animation?
- **Build:** worktree `anim-mirror-probe`, game build 19221447. The mirror
  records the Blueprint events called while each source or stand-in notify
  runs (nested ProcessEvent calls; Blueprint calls into native functions do
  not pass through ProcessEvent and stay invisible). It also counts
  `Received_NotifyTick` and skeleton `AnimNotify_*` events. New options:
  `mute-notifies` swallows all of the stand-in's notify events;
  `mute-gameplay` swallows only `MeleeArmed`, `CounterIcon`,
  `CanCounterMyAttack`, `CanCounterMyAttack_State`,
  `CanProvokeCounterMyAttack_State`, `AttemptGrapple` and `DamageModifier`.
- **Setup:** stand-still scenario, `god-off`, stand-in on the source
  (`no-offset`), options `move-request,state,play-oneshot,heal`. Trace run with
  the claw fix; one `mute-notifies` run; three `mute-gameplay` runs with
  `keep-claws` (weapon collision on).
- **Result:** PASS in the lab for `mute-gameplay`: with claw collision on and
  the stand-in overlapping the player, it dealt no damage in three runs, and
  the replay still matched.
- **Observed:**
  - Traced calls: the stand-in's `MeleeArmed` calls its own claws'
    `OnWeaponArmed` and `OnWeaponDisarmed`, like the source's. Its
    `OnGroundIdle`/`OnGroundMove` notifies call only its own
    `BendClimbingSurfaceCharacterMovementComponent`. `CounterIcon`,
    `CanCounterMyAttack*` and `AttemptGrapple` made no visible Blueprint
    calls on either pawn.
  - The source's `GrappleStarted` (a state-machine notify the stand-in does
    not fire) calls `OnHCMSettingChanged` on hundreds of world actors, such as
    pickups, spawn locations and the bike.
  - Reflection of the compiled notify Blueprints (their local call results)
    shows what the invisible ones do. `AttemptGrapple`: `GetController`, cast
    to `Bend_AIController`, `GetAttackManager`, `GetFireFocusConst`, then
    `AttemptDirectGrapple` or `ForceDirectGrapple`. `CounterIcon`:
    `GetOwner`, `CounterIcon_01`, `CounterIconVariable`, so a counter-icon
    widget. `BloodStainFX`: `GetSocketLocation` only. `CanCounterMyAttack`:
    `GetOwner` cast to `Bend_Pawn`. `MeleeArmed` also carries the hit
    settings (`Damage Percent`, `Killing Blow`, `DisableVictimsDamageReaction`).
  - `mute-notifies`: 615 stand-in notify events swallowed in 16 s; 21 of 22
    one-shot samples still matched; no stand-in damage.
  - `mute-gameplay` with `keep-claws`: stand-in hits 0, 0 and 0 against 9,
    3 and 1 source hits; one-shot samples matched 43 of 43, 22 of 27 and
    17 of 17. Without muting, the same setup gave 6 stand-in hits per run.
  - `counter-for-target` (with `mute-gameplay` and `keep-claws`) latches the
    source AI's `GetCurrentTargetPawn` per replayed one-shot, as an attack
    event would carry it, and passes the counter notifies only when that is
    the local player. Attacks on the player: 166 counter events passed, 0
    muted. With `pretend-other-target`: 0 passed, 120 muted. Stand-in hits 0
    in both, against 6 and 3 source hits; one-shot samples matched 36 of 38
    and 25 of 28.
  - The game exited once, at `spawn-single` after a completed
    `mute-gameplay` run with the mirror already stopped. It left no crash dump
    and no log line, and it did not recur in the next two cleanup and spawn
    steps.
- **Derived:** muting `MeleeArmed` keeps the stand-in's claws disarmed, so
  it is a second guard next to weapon collision. `AttemptGrapple` needs an AI
  controller and cannot grapple on a controllerless stand-in. The counter
  notifies are what should depend on the target: on a guest, a counter
  prompt is right for an enemy attacking the guest and wrong for one
  attacking the host. A replicated attack event therefore carries the
  target, and the stand-in gates the counter notifies on it; the gate
  switches correctly in the lab. A guest who counters a stand-in still has to
  reach the host's real enemy, which is not designed yet. Cosmetic notifies (blood, face) and the stand-in's own movement
  notifies can stay.
- **Unknown:** whether the stand-in's `CounterIcon` actually draws a prompt
  on a guest screen (on one PC the source draws the same prompt); what the
  native parts of the counter notifies change; the one unexplained exit;
  other enemy types; two-PC timing.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261107-1009/` through
  `<archive>/anim-mirror-20261107-1028/`.

## Counter test: scripted counters against the source and the stand-in (2026-11-07, one PC, one game)

- **Question:** what does a successful counter do to the attacking enemy,
  and where does a counter against the stand-in land? Both are needed to
  design a "guest countered attack N" message.
- **Build:** worktree `anim-mirror-probe`, game build 19221447. New
  `anim-mirror-pawn` options: `auto-counter` calls the player controller's
  `TryToCounterAttack` 0.15 s after a `CanCounterMyAttack_State` window
  opens; `counter-key` sends the `F` key with `SendInput` instead;
  `mute-source-counter` mutes the source's counter notifies, so only the
  stand-in's window is open; `dump-input` logs the action mappings. Every
  ProcessEvent named `*Counter*`, `*Melee*` or `*Attack*` on the player, its
  controller and anim instance, the source and the stand-in is logged.
- **Setup:** stand-still scenario, `god-off`, options
  `move-request,state,play-oneshot,heal,mute-gameplay` plus the counter
  options; stand-in-only runs also with `no-offset,counter-for-target`.
- **Result:** FAIL. No counter succeeded, so the question is still open.
- **Observed:**
  - Input mappings: `Parry` (the counter) is bound only to
    `Gamepad_FaceButton_Top`, both in `InputSettings` and in the live
    `BendInputMapper`; it has no keyboard key. `Melee=F`,
    `Player_Roll=SpaceBar`.
  - `TryToCounterAttack`: 8 calls inside open windows (2 in the source's, 6
    in the stand-in's). All returned with `IsAttemptingCounter=0`, and no
    counter event followed.
  - `counter-key`: 26 `F` presses inside the source's windows. No counter
    event, and no `*Melee*` event on the player, its controller or anim
    instance either. Whether `SendInput` reaches the game under Proton and
    gamescope is not established.
  - The source anim's `AnimNotify_MeleeAttack_Start/End/ExitState` events are
    visible in ProcessEvent.
- **Derived:** `TryToCounterAttack` alone is not the button path; its
  preconditions are unknown. The counter is a gamepad action, so a scripted
  test needs gamepad input or a verified way to inject the `Parry` action.
- **Unknown:** what a counter does to the attacker; whether keyboard `F`
  counters at all on PC; whether `SendInput` reaches the game in the lab.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261107-1043/` through
  `<archive>/anim-mirror-20261107-1106/`.

## Counter test: keyboard and mouse input against the source and the stand-in (2026-11-07, one PC, one game)

- **Question:** is there a keyboard or mouse counter, and does lab input
  reach the game? This follows the failed scripted counters above.
- **Build:** worktree `anim-mirror-probe`, game build 19221447. New
  `anim-mirror-pawn` options: `watch-counter` logs the counter and melee
  events and counts every notify on the player's anim without pressing
  anything; `counter-click` clicks the left mouse button with `SendInput`
  0.15 s after a counter window opens. The lab run script can hold a key
  (or click) through xdotool every 0.6 s during the stand phase.
- **Setup:** stand-still scenario, `god-off`, options
  `move-request,state,play-oneshot,heal,mute-gameplay` plus the options
  below; the stand-in-only run also used
  `mute-source-counter,no-offset,counter-for-target`.
- **Result:** FAIL for the counter: no `OnCounterAttackSuccessful` and no
  `AnimNotify_StartedCounter` in any run. PASS for lab input: xdotool and
  `SendInput` both reach the game.
- **Observed:**
  - xdotool `F`, 104 holds over 2 runs: no swing or other player anim notify
    besides damage, grapple and movement. A screenshot pair shows the HUD's
    `F` quick slot changing after one hold, so `F` reached the game; on
    keyboard it appears to select the melee weapon rather than swing.
    `space` (52 holds) showed no roll notify.
  - Full `InputSettings` dump: `WeaponFire=LeftMouseButton`; `Parry` stays
    gamepad-only and no action names `Counter` or `Dodge`.
  - xdotool left click, 54 clicks: 11 `AnimNotify_MeleeSwingHit_*` swings
    on the player's anim.
  - `counter-click` against the source, 2 runs, 22 clicks: each click
    swung (`OnCanDoCoolMeleeAttackEnded`) and the source lost 15 health per
    hit, down to its death (`AnimNotify_MeleedDeathBlow`) in both runs.
    `AnimNotify_FinishCounter` fired on the player's anim at the press 4
    times, never with a `StartedCounter` before it.
  - `counter-click` in the stand-in's window only (no offset), 2 clicks:
    the swing hit the source (156.2 to 141.2) while the stand-in stayed at
    200. The run ended in a grapple kill.
- **Derived:** keyboard and mouse play has no counter binding here; the left
  click is an ordinary melee swing, which also interrupts the attack. The
  counter needs the gamepad `Parry` button. The earlier `SendInput F`
  failure was the wrong key, not lost input.
- **Unknown:** what a gamepad counter does to the attacker; whether a
  click against an offset stand-in damages it (no clicks landed on it);
  what `FinishCounter` without a start means.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261107-1504/`,
  `-1510/`, `-1514/`, `-1520/`, `-1524/` and
  `<archive>/input-check-20261107-1517/`.

## Pawn mirror: hit reactions, death and looping one-shots (2026-11-07, one PC, one game)

- **Question:** how does an enemy take hits and die, what can kill the
  stand-in on a guest, and do looping one-shots need replaying?
- **Build:** worktree `anim-mirror-probe`, game build 19221447. New
  `anim-mirror-pawn` options: `watch-death` logs damage and death events on
  the source and the stand-in; `kill-clone` kills the stand-in 12 s in
  (`GameplayStatics.ApplyDamage` of its health + 10, then
  `BendPawn.ForceKill(null, false)` if it is still alive); `loop-oneshot`
  replays a one-shot whose montage ended while the source still plays it.
- **Setup:** stand-still scenario, `god-off`, options
  `move-request,state,play-oneshot,heal,mute-gameplay`; the death trace also
  used `counter-click` so the player beat the source to death.
- **Result:** PASS for the death path: `ForceKill` kills the stand-in
  natively. Looping and hit reactions: partial (below).
- **Observed:**
  - A player hit on the source arrives as `ModifyDamage`,
    `ReceivePointDamage` and `ReceiveAnyDamage` (15.0 by the player
    controller, causer `Bend_WpnMelee_BootKnife_v2_C_0`), then the source
    enters `Damage` (15); all 20 forwarded `Damage` states in 2 runs were
    accepted on the stand-in. The swarmer's hit animations are
    blend spaces (`Swarmer_Damage_Head_Light`), so they are not replayed as
    montages.
  - When the source died (`OnDied_Event`, `HandleOnDied`), the stand-in got
    `ReceiveAnyDamage 210.0` with no instigator or causer 0.22 s later and
    died too (health −10, `OnDied_Event`, `Dead_Entered`, ragdoll). The
    same happened in both earlier runs where the source died.
  - `kill-clone`: `ApplyDamage(210)` returned 0.0 and took the stand-in
    only from 200 to 179 (`bCanBeDamaged=1`); `ForceKill` then took it to
    −10, and `AnimNotify_Dead_Entered` followed.
  - `loop-oneshot`, 2 runs: no replay was needed. The grapple loop
    `swm_b_grapple_01_loop_105frames_swm` was seen as a new one-shot each
    time it restarted, and one-shot samples matched 36 of 36 and 7 of 7; a
    baseline run matched 37 of 38. The earlier fall-back to idle did not
    recur.
  - Grapple kills of the player ended 3 of 4 runs early (3.6–23 s).
- **Derived:** an "enemy died" event on the guest can call `ForceKill` on
  the stand-in, which runs the game's own death (−10 health, matching the
  native kill). Damage applied with `ApplyDamage` is scaled by the game, so
  it cannot carry an exact health value. Hit reactions follow from the
  forwarded `Damage` state. What killed the stand-in when its source died is
  not traced; it is probably tied to the cloned source and would not happen
  on a real guest.
- **Unknown:** whether the stand-in's hit-reaction blend space matches the
  source's hit direction; the visual death on a guest (in the manual list);
  whether a longer grapple loop still falls back to idle; other enemy types.
- **Cleanup:** lab clone destroyed after each run; base game copy never
  written. Archives: `<archive>/anim-mirror-20261107-1533/`, `-1538/` and
  `-1545/`.

## Pawn stand-ins over the wire: first paired run (2026-11-07, one PC, two games)

- **Question:** does the pawn mirror work between two games: a host enemy
  shown on the guest as a pawn of its own class, fed from packets?
- **Build:** worktree `anim-mirror-probe`, protocol v13, game build
  19221447, `[Research] PawnEnemies=1` and `DebugTools=1` on both. New
  datagrams: `DMMO` (112 bytes per enemy at 15 Hz: position, yaw,
  velocity, acceleration, the AI move request, movement mode, anim state,
  health, alive) and `DMEV` (class, one-shot with an "aimed at you" flag,
  died; sent twice, deduplicated). New `src/coop/standin.cpp` reads the
  owner's pawn and spawns and feeds the receiver's stand-in; gameplay
  notifies on stand-ins are muted, counter notifies pass only for attacks
  aimed at the local player. The host still sends bone poses too.
- **Setup:** paired lab (`pair.sh`), host save shared; both `begin` and
  `god-on`; host `spawn-single` and `probe-enemy`; four guest and host
  screenshots 8 s apart; three guest `hit-enemy`; host `kill-owned-enemy`.
- **Result:** PASS for spawn, attacks, hits and death in one run; one
  side effect found (below).
- **Observed:**
  - The guest spawned the stand-in (`stand-in 1 is a SwarmerPawn_C`) and
    played 41 of the host's 59 one-shots. The rest (`swm_atk_left_165`,
    `swm_atk_right_165`, `swm_atk_right_110`, `swm_atk_left_110`) were
    reported as not loaded and requested again about every 10 s.
    *Correction:* they were loaded; the guest's lookup could not match
    names ending in digits (see "the missing sequences were a name lookup
    bug" below).
  - Host: 15.0 `DMMO` per second for one enemy; total enemy traffic stayed
    16–18 kB/s because the poses are still sent.
  - Screenshots at the same moment: on the host the swarmer grapples the
    host; on the guest the stand-in grapples the host's avatar in the same
    spot.
  - All 3 guest `hit-enemy` hits reached the host's swarmer (156.2 to
    100.0).
  - Host `kill-owned-enemy` at 17:45:33.12; the guest logged `stand-in 1
    died` at 17:45:33.14, and the replica expired 12 s later after the
    host's cleanup.
  - **Side effect:** right after the stand-in's `ForceKill`, the guest's HUD
    showed "+1 SWARMER EAR": the guest's game credited the kill and its loot
    to the guest. The corpse was not in frame in the following screenshot.
- **Derived:** the stand-in path works between two games for a swarmer:
  spawning by class, movement, attacks and grapples, hits and death.
  `ForceKill` with no killer still runs the game's kill reward for the local
  player, so a guest-side death needs another path or the reward
  suppressed. (This entry also concluded that one-shot sequences needed to
  be loaded and held on the guest; that was the lookup bug, corrected
  below.)
- **Unknown:** the bandwidth with poses turned off; more than one enemy;
  other enemy types; the corpse and ragdoll on the guest; whether the
  stand-in ever damaged the guest (both were in god mode); two-PC timing.
- **Cleanup:** both lab clones destroyed; base game copy never written.
  Archive: `<archive>/pawn-20261107-1741/`.

## Pawn stand-ins: dropping poses and a pack of eight (2026-11-07, one PC, two games)

- **Question:** can the host stop sending bone poses for enemies the guest
  shows as stand-ins, and does a death avoid the guest's kill reward?
- **Build:** worktree `anim-mirror-probe` commit `099697d`, protocol v13.
  The guest sends a `DMEV` stand-in acknowledgement per live stand-in about
  once a second; the host skips the bone poses of a living enemy
  acknowledged within 2.5 s. On a death event, or an update without the
  alive flag, the guest removes the stand-in and the poseable replica takes
  over from the host's corpse poses. One-shot sequences are added to the
  root set once played (bit 30, checked at run time against rooted classes
  and unrooted actors).
- **Setup:** paired lab as in the previous entry, but `spawn-pack` (8
  swarmers); a second run with `PawnEnemies=0` on both as the baseline.
- **Result:** PASS for pose dropping, eight stand-ins and the death
  hand-over. One-shots and holding were not exercised (below).
- **Observed:**
  - The guest spawned 8 `SwarmerPawn_C` stand-ins within 20 ms, and the
    host logged `poses paused` for all 8 within 12 ms of each other.
  - Host enemy traffic with stand-ins: 0 pose packets and 16.2–17.1 kB/s
    over six 5 s windows (8 × 15 `DMMO` per second plus infos and events).
    Baseline without stand-ins: 239–242 pose packets per second and
    103.1–103.8 kB/s. Poses resumed (17.6, then 30 per second) for the
    corpse after the kill.
  - All 3 guest `hit-enemy` hits reached the host in both runs.
  - After `kill-owned-enemy` the guest logged `stand-in 3 died; showing the
    owner's corpse`, and its screenshot showed no kill-reward notice.
  - The pack spawn opened the "Fight or flight" tutorial on the host, which
    paused only the host's game (roadmap item 3). The frozen swarmers made
    1 one-shot in the whole run, so the root-set check never ran.
  - Guest screenshot: eight stand-ins standing around both players.
- **Derived:** puppets cut enemy traffic by about 6× for eight swarmers,
  with the corpse still exact from poses. A guest-side death without
  `ForceKill` avoids the game's kill reward.
- **Unknown:** more than eight enemies; two-PC timing. (One-shot holding
  and its root-set check were later removed as unnecessary.)
- **Cleanup:** both lab clones destroyed after each run; base game copy
  never written. Archives: `<archive>/pawn-20261107-1755/` and
  `<archive>/pawn-20261107-1800/`.

## Pawn stand-ins over Steam: first two-PC run (2026-11-07, two PCs, Steam)

- **Question:** do pawn stand-ins work between two PCs over the Steam
  transport, with real timing and the poses paused?
- **Build:** commit `29e7a5e` (protocol v13; ASI `75cbc641…`), game build
  19221447. After `twopc.sh prep` both PCs got an INI with only
  `DebugTools=1` and `[Research] PawnEnemies=1`.
- **Setup:** a KDE Plasma desktop PC hosting, a Steam Deck in game mode
  joining with JOIN A FRIEND; host save transferred to the guest's sandbox
  (7.5 MB). Both `begin` and `god-on`; host `spawn-pack` (8 swarmers), the
  "Fight or flight" tutorial dismissed on the host; screenshots from both;
  three guest `hit-enemy`; host `kill-owned-enemy`.
- **Result:** PASS for the stand-ins over Steam, the pose pause, hits and
  the death hand-over; FAIL for one-shot animations (below; the cause was
  a lookup bug, fixed afterwards).
- **Observed:**
  - The Deck spawned 8 `SwarmerPawn_C` stand-ins within 62 ms; the host
    paused poses for all 8 within 50 ms.
  - Host enemy traffic for 2 min 40 s with 8 enemies: 0 pose packets and
    16.2–17.1 kB/s (120 `DMMO` per second). After the kill the corpse's
    poses resumed at 30 packets per second, 29.5 kB/s in total.
  - Guest screenshots showed the stand-ins around the guest and moving and
    attacking during the fight.
  - One-shots: the host sent 129, the Deck played 78 and reported 51 as
    not loaded. *Correction:* all 51 were names ending in digits, which the
    lookup could not match; they were loaded (see "the missing sequences
    were a name lookup bug").
  - The root-set check refused: bit 30 was set on 2945 of 2945 native
    classes and on 142 of 3907 actors, so no sequence was held.
  - All 3 guest hits reached the host's swarmer (160.0 to 103.8); the host
    kill showed on the Deck as `stand-in 3 died; showing the owner's
    corpse`.
  - The host's screen captured black after its pause menu opened; the game
    kept running.
- **Derived:** the stand-in design holds up over Steam between separate
  PCs. Corpses should not keep full-rate poses.
- **Fixes after the run:** a corpse whose stand-in was taken over gets 1
  pose per second after 3 s. (A root-set check for holding sequences was
  adjusted here and later removed with the holding, once the lookup bug was
  found.)
- **Unknown:** whether holding the sequences closes the one-shot gap; how
  the stand-ins look in motion on the Deck (screenshots only); more than
  eight enemies.
- **Cleanup:** the Deck quit through the menu and `restore` matched all 57
  save files, the ASI and the INI. The host PC was rebooted with its game
  still running (its screen captured black); `restore` then matched all 85
  save files, the ASI and the INI.

## Pawn stand-ins: loader experiments for sequences reported as not loaded (2026-11-07, one PC, two games)

- **Question:** why a third of the one-shots the host sends are not loaded
  on the guest, and whether holding them fixes it.
- **Build:** worktree `anim-mirror-probe` after `b182bcf`, protocol v13.
  Requested sequences are checked every frame and added to the root set as
  soon as they appear; the root-set check now allows 10% of actors.
- **Setup:** paired lab pack runs as before (`spawn-pack`, the tutorial
  dismissed with one `E` hold), one run per change.
- **Result:** FAIL. The missing sequences never load, so holding cannot
  help.
- **Observed:**
  - The root-set check passed (2945 of 2945 classes, 142 of 4401 actors)
    and was used.
  - `-1847`, streaming-manager loads (`RequestAsyncLoadBPCallback`), held
    only when an event found them: 29 of 82 one-shots missing; the same
    sequences were requested again every 10–20 s.
  - `-1858`, the same with a per-frame check: 26 of 74 missing, and none of
    10 requested sequences appeared within 30 s. (`-1853` broke: a second
    `E` hold made the host use the bike and ended its debug session.)
  - `-1905` and `-1913`, `KismetSystemLibrary.LoadAsset` (latent,
    `Linkage -1`): all 21 loads started, none of the sequences appeared
    within 30 s, and none existed under another outer either (lookup by
    short name). 25 of 70 missing.
  - `-1921`, the stand-in's AI controller kept with its brain stopped: 24 of
    68 still missing.
  - The missing ones are always the same group: `swm_atk_*_110/165/230`,
    `swm_atk_run_520` and `swm_f_grapple_jump_125/250`. Others (such as
    the grapple loops and kills) played.
  - Corpse poses with the 1 Hz rule: 6.0–12.8 pose packets per second for
    the first seconds after a death, then 2.0.
- **Derived (corrected by the next entry):** this run concluded that the
  sequences could not be loaded. They were loaded all along; the lookup
  that checked for them could not match names ending in digits.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/pawn-20261107-1847/` through `<archive>/pawn-20261107-1921/`.

## Pawn stand-ins: the missing sequences were a name lookup bug (2026-11-07, one PC, one and two games)

- **Question:** where the host's missing attack sequences live and what
  references them (follow-up to the previous entry).
- **Build:** worktree `anim-mirror-probe`, new debug command `asset-refs
  --arg NAME`: every live object of that name with its full path, flags and
  outers, and every object whose reflected fields or array elements point
  to it.
- **Setup:** one lab instance, `asset-refs` on three missing sequences
  before any fight and after a pack fight; then the paired pack run.
- **Result:** PASS. Cause found and fixed: 96 of 96 and 55 of 55 one-shots
  played on the guest in two paired runs.
- **Observed:**
  - First `asset-refs`: "no live object named swm_atk_right_165", even on
    the host after a fight.
  - Unreal keeps a trailing `_<digits>` of a name as the FName number
    (`swm_atk_right_165` is `swm_atk_right` number 166). `ue::Name()`
    prints it back, but `ue::FindObject` looked up the whole text and
    required number 0. Every missing sequence ended in digits; every
    played one did not.
  - With the split in `FindObject`: `swm_atk_right_165` and
    `swm_atk_left_110` are held by the data asset
    `/Game/Animation/SwarmerB/SwarmerAttacks` (`BendAttackAnimData`,
    `AttackAnimsList`), `swm_f_grapple_jump_250` by the blend space
    `swm_f_grapple_jump_distance` (`SampleData`). All three were loaded
    before any fight.
  - Paired pack runs `pawn-20261107-1950` and `-1956`: one-shots 96 sent,
    96 played and 55 sent, 55 played; host enemy traffic 16.2–17.0 kB/s
    with 8 stand-ins.
- **Derived:** the sequences were never unloaded; the loader experiments in
  the previous entry measured a lookup that could not succeed. The root-set
  holding and the latent loader were removed again. Any other lookup of a
  name ending in digits through `FindObject` was affected the same way.
- **Audit of earlier findings:** `FindClass` had the same bug, and
  `FindChild` (properties and functions) ignored the FName number entirely,
  so `"Foo"` could match a field `Foo_0`; both now match the number too. No
  hard-coded asset path, hook name or name literal in the code ends in an
  FName number. Of the 18 distinct asset paths the mod requested across all
  lab archives and the 2026-11-07 two-PC logs, the 12 ending in a number
  are exactly the swarmer sequences above; the companion meshes and
  materials (Boozer) do not, so the companion, vehicle and avatar entries
  stand. The entries corrected are this day's stand-in runs.
- **Cleanup:** lab clones destroyed. Archives: `<archive>/refs-20261107-1943/`,
  `<archive>/refs-20261107-1947/`, `<archive>/pawn-20261107-1950/`,
  `<archive>/pawn-20261107-1956/`.

## Pawn stand-ins: lifting the 16-enemy cap (2026-11-07, one PC, two games)

- **Question:** can more than 16 enemies be streamed once they are pawn
  stand-ins, and what does 16 cost?
- **Build:** worktree `anim-mirror-probe` after `85a3d06`, protocol v13.
  With `PawnEnemies` active the scan keeps up to 64 enemies
  (`kEnemyMaxStandIns`); only the nearest 16 may fall back to bone poses;
  stand-ins beyond 30 m get a third of the motion updates; an acknowledged
  stand-in's `DMEN` info goes every 5 s instead of every second; the
  receiver keeps up to 72 replicas.
- **Setup:** paired lab, three `spawn-pack` on the host, the tutorial
  dismissed, then the usual hits and kill.
- **Result:** PASS for 16; more than 16 could not be tested here.
- **Observed:**
  - The third `spawn-pack` was refused: "Test spawn limit is 16 owned
    enemies". The host streamed 16.
  - Host enemy traffic with 16 stand-ins: 0 pose packets and 27.7–28.1
    kB/s; 18.4 then 2.0 pose packets per second for the corpse.
  - One-shots: 39 sent, 39 played.
  - Tick peaks: guest 140–150 ms and host 40–44 ms in the last windows. The
    `PawnEnemies=0` baseline with 8 enemies (`pawn-20261107-1800`) had
    guest peaks of 115–122 ms and host 30–33 ms, so the guest's peaks are
    mostly the one-PC lab (two games on one GPU), not the stand-ins.
- **Derived:** 16 stand-ins cost about 1.7 kB/s each; 64 would be about
  110 kB/s. Testing past 16 needs a natural swarm or horde, not the debug
  spawner.
- **Follow-up:** as first written, a corpse ranked beyond the nearest 16
  got no poses at all and would have vanished on the guest; it now gets one
  pose a second from its death. A regression run with one pack
  (`pawn-20261107-2031`) played 96 of 96 one-shots, at 13.9 kB/s for 8
  stand-ins with the 5 s info interval. The far-corpse path itself needs
  more than 16 enemies and is untested.
- **Unknown:** more than 16 enemies; a horde's frame time on the guest;
  the Steam send budget at 64 stand-ins; two-PC timing at 16.
- **Cleanup:** lab clones destroyed. Archive:
  `<archive>/pawn-20261107-2021/`.

## Enemy scan: pools, hordes and the 2026-11-06 gap (2026-11-07, one PC, one and two games)

- **Question:** why the host streamed no enemies in the 2026-11-06 two-PC
  run while a swarm attacked (roadmap item 2).
- **Build:** worktree `anim-mirror-probe` after `3743b4f`. New debug command
  `crowd-probe`: crowd actors and components by class with their distance;
  every `BendAIPawn` with its controller and the scan rule that takes or
  rejects it; positions of `BendCrowdController`s and horde pawns as
  `move-by` offsets.
- **Setup:** one lab instance at the base save's location (the same place
  as the 2026-11-06 run: about -30000 -206000): at the start, 182 m from
  the horde pool, near the pooled swarmers, three minutes at night
  (`time-shift` twice), and after `spawn-single`.
- **Result:** the gap was not reproduced (no active natural enemy appeared);
  the scan's pool rule was found wrong for horde pawns and replaced.
- **Observed:**
  - A horde pool: 8 `HordeSwarmerPawn_C` (hidden, health 200, **no
    controller**), 8 `BendCrowdController` actors and 988
    `BendCrowdSharedAnimSkeletalMeshComponent` crowd members, all at one
    point about 2 km away.
  - An AI pool about 170 m below the player, pawns in a row 1 m apart, each
    with its controller: 15 `SwarmerPawn_C`, 20 `MarauderPawn_C`, 15
    `RatPackPawn_C`, 6 `SurvivorPawn_C`, deer, wolves, crows and newts.
  - Neither pool moved during three minutes at night or after moving 2 km
    toward the horde pool.
  - The 2026-11-06 host log has one `partner stand-in took 40.0`: that
    stand-in is the partner proxy (a `SwarmerPawn_C` on the player's faction),
    so the log does not name the attacker.
  - The old rule skipped every living pawn without a controller as pooled,
    which also matches every horde member promoted to a full pawn (driven by
    a `BendCrowdController` actor, not an AI controller).
  - With the new rule, all 106 pooled pawns were classified "parked in a
    pool" and the debug swarmer was selected; a paired pack regression run
    (`pawn-20261107-2113`) played 166 of 166 one-shots.
- **Change:** `ParkedPawn` replaces the controller test: hidden pawns,
  controllers with `bPooledSpawn` and not `bPooledSpawnInUse`, and
  controller-less pawns that are not freakers are parked. `SharedEnemy`
  accepts a controller-less `BendFreakerPawn` (a horde member). Both apply
  only with `[Research] PawnEnemies=1` until a live horde confirms them;
  normal play keeps the old rule (checked: without the key the probe
  classified the pools exactly as before).
- **Derived:** the most likely cause of the 2026-11-06 gap is that rule:
  a swarm of promoted horde pawns has no AI controllers, so none was
  selected. Not proven: the run's attackers are not named in its log.
- **Unknown:** what activates a pool here; whether active horde pawns are
  visible pawns or only crowd meshes near the player; a test with a natural
  swarm or horde.
- **Cleanup:** lab clones destroyed. Archives: `<archive>/crowd-20261107-2053/`
  through `<archive>/crowd-20261107-2111/`, `<archive>/pawn-20261107-2113/`.

## Spawning natural enemies next to the player (2026-11-07, one PC, one game)

- **Question:** can a debug command put natural (ambient) enemies, or a
  horde, next to the player, to test the enemy scan and more than 16 enemies?
- **Build:** worktree `anim-mirror-probe` after `ead6352`. New debug
  commands: `spawn-types` lists every live `BendAmbientSpawnType` (1056
  bytes; pawn class at +272) by owner and pawn class; `spawn-horde --arg
  "MODE PAWN COUNT"` copies one whose pawn class is exactly `PAWN_C`
  (preferring the world's own) into the world's `BendAmbientGenerator`:
  `arcade` (`SpawnForArcadeMode`, 20 m ahead), `horde` (the same, into a
  live crowd group), `scream` (`ScreamerSpawn`) or `escalate`
  (`SpawnForCombatEscalation` within 40 m, no spawn type).
- **Setup:** one lab instance, `[Research] PawnEnemies=1`, god mode on,
  `crowd-probe` 10 s after each spawn.
- **Result:** PASS for natural enemies with AI controllers; FAIL for horde
  members.
- **Observed:**
  - 573 spawn types: the arcade data (`ArcadeEnemyData.SpawnTypes`, with
    `HordeSwarmerPawn_C` first), the world's
    `AmbientSpawnGenerator_C_0.PooledSpawnTypes`, spawn areas and locations.
  - `arcade SwarmerPawn 10` with the world's pooled type: 2 new swarmers
    52–62 m away, selected by the scan. `escalate` three times: pool
    swarmers and 3 wolves activated, up to 8 enemies selected at once.
  - `arcade HordeSwarmerPawn 20` (arcade data), `scream` (both types) and
    `horde` (into `HordeC252_HordeGroup` of the world horde level
    `07-14_HordeC252_LittleBearLake`): nothing appeared within 10 s. No
    crash.
- **Derived:** the debug spawner's 16-enemy limit can be passed with
  `arcade`/`escalate` spawns, which come out of the game's own pools with
  their controllers. The base save sits beside a real horde (Little Bear
  Lake, its group about 144 m from the start), whose members stay parked
  until something wakes the horde.
- **Unknown:** how to wake a horde or spawn horde members; whether active
  horde members are pawns without controllers.
- **Cleanup:** lab clones destroyed. Archives: `<archive>/crowd-20261107-2138/`
  through `<archive>/crowd-20261107-2149/`.

## Pawn stand-ins past 16 enemies (2026-11-08, one PC, two games)

- **Question:** do stand-ins hold up past the debug spawner's 16, with
  natural enemies from the game's own pools?
- **Build:** worktree `anim-mirror-probe` after `3a92d36`, protocol v13. The
  tick's perf line now names its slowest section (`slowest=`), and the
  stand-in line gives the peak lookup, spawn, feed, destroy and per-tick
  stand-in time.
- **Setup:** paired lab, `[Research] PawnEnemies=1` on both, god mode. Host:
  two `spawn-pack`, then `escalate`, `arcade SwarmerPawn 10`, `escalate`,
  `arcade SwarmerPawn 10`, `escalate`, 6 s apart; `crowd-probe` every 8 s
  after; then the usual hits and kill on the guest. Five runs, the last two
  with the finer timing and the fix.
- **Result:** PASS for streaming past 16 (up to 35 enemies at once); a
  guest frame hitch was found and fixed.
- **Observed:**
  - Peak streamed on the host: 35, 31 and 31 enemies in the first three
    runs; up to 39 live
    stand-ins on the guest (replicas still fading out while new ones
    spawned). 0 stand-in spawn failures, 0 missing one-shots.
  - Host enemy traffic: 27.7 kB/s for 16 stand-ins, 31–32 kB/s for 21–24,
    36.9–45.8 kB/s for 27–35 (with corpse poses and joining enemies).
  - The natural enemies left after 15–40 s. `crowd-probe` showed them back
    in the pools (swarmers parked 10 → 15, wolves 0 → 3) as the streamed
    count fell back to the 16 debug swarmers, so the game repooled them; the
    scan did not drop them.
  - Guest tick peaks of 805 ms and 566 ms in the windows where 15 stand-ins
    spawned at once. Timing put it in `Feed`: its first call 0.5 s after the
    spawn scans the whole object array for the pawn's claw weapons (45–60
    ms), once per stand-in, so 15 stand-ins spawned together paid 15 scans in
    one tick. The `SpawnAIFromClass` call itself took 3–8 ms, the class and
    mesh lookups 8–18 ms.
  - After the fix (stand-ins due in the same tick share one scan), 13
    stand-ins spawned in one window peaked at 53.6 ms in stand-in code
    (`pawn-20261108-1116`).
  - The remaining guest peaks (115–170 ms in every window, with or without
    enemies) are `UpdateStory`; the host's are `UpdateStory` (30–45 ms) and,
    while debug commands run, `UpdateDebugTools` (110–190 ms).
- **Derived:** stand-ins scale past 16 at about 1.3–1.7 kB/s each. A burst
  of stand-ins arriving at once still costs one object scan per tick (about
  50 ms) plus per-spawn lookups; this is a one-PC figure with two games on
  one GPU.
- **Unknown:** a real horde (dozens at once); far-corpse poses past rank 16
  (no enemy died beyond the nearest 16); two-PC timing; what in
  `UpdateStory` takes 115–170 ms on the guest.
- **Cleanup:** lab clones destroyed. Archives: `<archive>/pawn-20261108-1045/`,
  `<archive>/pawn-20261108-1052/`, `<archive>/pawn-20261108-1101/`,
  `<archive>/pawn-20261108-1109/`, `<archive>/pawn-20261108-1116/`.

## Frame peaks from the story sample (2026-11-08, one PC, two games)

- **Question:** what makes the 115–170 ms guest tick peaks that appear in
  every 5 s window, with or without enemies?
- **Build:** worktree `anim-mirror-probe` after `f5663b5`, with a debug log of
  the story read's parts (`perf: story read`, at most every 30 s when over
  20 ms).
- **Setup:** paired lab, `[Research] PawnEnemies=1`, one `spawn-pack`, the
  usual hits and kill; before and after the fix.
- **Result:** PASS; the peaks were an uncached object lookup, now cached.
- **Observed:**
  - Before (`pawn-20261108-1135`): `slowest=UpdateStory` in 24 of the
    guest's windows (up to 146.5 ms) and 32 of the host's (up to 70.3 ms).
    Each 3 s story read took 23–43 ms, nearly all in the active-objective
    snapshot, whose `FindInstance("BendJobManager")` scanned the whole object
    array on every call; the guest's objective-sync apply looked the manager
    up the same way for each host objective packet.
  - After (`pawn-20261108-1141`), with `FindInstance` keeping its instance
    while it stays live: one slow story read per game (the first, 52 and 86
    ms); `UpdateStory` was no window's slowest section after that. Tick peaks
    fell from 121–136 ms to 15–31 ms on the guest and from 31–38 ms to 17–19
    ms on the host. One-shots and the kill behaved as before.
- **Derived:** this cost every player a 25–40 ms frame each 3 s whenever a
  partner is connected, more on the guest; it was not enemy related.
- **Unknown:** two-PC frame times with the fix.
- **Cleanup:** lab clones destroyed. Archives: `<archive>/pawn-20261108-1135/`,
  `<archive>/pawn-20261108-1141/`.

## Pawn stand-ins over Steam past 16 enemies (2026-11-08, two PCs, Steam)

- **Question:** do 16+ stand-ins, the spawn-burst fix and the story-sample fix
  hold on two PCs over Steam, with a Steam Deck as the guest?
- **Build:** worktree `anim-mirror-probe` at `4809915`, protocol v13, on the
  host PC and a Steam Deck through `tools/twopc` (`prep`/`restore`, backup
  label `20261108-steam`), INI `DebugTools=1` and `[Research]
  PawnEnemies=1` on both.
- **Setup:** Steam lobby, the guest joined and loaded the host's save
  (transfer 36 s, progress verified). Both god mode. Host: two `spawn-pack`,
  then `escalate`, `arcade SwarmerPawn 10`, `escalate`, `arcade SwarmerPawn
  10`, `escalate`, 6 s apart, three `crowd-probe`; guest: three `hit-enemy`;
  host: `kill-owned-enemy`; both quit through the menu.
- **Result:** PASS.
- **Observed:**
  - The host streamed 21 enemies (18 swarmers and 3 wolves; the natural ones
    stayed for the whole two minutes this time). The Deck spawned 21
    stand-ins, 0 failures, and showed the swarm around both players.
  - Host enemy traffic: 26.7–31.4 kB/s for 16–21 stand-ins, 39.1 kB/s in the
    window with the kill (18 pose packets for the corpse), then 2 pose
    packets per second.
  - All three guest hits reached the host's pawn (25 damage each, 160 →
    103.8); the kill showed the host's corpse on the Deck. One-shots: 4
    sent, 4 played.
  - Deck tick peaks 19–26 ms outside spawn bursts, with no `UpdateStory`
    peaks (the lab had 120–170 ms before the story fix). Host peaks 8–22 ms,
    except 120–184 ms in `UpdateDebugTools` while spawn commands ran.
  - Spawn bursts on the Deck: 70–77 ms in stand-in code when 8 or 3 stand-ins
    arrived together, the first `Feed`'s weapon scan (shared since
    `f5663b5`); lookup peaks 12–21 ms, spawn 6–32 ms.
  - The host's "Fight or flight" tutorial was open after the fight; the Deck
    was not paused (roadmap item 3).
  - `restore` on both: 85 and 57 save files, ASI and INI matching the backup.
- **Derived:** stand-ins work on a Steam Deck over Steam past the old cap,
  at about 1.5 kB/s per enemy. Each arriving group of stand-ins still costs
  one object scan on the receiver (about 70 ms on the Deck), which a direct
  weapon lookup would remove.
- **Unknown:** a real horde; 30+ enemies on two PCs; far-corpse poses.
- **Cleanup:** both PCs restored and verified; post-test logs and saves are
  in each PC's `~/TheysGone-backup-20261108-steam/after/`.

## Pawn stand-ins: finding a stand-in's weapons without an object scan (2026-11-08, one PC, two games)

- **Question:** can the stand-in's claw weapons be found from the pawn
  itself, so a group of new stand-ins no longer costs a full object scan
  (about 70 ms on the Steam Deck in the
  [two-PC run](#pawn-stand-ins-over-steam-past-16-enemies-2026-11-08-two-pcs-steam))?
- **Build:** worktree `anim-mirror-probe` after `6735e04`. The weapons come
  from `BendPawn.EquippedWeapons` and `Actor.Children` (both arrays of
  objects, read from the reflected properties); the object scan only runs
  when both are empty. With `DebugTools=1` the first three stand-ins also
  count their weapons with the scan, logged as `stand-in N weapons: A from
  its lists, B by object scan`.
- **Setup:** paired lab, the same spawn bursts as the
  [lab run past 16](#pawn-stand-ins-past-16-enemies-2026-11-08-one-pc-two-games)
  (`pawn-20261108-1226`).
- **Result:** PASS.
- **Observed:**
  - All three checked stand-ins: 3 weapons from its lists, 3 by object scan.
  - First-update (`Feed`) peaks after those checks: 0.2–1.9 ms, including a
    burst of 14 stand-ins (before: 45–77 ms per burst). The first burst's
    51.9 ms is the debug check's own scan.
  - The burst of 14 still peaked at 44.8 ms for all stand-in work in one
    tick: 14 spawns at up to 2.8 ms and class and mesh lookups at up to 8.3
    ms.
  - 197 one-shots played, 0 missing; 0 spawn failures.
- **Derived:** the remaining cost of a burst is the spawn and lookups, about
  3 ms per stand-in in the lab.
- **Unknown:** the same on the Steam Deck; whether other enemy types (human
  enemies with guns) keep their weapons in the same lists.
- **Cleanup:** lab clones destroyed. Archive: `<archive>/pawn-20261108-1226/`.

## Waking a world horde (2026-11-08, one PC, one game)

- **Question:** can a world horde be woken or filled next to the player, to
  test the enemy scan's horde rule and stand-ins with a real horde?
- **Build:** worktree `anim-mirror-probe` after `69a3f78`. New debug commands:
  `wake-horde` reports the nearest crowd group (its members, generators and
  controller) and the crowd manager; `--arg "generate N"` calls the group's
  first `BendCrowdGenerator.GenerateCrowdMember` 20 m ahead of the player with
  `bForceChasePlayer`; `"manager N"` calls `CrowdManagerActor.GenerateCrowdMember`
  with the group; `"activate"` turns every generator on with a 300 m
  activation radius and unpauses it; `"frenzy"` calls `ForceAllFrenzied` on
  the group's controller. `close-tutorial` closes an open tutorial panel
  through its `OnTutorialClosedPressed`.
- **Setup:** one lab instance, `[Research] PawnEnemies=1`; the base save
  (start of the story, "736 days gone") and, in a clone only, a later manual
  save copied from the Steam Deck's `prep` backup. A crowd probe after each
  step; six runs (`wake-20261108-1315` to `wake-20261108-1336`).
- **Result:** FAIL so far: no horde member came near the player.
- **Observed:**
  - Base save: the nearest group is Little Bear Lake's
    `HordeC252_HordeGroup` (144 m), with 0 members and 0 ever spawned, no
    controller, and three generators (hibernate, eat, drink) that are off;
    the crowd manager allows 500 active members.
  - `generate 10`: the group counts 10 ever spawned and 0 members.
    `manager 10`/`manager 20`: 10 or 20 members, alive for a few seconds,
    then 0 members within about 13 s. `activate` turns the generators on, but
    they stay paused. `frenzy`: the group has no controller.
  - All 988 `BendCrowdSharedAnimSkeletalMeshComponent` crowd members and the 8
    `HordeSwarmerPawn_C` stayed in their pool 2 km away in every run.
  - The "Fight or flight" tutorial pauses the game and appears in this save
    at varying times, including right after a spawn, so the first runs were
    checked while paused. An E hold to dismiss it mounted the bike when it
    was not open, which ended the debug session. `close-tutorial` closed it
    when it was open (`wake-20261108-1332`) and found nothing otherwise.
  - Later save: it loads into the mission "They Will Never Stop", where
    debug sessions are blocked. Its nearest group was a Lost Lake horde
    (`13-16_Pop.HordeCrowdGroup_main`, 489 m) whose generator was active and
    paused; a few seconds later no crowd group was loaded.
- **Rerun of the [spawn-horde modes](#spawning-natural-enemies-next-to-the-player-2026-11-07-one-pc-one-game)**
  with `close-tutorial` after each spawn (`crowd-20261108-1339`, no tutorial
  open in any check): `arcade HordeSwarmerPawn 20`, `scream HordeSwarmerPawn
  20`, `horde HordeSwarmerPawn 20` and `horde SwarmerPawn 10` again spawned
  nothing; `scream SwarmerPawn 20` spawned 2 swarmers, which the scan
  selected. The earlier "nothing appeared" results were not paused-game
  artifacts for the HordeSwarmerPawn modes.
- **Follow-up, later save inside its mission** (`wake-20261108-1350`,
  `wake-20261108-1354`): with the new `[Research] DebugInMissions=1`, which
  lets a debug session run during a mission (cinematics stay blocked), the
  session started once the mission's opening cutscene (`ALL2`, reported as a
  cinematic until then) ended. In gameplay, at night at a burning Lost Lake
  camp, no crowd group was loaded at all; the scan selected the mission's
  own rats (4) and a survivor. The Lost Lake group seen at load time was gone.
- **Derived:** the base save's horde is not active, and members forced into
  its group do not last; the most likely reason is that the story has not
  reached hordes yet (not proven). A horde test needs a later-game save made
  outside a mission near a live horde.
- **Unknown:** whether active horde members are pawns or only crowd meshes
  near the player; what the generators' pause depends on.
- **Cleanup:** lab clones destroyed. The Deck save copy is kept outside the
  repo for the next attempt. Archives: `<archive>/wake-20261108-1315/` to
  `<archive>/wake-20261108-1354/`, `<archive>/crowd-20261108-1339/`.

## A real world horde from a later save (2026-11-08, one PC, one game)

- **Question:** with a later-game save outside a mission, can a world horde be
  woken next to the player, and does the enemy scan take its members?
- **Build:** worktree `anim-mirror-probe` after `2243520`. `wake-horde` info
  also logs the group's offset in `move-by` units; new modes `scan` (the
  ambient event manager and its running events, ambient event markers that
  mention a horde, and crowd groups and generators within 1 km with each
  generator's `Group`/`GroupPtr`) and `hibernate N` (unpause the nearest
  `Horde_Gen_Hibernate` generator, active ones first, and ask it for N
  members 20 m ahead of the player). A rerun build also logs each
  generator's group member count in `scan`. A queue-the-event mode
  (`SetNextAmbientEvent`) was tried and removed: there was no horde marker
  to queue.
- **Setup:** one lab instance, `[Research] PawnEnemies=1`, the Steam Deck's
  `missionstart.sav` (day 823, 50 missions completed, not in a mission)
  copied read-only into the clone. Lab script steps: `move-by` toward the
  group, `time-shift` (+6 h each), the modes above, `crowd-probe` after
  each step. Runs `wake-20261108-1521`, `-1524`, `-1532`, `-1553`, `-1559`,
  and a daytime rerun `-1715` (`hibernate 10` at 10.4 h, then `scan` about
  every 13 s, two `time-shift`s, `scan` again).
- **Save data (decoded with the sibling save editor):** the save has no horde
  on/off flag. Each horde has a `Horde<ID>_HordeGroup` record (POI state and
  `TotalDied`, 0 for every horde here) whose `DefendZone` names its sub-map,
  for example `LostLake/AmbientHordes/11-13_HordeLL296_Westfir` (world cell
  row 11, column 13), and a `Horde<ID>_<Place>_JobScript` record with
  `JobUnlockedTime` 0. The save holds no time of day and no horde position
  finer than the cell. The Deck's in-mission save (`ALL2`) loaded no group.
- **Result:** PASS for waking a horde; FAIL for the enemy scan taking it.
- **Observed:**
  - The save starts 294 m from the Westfir sub-map. Its `Horde_Group`
    (`BendCrowdGroupBP_C`) stays at 0 members and 0 generators by day
    (9.9 h), at night (22.2 h) and 32 m away; `activate` and `generate` have
    nothing to act on. This is the group `wake-horde` picks as nearest.
  - `scan`: 19 to 40 ambient event markers nearby, none of them a horde. The
    sub-map holds `Horde_Gen_Drink`, `Horde_Gen_Eat` and `Horde_Gen_Hibernate`
    (`BendCrowdGeneratorBox_C`, 120 m activation radius), whose `GroupPtr` is
    `HordeLL296_HordeGroup` (`BendCrowdGroup`), not `Horde_Group`. Westfir's
    three are inactive; the Wapinitia Road and Metolius Lava Cave Hibernate
    generators are active and paused.
  - `hibernate 10` by day (10.3 h): the generator turns active and is paused
    again immediately, with 0 members right after the call. After two
    `time-shift`s (22.4 h) the group reported 10 members before the second
    `hibernate 10`, which added none, and the screenshots show a horde
    swarming the player at night until the session ended about 50 s later.
  - Daytime rerun (`-1715`): 0 members right after `hibernate 10` at 10.4 h,
    10 members at the next `scan` 13 s later, still 10 through 16.4 h and
    22.6 h, about 1 min 45 s in all. The screenshot 13 s after the call
    shows the horde swarming the player in daylight.
  - `crowd-probe` during the horde: "the scan streams 0", 0 crowd meshes
    within 80 m, and the 8 pooled `HordeSwarmerPawn_C` hidden 1 to 3 m from
    the player. `frenzy` ran on the controller with no visible change.
- **Derived:** a world horde is a sub-map with its own group and generator
  boxes, not an ambient event. `hibernate N` wakes it by day; night is not
  needed, and the members arrive within 13 s of the call, not during it.
  The visible horde is not taken by the enemy scan, and the
  probe's 80 m mesh count misses it, so the scan gap is real for world
  hordes.
- **Unknown:** what the horde members are (crowd meshes, pooled pawns or
  both) and why the probe counts none nearby; whether the group fills at
  night without `hibernate`; why a second `hibernate 10` added no members;
  why Westfir's generators were inactive while
  its neighbours' were paused.
- **Cleanup:** lab clones destroyed; the Deck save copy is kept outside the
  repo. Archives: `<archive>/wake-20261108-1521/` to
  `<archive>/wake-20261108-1559/`, and `<archive>/wake-20261108-1715/`.

## What a woken world horde is made of (2026-11-08, one PC, one game)

- **Question:** what are the woken Westfir horde's members, and why did
  `crowd-probe` count no crowd meshes within 80 m?
- **Build:** worktree `anim-mirror-probe` after `6414d14`. `crowd-probe`
  measures crowd scene components at their own location
  (`K2_GetComponentLocation`) instead of their owner actor's, counts visible
  ones, and samples visible crowd skeletal meshes within 80 m with their
  owner and mesh asset.
- **Setup:** one lab instance, `[Research] PawnEnemies=1`, the Deck
  `missionstart.sav` from the
  [previous entry](#a-real-world-horde-from-a-later-save-2026-11-08-one-pc-one-game).
  Steps: `wake-horde --arg scan`, `"hibernate 10"` by day, `scan` twice,
  `crowd-probe` after each. Run `wake-20261108-1724`.
- **Result:** PASS for identifying the members.
- **Observed:**
  - Before `hibernate`: no `CrowdSkeletalMeshComponent`. 13 s after it, the
    group has 10 members and there are 10 `CrowdSkeletalMeshComponent`s,
    all visible, 1 to 4 m from the player, through the two later probes.
  - All 10 belong to one actor, `BendCrowdSkeletalMeshActor_SwarmerB_C_0`,
    whose own location is 1380 m away; their meshes are `swarmer_horde_b`,
    `_c`, `_f` and `_g`.
  - The 988 `BendCrowdSharedAnimSkeletalMeshComponent`s stay invisible with
    none within 80 m, so they are not the horde members here.
  - The 8 pooled `HordeSwarmerPawn_C` stay hidden near the player; the scan
    streams 0.
- **Derived:** a woken horde's members are crowd mesh components on a
  shared crowd actor, not AI pawns, so the enemy scan, which takes only
  `BendAIPawn`s, cannot see them. The earlier probe's 0 within 80 m came from
  measuring the owner actor.
- **Unknown:** whether larger hordes use the same actor and component
  pool; how a member's animation state and death can be read from its
  component; whether members are ever promoted to the pooled pawns in combat.
- **Cleanup:** lab clone destroyed. Archive: `<archive>/wake-20261108-1724/`.

## Reading a woken horde's members (2026-11-08, one PC, one game)

- **Question:** what state of a woken horde's members can the host read for
  streaming (position, facing, animation, death), and can a member be
  promoted to a full pawn that the enemy scan already streams?
- **Build:** worktree `anim-mirror-probe` after `3d51d95`. New
  `wake-horde` modes: `members` (each visible `CrowdSkeletalMeshComponent`
  with location, yaw, mesh, `AnimationMode`, `AnimScriptInstance`, its
  `CurrentAsset`, `GetPosition` and `GetPlayRate`; the crowd manager's
  `GetClosestIndividualHordeMembersPositions`; the group's controller and
  `GetAnyMember` handle) and `promote` (the same, then
  `RequestPromoteCrowdMember_Immediate` on that handle, 30 s, 100 m).
- **Setup:** one lab instance, the Deck `missionstart.sav`, steps
  `hibernate 10` by day, `members`, `promote`, `members`, `crowd-probe`
  after each. Run `wake-20261108-1731`.
- **Result:** PASS for position and facing; FAIL for animation state and for
  promotion.
- **Observed:**
  - 10 visible members, 1 to 4 m from the player, each with its own yaw
    that changes between probes, and meshes `swarmer_horde_a` to `_h`.
  - Every member has `AnimationMode` 0, no `AnimScriptInstance`, and
    position and play rate 0: its animation is not driven by an engine anim
    instance.
  - `GetClosestIndividualHordeMembersPositions` lists 0 positions with the
    horde around the player.
  - The group `HordeLL296_HordeGroup` has 10 members, 10 alive, 0 died, and
    controller `BendCrowdController_4`; `GetAnyMember` returns handle 32768.
  - `promote`: the call runs and returns no pawn; the 8 pooled
    `HordeSwarmerPawn_C` stay parked and the scan streams 0.
- **Derived:** the host can stream each member's position and facing from
  its component; the guest has to animate members itself (for example from
  their movement), because their animation is not readable through
  reflection. Promotion gave no pawn here, and only 8 horde pawns were
  pooled in every run, far fewer than a horde, so it is not the main route
  to the guest; why it returned none is not known (the handle does reach a
  real member, see the next entry, and `SetCrowdPromotionMode` was not
  tried).
- **Unknown:** how a member's death shows on its component (hidden,
  removed or reused); what promotion needs (a promotion mode, combat or
  a free pooled pawn); whether the crowd manager's position list covers another horde
  type.
- **Cleanup:** lab clone destroyed. Archive: `<archive>/wake-20261108-1731/`.

## Killing a woken horde member with fire (2026-11-08, one PC, one game)

- **Question:** how does a horde member's death show, on its component and
  in its group's counts?
- **Build:** worktree `anim-mirror-probe` after `6f20c49`. New `wake-horde`
  mode `burn`: the crowd manager's `AddStatusEffect` with
  `MolotovFireStatusEffect_C` on the handle from the group controller's
  `GetAnyMember`, 10 s, at 100 per second in the first run and
  `max(1000, 2 × GetCrowdMemberMaxHealth)` in the second; `members` also
  logs hidden member components within 80 m.
- **Setup:** one lab instance, the Deck `missionstart.sav`, steps
  `hibernate 10` by day, then `members`, `burn`, `members`, `members`,
  `burn`, `members`, `crowd-probe` after each. Runs `wake-20261108-1738`
  and `-1743`.
- **Result:** FAIL: no member died.
- **Observed:**
  - `GetAnyMember` returns handle 32768 every time, and the burn lands on a
    real member: the screenshots after the call show one, then several,
    horde members on fire next to the player, still burning about 65 s
    later, well past the 10 s duration.
  - Member max health is 200; at 1000 per second the group still has 10
    members, 10 alive and 0 died, and all 10 components stay visible, with
    none hidden, through both runs.
- **Derived:** the handle is valid for status effects, so 32768 is a member
  handle and not an empty one. Fire from `AddStatusEffect` shows on the
  member but did not kill it here; how a death shows is still unknown.
- **Unknown:** why burning did no lethal damage (the effect's owner or
  instigator, the player's god mode, or damage only from real hits); what
  a member's death does to its component.
- **Cleanup:** lab clones destroyed. Archives:
  `<archive>/wake-20261108-1738/`, `<archive>/wake-20261108-1743/`.

## Scripted drop-in, drop-out and rejoin (2026-11-29, one PC, two games, LAN)

- **Question:** can a guest join, leave, play its own save, rejoin from
  gameplay and crash out without a restart, while neither game's real saves
  change?
- **Build:** working tree after `262cd6d`, protocol v14. Lab scenario
  `dropinout` (`tools/lab/scenario.py`), started with `labctl.py run`.
- **Setup:** two lab clones of the same base copy on the Linux lab PC, UDP
  over loopback, both on the base save (story `fa97ef49`, 0 of 203). The
  second game runs in the second Steam home, logged into the same account.
  Each check reads `snapshot` JSON from both games; real save hashes are
  checked around the session.
- **Result:** FAIL, FAIL, PASS, PASS, then a PASS rerun, with a fix after
  each failure:

| Run | Result | Cause or change |
|---|---|---|
| `dropinout-20261129T003931` | FAIL | The rejoin never requested the host's save: the guest's transfer state survived the sandbox release. Fix: reset the transfer state when the sandbox releases. The own-saves check also ran while the guest was still in the session; it now runs after the release. |
| `dropinout-20261129T005828` | FAIL | After the guest crashed the host kept a live, hidden avatar of it. Fix: the disconnect path (goodbye and 5 s timeout) forgets the partner's avatar, bike and replicas. |
| `dropinout-20261129T011245` | PASS (26 of 26) | But the log showed weak spots: the rejoin checks passed before the host save had loaded, auto-continue gave up before the title menu appeared, and load verification read a fresh-game hash before the pawn existed and reloaded a second time. Fixes: the settled check also needs the save no longer pinned; auto-continue counts only while the title menu shows; verification retries until the pawn exists (60 s). |
| `dropinout-20261129T013113` | PASS (26 of 26, 564 s) | Auto-continue pressed Continue itself; the first verification matched. |
| `dropinout-20261129T035941` | PASS (26 of 26) | Rerun with story datagram v4 (see the distance section below): join and rejoin signatures matched (`0cb9fb73`). |

- **Observed** (last run):
  - Join from the title: save request to the host's avatar about 2 min, most
    of it the game's own load (7.7 MB snapshot installed in 26 s).
  - Leave: the host logged the goodbye at once and removed the avatar. The
    guest returned through `BendGameMode.GoToMainMenu` in 10 s
    (`ClientReturnToMainMenu` hung in earlier runs), and the sandbox released
    on the title menu 55 s later; Continue then loaded the guest's own save.
  - Rejoin from gameplay: save request to standing beside the host in 32 s,
    an in-place reload with no title menu.
  - Forced termination (the guest game was killed 9 s after the rejoined
    guest reached the host): the host logged the disconnect after the
    timeout and kept playing without the avatar. This was not a natural
    crash, and the lab no longer terminates games to reproduce it.
  - The guest's guarded save hashes and the base copy were unchanged at
    their checks; the guest's own solo play was allowed to autosave between
    guarded sessions.
- **Derived:** the save folder follows the Steam user ID read at Steam
  init. The lab's second game has no Steam user and reads
  `Saved\SaveGames`, which is why its own saves were missing after the
  release until `lab.sh` seeded that folder too. Real players each have
  their own Steam user, so they use their own folder.
- **Unknown:** Steam lobbies, two PCs, more than two players, a rejoin while
  the host is in a mission, and a crash in other states (in a mission,
  on the bike, mid-reload).
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/dropinout-20261129T*/`.

## A guest starting the host's next mission (2026-11-29, one PC, two games, LAN)

- **Question:** when a guest joins a host who stands in a story mission's
  start trigger, does the guest start that mission itself, and does a host
  mission start keep the session?
- **Build:** working tree after `262cd6d`, protocol v14. Lab scenario
  `story` (`tools/lab/scenario.py`). The host loads a later save (story
  `daadd7e6`, 70 of 204) that stands the player inside PBC2's start trigger
  (mission 56); the guest's own save is the base save (`fa97ef49`, 0 of 203).
- **Result:** FAIL, discovery, PASS, FAIL, PASS:

| Run | Result | Cause or change |
|---|---|---|
| `story-20261129T014700` | FAIL | The guest arrived inside the trigger, started PBC2 locally and saved it: its story forked (`3adb433d`) and the intro moved it about 35 m away. |
| `story-20261129T015656` | Discovery (`MissionDiscovery=1`) | The start chain: the trigger's begin-overlap events, `BP_MissionTrigger_C.OnFadedToBlack_MM_Event_0`, `BP_MissionManager_C.BeginMission(MissionID)`, then a type-1 save (`missionstart.sav`). Fix: on a guest playing the host's save, the `ProcessEvent` hook drops mission-trigger begin-overlap events and `BeginMission` once the pawn exists and no load is running; if a black fade was already up, it lifts it after 1 s. |
| `story-20261129T020816` | PASS (20 of 20) | The guest logged the blocked trigger at load, stood 1.8 m from the host and kept the host's story. |
| `story-20261129T021819` | FAIL (host check only) | Moving the host out of the trigger and back with `move-by` did not refire it; all guest checks passed. The scenario now starts the mission with `BendGameMission.StartMissionFromID`. |
| `story-20261129T023033` | PASS (25 of 25) | The host started PBC2; the guest showed the partner's mission as 56, ran no copy 30 s later and stayed connected. |

- **Observed** (last run): the guest logged `mission: not starting a mission
  trigger here; the host starts story missions` and never ran a mission
  script; the host's story changed to `3adb433d` when PBC2 started while the
  guest kept `daadd7e6`, with no catch-up pending (catch-up waits until the
  host's mission ends). After leaving, the guest loaded its own save
  (`fa97ef49`, 0 of 203) and the base copy was unchanged.
- **Derived:** teleports do not raise begin-overlap on a trigger the pawn is
  already inside, so a guest blocked once stays blocked until it walks out
  and back in.
- **Unknown:** whether the guest catches up to the host's story after the
  host finishes the mission; a mission loaded from a mid-mission save on
  the guest (believed not to call `BeginMission`); side activities that
  start without `BP_MissionTrigger_C`; Steam and two PCs.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/story-20261129T*/`.

## Distance, the play area and story-signature drift (2026-11-29, one PC, two games, LAN)

- **Question:** do the players stay joined and in sync when they walk far
  apart, and what makes the guest's story signature differ from the host's
  without any story progress?
- **Build:** working tree after `262cd6d`, protocol v14. Lab scenarios
  `coop` (both players on the base save, story 0 of 203) and `edges` (the
  host alone walks 100 m steps out from the start in four directions with
  `move-by`, probing the story wherever its signature changes).
- **Result:** FAIL, FAIL, discovery, discovery, PASS, PASS:

| Run | Result | Cause or change |
|---|---|---|
| `coop-20261129T024110` | FAIL (38 of 39) | A single 2000 m `move-by` found no ground for 4 s; the guest's pawn vanished and respawned 41 s later beside the host. Moves now go in steps of at most 300 m, and each step must land where it was sent. |
| `coop-20261129T025313` | FAIL | The guest's pawn was lost again about 1300 m east, and the end-of-run story check failed: host `fa97ef49`, guest `a2e8424b`, both 0 of 203 complete. The guest's signature followed its position. |
| `edges-20261129T031554` | Discovery (`MissionDiscovery=1`) | Just before each loss the game raised `ReceivePreSaveGameLoaded(bIsCheckpoint)`: leaving the prologue's play area (`BendBoundaryFailureComponent`, `BP_ControlOutOfBounds_C`) reloads the checkpoint. The edge lies about 1100 m east, 600 m north, 500 m west and 1300 m south of the base save's start. |
| `edges-20261129T032258` | Discovery | The host's signature changed at 600 m east when `BZ_NJ_01-JobData` went from state 0 to 2 (active), and at 1000 m when the ambush zone `CA_AZ_03-JobData` went from 1 to 2. No objective of a story job changed. |
| `coop-20261129T033549` | PASS (50 of 50) | The signature now counts open-world activities only when complete (story datagram v4). The distance phase stays inside the play area (100, 399 and 799 m), then the guest deliberately walks out. |
| `story-20261129T034959` | PASS (25 of 25) | The `story` scenario rerun on v4: the later save now reads `435582d4` (70 complete) on both games after the join, and the guest kept it through the host's PBC2 start. |

- **Observed** (last run):
  - At 399 m the host showed the guest as separated, and the 4 enemies near
    the guest streamed to the host as replicas.
  - Walking out past about 1100 m east reloaded the guest's checkpoint; the
    guest respawned at the start, both games stayed connected, each rebuilt
    the other's avatar, and the signatures still matched (`0cb9fb73`).
  - Teleports both ways landed within 15 m; the signatures matched at the end.
- **Derived:**
  - Before v4, each host save taken with a different set of active zones
    would have given the guest a mismatching saved signature: the guest
    would reload the host's save and be pulled to the host with no story
    progress at all. Open-world activities (`IZ_*`, `*_AZ_*`, `NERO_*`,
    `Horde*`, `BZ_*`) now count only once complete.
  - Earlier "pawn fell" and "gave up after 1.5 km" results in this log were
    probably the same play-area reload.
- **Unknown:** the play area after the prologue (`edges-late`); whether a
  `BZ_*` job is ever story progress; a guest reaching the edge of the
  host's streamed world on two PCs; Steam.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/coop-20261129T*/`, `<archive>/edges-20261129T*/`.

## Guest catch-up and mission transitions (2026-11-29, one PC, two games, LAN)

- **Question:** when the host's story moves on in free roam, does the guest
  load the host's new save and return to the host? What does the guest do
  while the host plays a story mission that chains into the next one?
- **Build:** working tree after `262cd6d`, protocol v14, story datagram v4.
  Lab scenario `catchup` (`tools/lab/scenario.py`) on the later save (story
  `435582d4`, 70 of 204 complete). The host completes an open job with
  `mission-act HS_CJ_EC_01-JobData.CompleteTheJob`, starts PBC2 (mission
  56) with `StartMissionFromID`, and ends it with
  `mission-act ActiveMission.Start_Ending_Mission`.
- **Result:** FAIL ×3, discovery, FAIL ×5, FAIL (scenario bug), PASS:

| Run | Result | Cause or change |
|---|---|---|
| `catchup-20261129T041638`, `043028`, `044151` | FAIL | No job script for PBC2: story missions run as `BendGameMission.ActiveMissionScript`, not through a job's `JobScriptReference`. `mission-act` gained the `ActiveMission` owner. |
| `catchup-20261129T045318` | Discovery | PBC2's script is `PBC2_MissionScriptBase` (class `BP_MissionScriptBase_C`); its function names contain spaces (`Start Ending Mission`, `Init Mission Objectives`, `DebugForceObjectiveStage`). `ActiveMission.?` now lists them, and `_` matches a space. |
| `catchup-20261129T050408` | FAIL | `Start Ending Mission` ended PBC2, which chained straight into PBC3 2.5 s later (host save `ac3383ef`). The host's game exited about 3 s later. |
| `catchup-20261129T051626` | FAIL | The host's game exited about 30 s after the PBC2 start. The shipping game wrote no UE log or crash report; Wine and UE logs are now archived, and the ASI logs unhandled faults and process exit. |
| `catchup-20261129T052936` | FAIL | `fault: exception 0xc0000005 at TheysGone.asi+0xf4b0c (read 0xffffffffffffffff)`. A `-g` rebuild symbolized it as `ue::FindChild` ← `GetProp` ← `SendEnemy`: the host streamed an enemy pawn that the mission transition had freed. Fix: `ue::GetProp` reads nothing from an object that is no longer live. |
| `catchup-20261129T054614`, `055643` | FAIL | The host survived the transition. PBC3 ignored `Start Ending Mission` before and after its first objective, retried for over 5 minutes. PBC2 ignores it until its objectives are set up, 30–50 s after the start. The scenario now tests catch-up after a free-roam job, and only waiting during the mission chain. |
| `catchup-20261129T061151` | FAIL (scenario bug) | The guest caught up in about 35 s, but the check took its baseline after the host's autosave, which follows the job completion within 40 ms. The baseline is now the host's hash before the change. |
| `catchup-20261129T063001` | PASS (26 of 26) | Catch-up after the host's job, and waiting through PBC2 → PBC3. |

- **Observed** (last run):
  - The host's `CompleteTheJob` moved `HS_CJ_EC_01-JobData` from state 2
    to 4 and the host autosaved `7242b6f9` (71 complete) 65 ms later.
  - The guest requested the host's save 7 s later, reloaded it in place
    (`ReloadBecauseOfJobFailure`), verified `7242b6f9` and stood 1.2 m from
    the host 31 s after the host's completion; both avatars returned.
  - Starting PBC2 paused 22 open-world jobs (state 2 → 3) and the host
    saved `4da4302e`. The guest logged `waiting for the host to finish
    mission 'PBC2'`, then `'PBC3'` after the chain, ran no mission copy,
    kept `7242b6f9` and stayed connected; the avatars held on both games.
  - The guest's own saves and the base copy were unchanged.
- **Derived:**
  - Any mission transition can free enemy pawns between the enemy scan and
    the send; every reflected property read now checks the object first.
  - Steam's assert dumps in `/tmp/dumps` appear in passing runs too, so
    they are not crash evidence.
- **Later-save play area** (`edges-late-20261129T041040`, host alone,
  `move-by` in 300 m steps): the pawn was lost at 2200 m east, 1700 m
  north, 500 m west and 500 m south of the later save's start, and
  respawned about 12 s later each time. That run logged no boundary
  reload, so whether these are play-area edges, falls or streaming that
  `move-by` outran is unknown.
- **Unknown:** guest catch-up after a host mission ends with no chained
  mission (needs a mission that `Start Ending Mission` completes on its
  own); natural enemies and hordes near the later save; Steam and two
  PCs. Joining while the host is inside a mission: see the next section.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/catchup-20261129T*/`, `<archive>/edges-late-20261129T*/`.

## Joining while the host plays a story mission (2026-11-29, one PC, two games, LAN)

- **Question:** can a guest drop in while the host is inside a story
  mission, and stay with the host without a mission of its own?
- **Build:** working tree after `262cd6d`, protocol v14, story datagram v4.
  Lab scenario `midjoin` on the later save (story `435582d4`): the host
  starts PBC2 (mission 56) with `StartMissionFromID`, the guest joins from
  the title 10 s later, and the host ends PBC2 with
  `ActiveMission.Start_Ending_Mission`, which chains into PBC3.
- **Result:** FAIL, discovery, PASS:

| Run | Result | Cause or change |
|---|---|---|
| `midjoin-20261129T070848` | FAIL | The guest downloaded the host's newest save, the mission-start autosave, and Continue loaded it. Its screen stayed black for about 30 s (the mod lifted the fade 4 times), then PBC2's script ran on the guest alone and kept running after the host chained into PBC3. Joining, avatars, a matching story signature (`0449267e`) and standing beside the host (1.2 m) passed. |
| `midjoin-20261129T071913` | Discovery | With `MissionDiscovery=1`, loading the save starts the mission without `BeginMission`: `BP_MissionManager_C.ReceivePostSaveGameLoaded` → `BP_MissionTrigger_C.ReceiveBeginPlay` → `BP_MissionManager_C.HandleIntroCin` → `BP_MissionTrigger_C.AsynchLoad` → `BP_MissionScriptBase_C.ReceiveBeginPlay`, then the intro. The guest-side mission-start block never sees it, and the guest has no pawn yet. |
| `midjoin-20261129T073748` | PASS (24 of 24) | The host keeps the snapshot it built in the open world and serves it while it plays a story mission, and announces that snapshot's progress. |

- **Observed** (last run):
  - Each host builds an open-world snapshot 3 s after entering gameplay
    or after a save outside a story mission, on a worker thread (5 files,
    3.4 MB, about 10 ms).
  - Starting PBC2 saved `0449267e` 3 s after that build. The host then
    announced `435582d4` (`announcing the open-world save's progress`) and
    offered the open-world snapshot to the guest.
  - The guest loaded it from the title, verified `435582d4`, ran no copy of
    PBC2 (no mission code, no black screen) and stood 1.8 m from the host.
    It saw the host's mission (56) and stayed with it for 30 s.
  - The host chained into PBC3 (save `ac3383ef`); the guest stayed
    connected on `435582d4` without reloading. The avatars held on both
    games; the guest's own saves and the base copy were unchanged.
- **Derived:**
  - A save loaded during a mission brings that mission's state with it, so
    no guest-side hook can make a mission-start save safe. The open-world
    save is the only one a guest can join on.
  - A host that just loaded a save now announces its progress as saved
    progress, so a guest can verify the first save it downloads.
- **Unknown:**
  - A host that loads straight into a mission save has no open-world
    snapshot and still shares the mission save.
  - A story mission started within 3 s of an open-world save leaves the
    previous open-world snapshot in place, so the guest gets older progress.
  - The guest's catch-up at the host's first save after a mission that
    ends without chaining (PBC3 does not end through the debug path).
  - Steam and two PCs.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/midjoin-20261129T*/`.

## Fast-travel regroup and far teleports (2026-11-29, one PC, two games, LAN)

- **Question:** when the host fast travels, does a guest nearby arrive with
  it, and can a guest far away reach the host with a teleport?
- **Build:** working tree after `262cd6d`, protocol v14. Lab scenario
  `travel` (`tools/lab/scenario.py`) on the later save (story `435582d4`,
  70 of 204). The host fast travels with the new `fast-travel` debug
  command, which calls the game mode's `RequestFastTravel` without the map.
- **Design:** only real fast travel is followed. The guest follows when it
  was within 400 m of the host's departure point and the host lands within
  80 m of a `MapLocationFastTravelActor`; it then calls `RequestFastTravel`
  for itself beside the host (`FollowTravel=1`, default). Not after a host
  death or respawn; a pending follow expires after 60 s. Any other host jump
  only shows "<host> is far away now; press F7 to join them".
- **Result:** PASS with a gap, FAIL, FAIL, FAIL, PASS:

| Run | Result | Cause or change |
|---|---|---|
| `travel-20261129T084654` | PASS (30 of 30), with a gap | Travel together and apart worked, but the far teleport had not finished: the guest was still held on the host's position (0.0 m) and the "beside" check matched an older line. The hold limit for partner teleports went from 30 to 60 s, and the scenario now waits for the move to end and requires a placement line after the teleport. |
| `travel-20261129T091644` | FAIL | Held exactly on the host for 18.8 s, the guest overlapped the host's stand-in for it, which pushed the host's pawn up 4 m until the host lost its pawn and respawned. Fix: the local pawn and the stand-in ignore each other when moving (`IgnoreActorWhenMoving`), and the hold waits 3 m beside the host until the ground loads. |
| `travel-20261129T092837` | FAIL (log check) | No shove; the guest ended 3.1 m from the host. The game autosaved and rebuilt the guest's pawn at the held spot, and the move gave up when the pawn vanished, so no placement was logged. A partner teleport now waits for the new pawn. |
| `travel-20261129T094036` | FAIL (one check) | The teleport landed beside the host after 48.3 s (1.8 m). The new check that a far guest takes no hits failed: a 40-point "partner enemy hit" with no enemy near. |
| `travel-20261129T095151` | PASS (31 of 31) | Each new stand-in's health dropped 200 to 160 once, 1.5–23 s after spawning; the host now records a `MaxHealth` change as a rescale (`rescaled to 160.0 of 160.0; not a hit`, twice) instead of forwarding it. |

- **Observed:**
  - 33 fast-travel locations exist on the later save, 18 of them available.
    `RequestFastTravel(PlayerTransform, BikeTransform, None)` moved the host
    and its bike 1391 m to `CA_AZ_01_AmbushCamp_MiniMapFastTravelLocation2`.
  - The guest logged that it was following, arrived 18–22 s later 1.5 m
    from the host with its bike 4.3–4.5 m away, kept the host's time of day
    (12.20 vs 12.18) and both games showed the partner again.
  - A guest 450 m away stayed put (`not following (we were apart)`) when
    the host travelled 1319 m to `BendEncampmentActor_SalomeHotsprings_5`,
    and its teleport (1765 m) landed beside the host after 48 s while the
    terrain streamed in. In one run the game saved and rebuilt the guest's
    pawn during that hold; the guest still landed 3.1 m away.
  - The stand-in's 40-point drop matches `BendAIPawn`'s light and weather
    health scaling (`MaxHealthBright`, `MaxHealthDark`, weather
    multipliers); `MaxHealth` changed with it. Story and both games' saves
    were unchanged.
- **Derived:** the stand-in had been forwarding this rescale to guests as an
  enemy hit in every session, at any distance. It explains the 40-point hit
  a far guest took in the first run. The stand-in is placed on the guest
  every tick, so it now has its movement disabled as well.
- **Unknown:** the fuel cost and the destination name the map's own fast
  travel passes; a guest fast travelling on its own (the host does not
  follow); travel during a story mission; Steam and two PCs. Whether the
  pinned stand-in still takes melee hits: enemies target it (`coop` run
  below), but no hit was seen in that run.
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/travel-20261129T*/`.

## Lab regression runs on the travel build (2026-11-29, one PC, two games, LAN)

| Run | Result | Cause or change |
|---|---|---|
| `catchup-20261129T080659` | PASS (26 of 26) | Unchanged. |
| `coop-20261129T083710` | PASS (50 of 50) | The host's 300 m debug walk now only shows the far-away notice; teleports logged a placement beside the partner. |
| `dropinout-20261129T081702` | FAIL | The guest's own game autosaved 1.7 s after loading its world, before the save guard snapshot. The scenario now waits for the guest's saves to settle (`settle_saves`) before guarding them. |
| `dropinout-20261129T090614` | PASS (26 of 26) | |
| `story-20261129T082636` | FAIL (host crash) | At the PBC2 start, the enemy scan read a freed class's super pointer (`ue::Super` from `ClassIsA` from `EnemyClassKind`, symbolized with a `-g` build of the same `.text` size). `ClassIsA` now checks each class with `IsLive` and stops after 64 levels; `EnemyClassKind` does not cache a class that is not live; the guest's suppression scan skips such objects. |
| `story-20261129T085619` | PASS (25 of 25) | |
| `coop-20261129T100304` | PASS (51 of 51) | With the pinned stand-in, the rescale check and the new engagement check: 2 of 8 debug-spawned enemies targeted the guest's stand-in; no hit reached the guest within the 45 s window, so damage through a pinned stand-in is not yet shown. |

## Shared sleep and encampment placement (2026-11-29, one PC, two games, LAN)

- **Question:** can a connected guest sleep, and does the other player's
  clock follow either player's sleep?
- **Build:** working tree after `262cd6d`, protocol v15. Lab scenario
  `sleep` (`tools/lab/scenario.py`) on the later save (story `435582d4`,
  70 of 204). The host fast travels to Iron Mike's
  (`BendEncampmentActor_IronMikes`), the guest follows, then each player in
  turn uses the bedroll `BP_Interact_Sleep_114` through the new `interact`
  debug command, which calls the interactable's `OnInputSucceeded`.
- **Design:** a guest sleeping in a bed (`BendPlayerController.IsSleeping`,
  or a clock running faster than 0.2 game h/s) sets the new `kSleeping`
  state flag, stops applying the host's time and sends its own clock. The
  host moves its clock with `SetWorldTimeOfDay` (advancing the day when the
  target is earlier), unless a mission or cinematic runs on the host; both
  players then get a notice instead. The host's sleep needs no change: world
  sync already carries its clock.
- **Result:** probe runs, then FAIL, PASS with gaps, PASS; then the mission phase, FAIL and PASS:

| Run | Result | Cause or change |
|---|---|---|
| `sleep-probe-20261129T101634` | discovery (host only) | An object and reflection dump at an ambush camp found `BP_Interact_Sleep_C` and `BendPlayerController.IsSleeping`. |
| `sleep-probe-20261129T102125` | no result | No bedroll within reach; the probe now fast travels to Iron Mike's first. |
| `sleep-probe-20261129T103240` | no result | The guest stayed at the title menu for 900 s (lab flakiness); the rerun loaded. |
| `sleep-probe-20261129T105023` | probe (protocol v14) | Host sleep 13.39 → 18.26 and the guest followed. Guest sleep 13.02 → 13.37: its bed ran the clock at about 1.2 h/s, but `ApplyWorldSnapshot` reset it to the host's time every 0.5 s. |
| `sleep-20261129T110820` | FAIL (one check) | Both sleeps were followed (guest 12.16 → 18.06, host 18.05). The guest's black screen at the encampment outlasted the 90 s regroup limit, so "guest follows the fast travel" failed. The limit is now 240 s, with a log line once the guest is at the spot. |
| `sleep-20261129T112222` | PASS (21 of 21), with a gap | Arrived after 85.2 s, but `SpotBeside` found no spot, so the guest and its bike stayed on top of the host. |
| `sleep-20261129T113543` | PASS (21 of 21), with a gap | New failure counts: "no room" for 23 of 24 candidates at Iron Mike's and 22 at the bedroll. `SpotBeside` raised the room test by the center's own height above the floor, which is about 0 for a bedroll, and a complex trace can hit the host's mesh, so the capsule test sat in the floor. It now tests at a fixed 100 cm above the floor it found. |
| `sleep-20261129T114823` | PASS (21 of 21) | The player and bike were placed beside the host after 106.7 s; the `interact` command reached the bedroll from beside it. Guest sleep 12.11 → 18.04, host 18.03; host sleep 18.3 → 7.2 across midnight, followed by the guest. |
| `sleep-20261129T123022` | FAIL (two checks) | New phase: the host starts PBC2 and the guest sleeps. The host stayed on the mission's 17.00, but logged no refusal: in the mission's opening cinematic it sends no world state, so its sleep check never ran. The guest restored its own pre-session time (10.01) for the cinematic, the old behavior whenever the host's world state paused, and tracked no sleep. Now the host refuses whenever it has no snapshot, and the guest keeps its current sky and tracks its sleep while the host pauses; it restores its own time only on disconnect. |
| `sleep-20261129T124545` | PASS (29 of 29) | Guest sleep 17.14 → 20.05 during PBC2 was detected; the host logged "not followed during a mission or cinematic" and stayed on the mission clock; the guest returned to the host's 17.19 after waking. |

- **Observed:**
  - `BP_Interact_Sleep_C` fast-forwards to the next dusk or dawn (about
    18.0–18.3 or 6–7.2) at about 1.2 game h/s, against about 0.007 h/s for
    the normal day cycle. `IsSleeping` was 1 for the whole sleep.
  - With the fix, the host's clock trailed the guest's by at most 0.01 h and
    both woke at the same time. Story and both games' real saves were
    unchanged.
  - After the host fast travels to an encampment, the guest's pawn is at the
    spot within about 1 s, but `GetIsBlackScreenActive` stays true for
    80–130 s on this PC (18–24 s at ambush camps).
  - PBC2's start set the host's clock to 17.00 and opened with a cinematic
    of about 45 s, during which the host's world snapshot is paused.
- **Derived:** the long black screen is probably encampment streaming with
  two games sharing one PC's disk and GPU; it is not shown on two PCs.
- **Unknown:** a guest sleeping while the host's mission runs outside a
  cinematic (same refusal rule, not run separately); sleeping in other beds
  (motel rooms, camp beds); Steam and two PCs.
- **Regression runs:** `travel-20261129T120008` PASS (31 of 31; placed
  beside the host after 20.4 s at the ambush camp, the far teleport after
  50 s) and `coop-20261129T121014` PASS (51 of 51). With the guest keeping
  its sky during host cinematics: `story-20261129T130023` PASS (25 of 25)
  and `midjoin-20261129T130949` PASS (23 of 23).
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/sleep-20261129T*/`, `<archive>/sleep-probe-20261129T*/`.

## Host enemies attacking a guest the host has left (2026-11-29, one PC, two games, LAN)

- **Question:** once the host walks away from a fight, do the host's
  enemies attack the guest's stand-in, and do the hits reach the guest?
- **Build:** working tree after `262cd6d`, protocol v15. New lab scenario
  `standin` on the base save: the host turns on god mode and spawns a debug
  pack of 8 swarmers 6–8 m ahead; the guest steps into the pack; the host
  backs off 60 m in 30 m steps. The verdict counts only hits sent after the
  host has left.
- **Result:** a misleading PASS, three FAILs, then two PASSes:

| Run | Result | Cause or change |
|---|---|---|
| `standin-20261129T132052` | PASS (16), misleading | The one hit (swing from 79 cm, 12 damage) came before the host moved. The host's single 60 m `move-by` counted as travel (over 50 m), which rebuilt the avatar and the stand-in. The scenario now moves in 30 m steps and counts hits only after the host has left. |
| `standin-20261129T132855` | FAIL | Same artifact; also, the 15 s report counted enemies with no target as targeting the partner while the stand-in was absent (both pointers null). Fixed. |
| `standin-20261129T134043` | FAIL | No rebuild. 2 enemies targeted the stand-in and none swung at it for 90 s; 6 chased the host. The report now gives the nearest attacker's distance. |
| `standin-20261129T135117` | FAIL | 1 enemy targeted the stand-in from 66 cm for 90 s without a `MeleeArmed` notify. Every 0.5 s the host re-sent `SetAwarenessOfPawn` and `SetFactionValueOfPawn` to each enemy nearer the stand-in than the host, including ones already targeting it. It now skips those. |
| `standin-20261129T140203` | PASS | 7 of 8 enemies targeted the stand-in; within 12 s of the host leaving, 5 swings from 68–100 cm were forwarded and the guest went 121.9 → 61.9. |
| `standin-20261129T141911` | PASS (19) | Repeat: 5 of 8 enemies on the stand-in, 5 hits on the guest over the run; the first after the host left was a swing from 158 cm. |

- **Observed:** the stand-in's attack manager is `AttackMgr_Swarmer_C`, the
  swarmer's own, not the player's `AttackMgr_Deacon_C`; freakers still
  attacked it once the repeated awareness calls stopped. The nearest
  attacker's `GetAwarenessOfPawn` read 2, then 1, in the passing run.
- **Derived:** repeating the awareness or faction call probably restarts
  the attacker's approach or attack decision. Which of the two calls does
  it was not isolated. In the earlier passing runs the host stood beside the
  guest, so most enemies were not nearer the stand-in and were not re-sent.
- **Unknown:** natural (non-debug) enemies; other enemy types; stealth
  missions (the same skip applies before the stealth rule); Steam and two
  PCs.
- **Regression runs:** `coop-20261129T140939` PASS (51 of 51; the pack split 5 on the stand-in and 3 on the host).
- **Cleanup:** lab clones destroyed after each run. Archives:
  `<archive>/standin-20261129T*/`.

## Natural horde replication probe (2026-11-29, one PC, two games, LAN)

- **Question:** does the guest see the host's natural crowd horde, and can
  the guest create native crowd components for a future mirror?
- **Build:** protocol v15, ASI SHA-256
  `d3647cb6c5fa2a127da0472edaf66ea9a3133841b179eca78be62ee8b7a55310`.
  The `horde` lab scenario used the later free-roam save and the Westfir
  Hibernate generator; one call is capped at 60 members.
- **Result:** FAIL for host-to-guest replication; PASS for guest-local
  generation and save safety.
- **Observed:**
  - Both games reached gameplay, loaded the host's save, rendered the
    partner, and matched story signature `435582d4` (70 entries).
  - The host generated 60 visible `CrowdSkeletalMeshComponent`s. Before
    the local-generation probe, the guest had 0; the screenshot shows the
    host's crowd but no crowd on the guest.
  - The guest then unpaused its local Hibernate generator and generated
    60 visible crowd components. Its screenshot shows the native crowd
    meshes beside the guest. The generator was paused again while the
    components remained visible.
  - The ordinary enemy stream separately reported 8 replicas; these did
    not make the host's 60 crowd components appear on the guest.
  - Both debug sessions ended with god mode disabled. The guest's own saves
    and the base save copy were unchanged.
- **Derived:** local native crowd generation works in the host-save guest
  world, so the gap is transport and remote-state application rather than
  the guest's inability to render these meshes. This does not yet prove
  that component transforms can be driven remotely or that the crowd
  animation will follow them.
- **Unknown:** stable member identity through component reuse, remote
  transform/mesh updates, member death/removal, performance at 100+ members,
  and Steam/two-PC behavior.
- **Next:** mirror member identity, mesh variant, position and facing onto
  guest-local crowd components; then verify lifecycle, 100+ members, and
  send rate/frame time. Real-hit death behavior remains open.
- **Cleanup:** the disposable host and guest clones were destroyed after
  the run. Archive: `<archive>/horde-20261129T160550/`.

## Natural horde replication at 100+ members (2026-11-29, one PC, two games, LAN)

- **Question:** can two generator calls produce a 100+ horde, and does it
  appear on the guest without generating a separate local crowd?
- **Build:** protocol v15, ASI SHA-256
  `d3647cb6c5fa2a127da0472edaf66ea9a3133841b179eca78be62ee8b7a55310`.
  The `horde` scenario used the later free-roam save and the Westfir
  Hibernate generator; each call requested 60 members.
- **Result:** FAIL for host-to-guest replication; PASS for guest-local
  generation and save safety.
- **Observed:**
  - Both games joined the host save, rendered each other, and matched story
    signature `435582d4` (70 entries).
  - The host had 120 visible crowd components; the guest had 0 before its
    local-generation probe.
  - The guest independently generated 120 visible crowd components using
    the same local Hibernate generator.
  - The host group controller reported 120 members alive, but
    `GetClosestIndividualHordeMembersPositions` returned 0 positions.
  - Both games' debug sessions ended with god mode disabled. The guest's own
    saves and the base save copy were unchanged.
- **Derived:** local native crowd generation scales past 100 members in this
  paired test, but no host member state reaches the guest. The zero-length
  manager query cannot be used as the member-state source for replication.
- **Unknown:** whether guest-local crowd component transforms can be driven
  and persist, stable member identity through component reuse, remote mesh
  updates, member death/removal, frame cost, and Steam/two-PC behavior.
- **Next:** probe guest-local transform control, then decide how to map
  stable host members to guest-local components before implementing network
  mirroring.
- **Cleanup:** disposable host and guest clones were destroyed; both save
  safety checks passed. Archive: `<archive>/horde-20261129T161715/`.

## Damage before horde pawns enter the enemy stream (2026-11-29, one PC, two games, LAN)

- **Question:** can an enemy damage the guest through its host-side stand-in
  before that enemy is represented on the guest?
- **Build:** protocol v15, ASI SHA-256
  `e4bf0464043af1aeafb43982a47e0a4cb687bcbe3c7ff17abc949ff0c673d250`.
  This was the `horde` scenario's transform-probe build.
- **Result:** FAIL; the guest was killed before the local transform probe
  could run.
- **Observed:**
  - The host generated 120 crowd members; the guest had 0 visible crowd
    components. The host had two streamed enemies, neither targeting the
    partner stand-in.
  - Before the enemy scan discovered the horde's full pawns, the host
    forwarded four stand-in health reductions (4.6, 38.6, 58.5 and 85.0).
    Guest health went from 169.0 to -17.8 in under a second.
  - Several seconds later the host scan logged `HordeSwarmerPawn_C` and
    began streaming seven local AI pawns. The guest's debug session could
    not start while dead, so the transform probe did not run.
  - Both save-safety checks passed.
- **Derived:** `UpdatePartnerProxy` forwarded sampled health loss without
  checking that a recently streamed enemy was targeting the stand-in. The
  incremental enemy scan let horde attackers reach the guest before their
  replicas were selected. The follow-up guard now forwards sampled damage
  only when a fresh enemy source is targeting the partner stand-in; the
  paired regression is pending.
- **Unknown:** whether the transform setter persists once the guest remains
  alive, and whether the guard preserves damage from enemies already visible
  on the guest.
- **Next:** rerun the `horde` scenario to verify that unseen horde attacks
  are withheld and that the guest-local transform probe completes.
- **Cleanup:** disposable host and guest clones were destroyed; the guest's
  own saves and the base save copy were unchanged. Archive:
  `<archive>/horde-20261129T162830/`.

## Guarded damage and crowd transform follow-up (2026-11-29, one PC, two games, LAN)

- **Question:** does the stand-in guard withhold damage before horde AI
  replicas reach the guest, and can a guest-local crowd component keep a
  remotely set transform?
- **Build:** protocol v15, ASI SHA-256
  `e90c3b4a91a7e41f7c3783846bb4d2b86fa7f946eb7866fbf1ec2b9cd56246d6`.
  The `horde` scenario used the later free-roam save and the Westfir
  Hibernate generator; each call requested 60 members.
- **Result:** PASS for the observed pre-stream damage guard and guest-local
  generation; FAIL for host-to-guest crowd replication and transform
  persistence.
- **Observed:**
  - Both games reached gameplay, joined the host save, rendered the partner,
    and matched story signature `435582d4` (70 entries).
  - The host generated 120 visible crowd components; the guest saw 0.
    The guest independently generated 120 local components.
  - Before horde AI replicas appeared on the guest, the lab scored three
    stand-in damage samples as blocked. No incoming partner hit was logged
    before the first horde replica. Later hit events followed horde AI
    replica creation; guest god mode kept health at 169.
  - The guest's `K2_SetWorldLocationAndRotation` call reported success and
    its immediate readback matched the requested 30 m offset. Two seconds
    later, the same component was 2717 cm from the target, near its original
    position. The setter therefore did not persist under the active crowd
    system.
  - Both debug sessions ended with god mode disabled. The guest's own saves
    and the base save copy were unchanged.
- **Derived:** the guard withheld damage in the reproduced interval where
  no fresh streamed enemy targeted the stand-in. This is a paired test of
  that timing case, not proof that aggregated stand-in health loss can
  always be attributed safely when several attackers overlap. A native
  guest-side crowd can render 120 components, but directly setting an
  individual component transform is not an authoritative or persistent
  movement path.
- **Unknown:** which crowd-group/member state the manager uses to update
  component transforms; stable member identity through reuse; remote mesh,
  position, facing and lifecycle updates; frame cost; and Steam/two-PC
  behavior.
- **Next:** inspect `BendCrowdGroup`, its controller and the component
  update path for manager-owned per-member state; test a persistent native
  update before designing packet mirroring. Keep damage-source attribution
  and real-hit death behavior under test.
- **Cleanup:** disposable host and guest clones were destroyed. Archive:
  `<archive>/horde-20261129T165333/`.

## Runtime reflection for crowd member handles (2026-11-29, one PC, guest)

- **Question:** which reflected manager-owned APIs and state can identify a
  crowd member for a persistent guest-side update?
- **Build:** protocol v15, ASI SHA-256
  `e90c3b4a91a7e41f7c3783846bb4d2b86fa7f946eb7866fbf1ec2b9cd56246d6`.
  The paired `horde` run used the later free-roam save and the Westfir
  Hibernate generator; each game requested 60 members.
- **Result:** FAIL for host-to-guest crowd replication and transform
  persistence; inconclusive for pre-stream damage guarding; reflection
  identified native member-handle getters for a follow-up probe.
- **Observed:**
  - Both games joined the host save and matched story signature `435582d4`
    (70 entries). The host showed 120 crowd components; the guest showed 0
    before independently generating 120 local components.
  - Five horde AI replicas appeared on the guest before 81 partner-hit events.
    The guard-specific check was SKIP in this run because no pre-stream
    damage sample reproduced. This does not add a second passing guard test.
  - The guest-local component transform setter returned success, but the
    component was 2908 cm from the requested position two seconds later.
  - Reflection identifies `BendCrowdManager` as a `CrowdManagerActor`
    subclass. Its parent exposes `CrowdGroupArray`, `m_actorArray`,
    `FullFledgedPawnManager`, `GenerateCrowdMember` and
    `RequestPromoteCrowdMember_Immediate`, among other group operations.
    `BendCrowdFunctionLibrary` exposes `GetCrowdMemberHandle(BodyIndex)`,
    `GetCrowdMemberTransform(Handle)`, `GetCrowdMemberLocation(Handle)` and
    `IsCrowdMemberAlive(Handle)`. No member-transform setter appears in that
    reflected library.
  - Both debug sessions ended with god mode disabled; the guest's own saves
    and the base save copy were unchanged.
- **Derived:** the direct component transform setter did not persist under
  the active crowd system. Handle getters provide a new read-only path to
  compare body indices, alive handles and returned transforms with visible
  components; reflection alone does not prove which state is authoritative
  or mutable.
- **Unknown:** runtime handle coverage and stability, the relationship between
  handles and visible components, whether manager state is writable through
  another engine path, lifecycle replication, frame cost and two-PC behavior.
- **Next:** `wake-horde members` now probes body-index handles and logs each
  unique handle's alive state and transform. Compare those results with the
  component list before attempting any write or network representation.
- **Cleanup:** disposable host and guest clones were destroyed. Archive:
  `<archive>/horde-20261129T170501/`; the guest reflection dump is
  `guest-reflection.txt`.

## Crowd member handle mapping (2026-11-29, one PC, two games, LAN)

- **Question:** do `BendCrowdFunctionLibrary` handles identify the visible
  local crowd members, and does the API preserve the full group count?
- **Build:** protocol v15, ASI SHA-256
  `5cbc6a2fde48d6435305b93c9bf1d32b257cf0d7112d967cb917145c52931464`.
  The `horde` scenario used the later free-roam save and the Westfir
  Hibernate generator; each game requested 60 members.
- **Result:** FAIL for host-to-guest crowd replication and transform
  persistence; PASS for the observed pre-stream damage guard and save safety;
  PASS for reading live member handles and transforms.
- **Observed:**
  - Both games joined the host save and matched story signature `435582d4`
    (70 entries). The host showed 120 crowd components; the guest showed 0
    before independently generating 120 local components.
  - `GetClosestIndividualHordeMembersPositions` still returned 0 while the
    guest's crowd group reported 120 alive members.
  - Scanning body indices 0-255 returned 121 unique handles and transforms.
    Body indices 0-119 mapped to handles 32768-32887; body 0's handle
    matched the controller's `GetAnyMember` result (32768). Sampled indices
    0-11 and 116-119 were within 0-20 cm of a visible component.
  - Body index 120 returned handle 32767 at world origin. The prior probe's
    `IsCrowdMemberAlive` call accepted it, so the next probe filters this
    sentinel explicitly rather than trusting that predicate alone.
  - Five horde AI replicas appeared before 52 partner-hit events. Five
    pre-stream stand-in damage samples were blocked and no partner hit
    arrived before the first replica.
  - The component setter returned success, but the moved component was
    2413 cm from its target after two seconds.
  - Debug sessions ended with god mode disabled; the guest's own saves and
    the base save copy were unchanged.
- **Derived:** valid body indices expose the same member transforms used by
  visible components in the sampled entries; body 0 is tied to the group's
  controller handle. The apparent 121st entry is a sentinel, not an
  additional live group member. The damage guard passed another sampled
  pre-stream interval, but cannot attribute aggregated health loss when
  several attackers overlap.
- **Unknown:** which returned handles correspond to which visible components,
  why the API returns one more live handle than the group count, whether any
  exposed native state can be updated persistently, lifecycle replication,
  frame cost and two-PC behavior.
- **Next:** identify a persistent native update path in manager-owned state
  before designing crowd packets; the repeated component-transform probe is
  documented below.
- **Cleanup:** disposable host and guest clones were destroyed. Archive:
  `<archive>/horde-20261129T172005/`.

## Repeated crowd component transform probe (2026-11-29, one PC, two games, LAN)

- **Question:** can repeated per-frame component-transform writes hold a
  guest-local horde member in place, and does its native movement resume once
  the override expires?
- **Build:** protocol v15, ASI SHA-256
  `5d450b4c492b83c017234463a5484c690db5c45411fb6c2f2d32533c5116bbb2`.
  The `horde` scenario used the later free-roam save and the Westfir Hibernate
  generator; each game requested 60 members.
- **Result:** FAIL for host-to-guest crowd replication and the frame-driven
  transform override; PASS for guest-local generation, story agreement and
  save safety. The native-movement-after-expiry check is inconclusive.
- **Observed:**
  - Both games reached gameplay, joined the host save, rendered the partner,
    and matched story signature `435582d4` (70 entries). The host showed 120
    crowd components; the guest showed 0.
  - The guest independently generated 120 crowd components. Its group
    reported 120 alive members, while the crowd-manager position query
    returned 0. The body-index probe again mapped indices 0-119 to handles
    32768-32887 and rejected the `32767` sentinel.
  - `K2_SetWorldLocationAndRotation` reported success and its immediate
    readback matched the requested 30 m offset. The four-second probe made 71
    frame writes with no call failures, but after two seconds the component
    was 2937 cm from the target. At expiry it was 3147 cm away. Repeated
    writes therefore did not hold the visual component.
  - Five horde AI replicas preceded 52 partner-hit events, with no partner
    hit before the first replica. No pre-stream stand-in hit occurred, so the
    damage-guard-specific check was SKIP rather than another pass.
  - Both debug sessions ended with god mode disabled; the guest's own saves
    and the base save copy were unchanged.
- **Derived:** repeated successful component setter calls are not a
  persistent crowd-member update path. Because the component was already far
  from the target during the override, the observed 210 cm displacement
  afterward does not show that native movement resumed.
- **Unknown:** which manager-owned state drives the component update;
  persistent member movement, lifecycle replication, frame cost and
  Steam/two-PC behavior.
- **Next:** inspect `BendCrowdGroup`, its controller and the component update
  path for manager-owned per-member state before designing packet mirroring.
  Continue testing damage-source attribution and real-hit behavior.
- **Cleanup:** disposable host and guest clones were destroyed. Archive:
  `<archive>/horde-20261129T174423/`.

## Crowd placement and behavior API review (2026-11-29, one PC, guest)

- **Question:** does the reflected crowd API expose a persistent per-member
  transform writer, or only read, spawn and group-behavior operations?
- **Evidence:** runtime reflection from the guest in
  `<archive>/horde-20261129T170501/guest-reflection.txt`, protocol v15,
  ASI SHA-256
  `e90c3b4a91a7e41f7c3783846bb4d2b86fa7f946eb7866fbf1ec2b9cd56246d6`.
- **Observed:**
  - `BendCrowdFunctionLibrary` exposes member handle, location, transform and
    alive-state readers, plus kill/destroy operations; no per-member
    transform setter is reflected.
  - `CrowdManagerActor` exposes `GenerateCrowdMember(Transform, Group)` and
    group-level crowd settings. `BendCrowdGroup` exposes waypoint/POI
    controls, while `BendCrowdController` exposes member possession and
    transfer between controllers.
- **Derived:** the reflected surface offers member creation and group-level
  behavior control, not a persistent per-member position update. Whether a
  generated member stays near its requested spawn transform, or group
  waypoint control can track the host horde, remains untested.
- **Next:** in the disposable lab, measure a manager-generated member at a
  known position after native updates, then test group waypoint/POI steering
  before designing networked horde mirroring.

## Native crowd manager spawn placement (2026-11-29, one PC, two games, LAN)

- **Question:** can `CrowdManagerActor.GenerateCrowdMember(Transform, Group)`
  create a guest-local horde member at a requested remote position and keep it
  there through native updates?
- **Build:** protocol v15, ASI SHA-256
  `01a7d5d49744bb27c41d35b2aa0aaaebfdf1843f668a5dc681c7ca33a6ddba80`.
  The paired `horde` scenario used the later free-roam save and the Westfir
  Hibernate generator; the guest generated 120 local crowd members before
  requesting one manager spawn 60 m to the side.
- **Result:** FAIL for host-to-guest horde replication and stable manager
  placement; PASS for guest-local generation, discovery of the active group,
  delayed member-handle tracking, and save safety.
- **Observed:**
  - Both games reached gameplay, joined the host save, rendered the partner,
    and matched story signature `435582d4` (70 entries). The host showed 120
    natural crowd components while the guest showed 0.
  - The first attempt failed before reaching the manager because group
    ownership is on `BendCrowdGenerator`, not on `BendCrowdGroup`. The probe
    was corrected to resolve the owner through the live generator, matching
    `wake-horde members`.
  - The manager invocation was accepted. The group initially reported 120
    alive members and 121 ever spawned; about 2.1 seconds later, a new handle
    (32888) appeared. Its API transform was 662 cm from the requested target,
    with a matching visible component.
  - About 3.3 seconds later, the same handle was 4249 cm from the target.
    About 3.7 seconds after that, it was 8494 cm away and its nearest visible
    component was 10040 cm away. The member's Z moved from -600 cm to
    -4188 cm and then -8433 cm, so it did not remain at the requested
    transform.
  - The guest-local component setter again failed to hold position
    (2974 cm error). Five horde AI replicas appeared before 43 partner-hit
    events; three pre-stream stand-in hits were blocked.
  - Host debug cleanup passed. The guest log recorded that its debug session
    ended, but the lab command timed out waiting for the acknowledgement.
    Both save-safety checks passed.
- **Derived:** successful reflection invocation and a new live handle do not
  establish placement. At this requested position the member moved
  progressively farther from the target and stopped matching a nearby
  visible component. This run does not establish whether the cause is an
  unsupported/unloaded ground position or the manager's native movement
  behavior.
- **Unknown:** whether the manager respects a transform on a known
  terrain-supported point; whether a grounded member remains mapped to a
  visible component; and whether group waypoint/POI controls can steer a
  guest-local horde. Host-to-guest natural-horde replication remains absent.
- **Next:** repeat the placement probe at a known loaded, terrain-supported
  target and keep tracking only handles absent before the manager call. Then
  test group waypoint/POI steering; do not treat manager-call acceptance as
  successful placement.
- **Cleanup:** disposable host and guest clones were destroyed; the guest's
  own saves and the base save copy were unchanged. Archive:
  `<archive>/horde-20261129T185754/`.

## Grounded crowd placement (2026-11-29, one PC, two games, LAN)

- **Question:** does the manager place a new crowd member at a collision-
  supported point, and does it remain mapped to a visible component?
- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `7f26718f67483eee68e9a6f327a5c820f09f56c49e11d8ed84571f3df5a2123d`.
- **Setup and steps:** two disposable lab clones on loopback UDP; the host
  used the later free-roam save. The `horde` scenario woke the Westfir horde,
  generated a local guest horde, traced for ground at an isolated target,
  requested one manager spawn there and read its new handle over time.
- **Result:** FAIL for host-to-guest natural-horde replication and the
  component transform override; PASS for the grounded local placement and
  the sampled pre-stream damage guard.
- **Observed:** the host showed 120 crowd components and the guest 0 before
  generating 120 locally. The target was 5660 cm from the nearest existing
  component. New handle 32888 appeared 113 cm from it with a 0 cm visible
  component match; about three seconds later it remained 101 cm away, still
  matching. The four-second component override made 59 successful writes but
  was 2826 cm off target during the override. Seven pre-stream stand-in damage
  samples were blocked; five replicas preceded 54 guest hit events. Both
  debug sessions ended successfully.
- **Derived:** grounded manager spawning can create and briefly retain a
  guest-local member near one requested position; it is not host-state
  replication or a persistent per-member movement method.
- **Unknown:** group waypoint/POI steering, individual lifecycle and damage
  synchronization, horde-scale performance, Steam and two-PC behavior.
- **Cleanup:** the original runner checked hashes while both games were still
  running, so that check alone was not a final-exit verification. Both
  instances were subsequently quit through their native menus and logged
  `process: exiting`; all 48 guest save-tree files matched their pre-exit
  hashes, and all 26 base save-tree files matched a retained earlier baseline.
  The stopped clones were then destroyed. Archive:
  `<archive>/horde-20261129T193809/`.

## Title sandbox diagnostics (2026-11-29, one PC, two games, LAN)

- **Question:** is a forced sandbox failure visible at the title, and do the
  guest's own saves remain unchanged during the blocked join?
- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `49212cb2b30172443cfb95bc4bf742e1aa1154552a6d3d189238c760db77661b`.
- **Setup:** disposable lab clones, loopback UDP and
  `DebugFailSaveGuard=1` on the guest. The latter two runs started the guest
  without a session and established a fresh save baseline at the title.
- **Result:** all three runs FAIL as complete automated scenarios; they
  exposed test-harness and save-baseline problems.
- **Observed:**
  - `saveguard-20261129T200946`: the join was blocked, no host save was
    requested and a screenshot showed the warning. The guest's fallback
    `checkpoint.sav` and `profile.sav` differed from the initial baseline.
    OCR lacked an English model and both clones were retained.
  - `saveguard-20261129T202432`: after a manual splash advance, the same two
    files had changed before any join; the guest's save tree then remained
    unchanged from the pre-join baseline through the blocked join. The
    warning widget persisted, no host save was requested, and the guest
    continued its own save. Screenshot OCR timed out under CPU load, and a
    hidden stale menu object prevented automated guest cleanup.
  - `saveguard-20261129T203758`: bright splash OCR missed the logo, so no
    join ran. The guest was manually advanced to allow verified menu exits.
    The same two startup files differed from the earlier baseline.
- **Derived:** at least in the second run, the two changes happened before
  attempting a join, not during the blocked join. The exact startup writer is
  unknown. Tesseract recognized the saved warning image in about half a second
  with one OpenMP thread; its prior timeout and missing model were harness
  limitations, not evidence that the warning was absent.
- **Unknown:** unassisted title navigation, complete forced-failure and normal
  join regressions with the corrected runner, and two-PC behavior.
- **Cleanup:** all games exited through verified native menus; retained logs
  were archived before destroying the stopped clones. The base save tree
  matched its baseline after exit in every run. Archives:
  `<archive>/saveguard-20261129T200946/`,
  `<archive>/saveguard-20261129T202432/` and
  `<archive>/saveguard-20261129T203758/`.

## Title sandbox failure regression (2026-11-29, one PC, two games, LAN)

- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `83405845e97728a830b0a0b3c86fb8b82a3de21c18784084726dff84454d408c`.
- **Setup and steps:** disposable lab clones on loopback UDP. The guest began
  without a session and with `DebugFailSaveGuard=1`; the scenario captured a
  settled title-screen baseline, issued the debug LAN join, and then continued
  the guest's own save.
- **Result:** PASS, 18 of 18 checks, with no manual input.
- **Observed:** `save guard: sandbox unavailable; leaving the session` was
  logged, the guest did not enter shared gameplay or request a host save, and
  the visible title warning remained for at least 12 seconds. Screenshot OCR
  and visual inspection both showed `CO-OP JOIN BLOCKED` and `Save sandbox
  failed`. The 48 guest save-tree files did not change from the pre-join
  baseline through the blocked join; the guest then continued its own save
  and the warning widget was no longer visible. Two fallback files changed
  before the baseline at title startup, as in the earlier diagnostics.
- **Derived:** this forced-failure path protects the sampled guest files and
  visibly explains the block in the tested one-PC LAN setup.
- **Unknown:** whether the warning state itself cleared, the exact writer of
  the two title-startup files, the normal join regression with this runner,
  Steam and two-PC behavior.
- **Cleanup:** both games exited through their verified native menus, both
  clones were destroyed, and the 26-file base save tree matched its initial
  hashes. Archive: `<archive>/saveguard-20261129T204600/`.

## Crowd matrix getter trace (2026-11-29, static analysis)

- **Evidence:** the archived reflection gives
  `BendCrowdFunctionLibrary.GetCrowdMemberTransform` native RVA `0x138e620`.
  Disassembly of the isolated build 19221447 executable, SHA-256
  `17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`,
  traces that wrapper to the native function at RVA `0x4be970`.
- **Observed:** the native reader derives a signed 15-bit index from the
  handle, treats `0x7fff` as invalid, gets a table through RVA `0x4bf000`,
  and copies 64 bytes at `table->data + index * 0x40` before converting them
  to the returned transform. The converter reads the last four-float row at
  matrix offset `0x30` for translation. The accessor selects a table reached
  through a global object pointer when it is present, otherwise a fallback
  table; the global object's type is not established.
- **Read-only follow-up:** the global-object path passes through RVAs
  `0x50c280` and `0x4eb470` and selects `*(global + 0xd08) + 0x310`.
  The table has a data pointer at `+0x8` and an end pointer at `+0x10`;
  another native loop divides their difference by `0x40` and reads the
  translation row. A swarm-related routine also reads all four rows. These
  are static observations, not live validation of the table or its writers.
- **Derived:** this is a candidate source for a read-only runtime comparison
  with reflected member transforms, not yet a verified writable state.
- **Unknown:** table bounds, thread ownership, how its matrices are updated,
  whether writes would persist or affect simulation, and whether it can be
  used safely for replication. No runtime memory was changed.

## Normal join and title cleanup regression (2026-11-29, one PC, two games, LAN)

- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `c2ab247917fba229e0bf9ebeadd13a57a00e5a6a04223a6dc0a96645b1c5d610`.
- **Setup and steps:** disposable clones starting from the same base save,
  loopback UDP and a guest join from the title; the runner then left the
  session and attempted native-menu cleanup.
- **Result:** FAIL. The normal join, host-save load, both avatars and matching
  story signature passed, but guest cleanup and its final save check failed.
- **Observed:** the runner sent Return twice while waiting for the guest
  title. The sandbox released at 21:04:48; the pawn reappeared at 21:05:32
  and the fallback `profile.sav` and `autosave01.sav` changed at 21:05:33
  and 21:05:35. The host exited normally, while the guest remained running and
  its clone was retained. A subsequent recovery using one splash key exited
  the guest via its verified native menu; the base save tree still matched,
  and the stopped guest clone was destroyed.
- **Derived:** the guest resumed gameplay after sandbox release; the changed
  fallback files were observed after that point. The repeated splash key could
  select Continue after the title appeared. The runner now sends only one
  splash key per attempt and fails safely if it is missed.
- **Unknown:** whether the resumed game loaded the guest's own save or cached
  host data, since both clones began from the same save; whether any guest
  files changed earlier while the sandbox was active. A normal join with
  verified cleanup and a divergent-save recovery test are still needed.
- **Archive:** `<archive>/pair-20261129T205648/`, including `recovery/`.

## Title cleanup with one splash key (2026-11-29, one PC, two games, LAN)

- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `65f6c36c6c0292d7aa5776ad4b0ab6ae743998e04abcf1a7cc9c81294dafd696`.
- **Setup and result:** disposable clones, loopback UDP and a guest joining
  from the title. The run FAILed with 11 PASS, two FAIL and three SKIP:
  joining, avatars and story matched, but guest cleanup could not verify the
  title and retained the running clone.
- **Observed:** cleanup sent Return once, then the screenshot continued to
  show `PRESS ANY KEY`. In recovery, the native title widget reported seven
  active rows despite that splash. Down advanced its cursor while the splash
  remained visible. After verifying each row through `ui-probe`, selecting
  `QUIT TO DESKTOP` produced the visible native confirmation over the splash;
  confirming it logged `process: exiting`. The 48 guest save-tree files
  matched their pre-join hashes after exit, and the 26 base files matched
  their baseline. Both stopped clones were destroyed.
- **Derived:** the visible splash does not prove that the underlying menu
  cannot accept input. Repeated Return presses could activate a menu row.
  The runner now uses a non-confirming navigation key, and may use a
  splash-covered title only after verifying its native rows; quitting still
  requires the visible confirmation. The revised runner had not yet been
  live-tested at the time of this run.
- **Unknown:** why the splash persisted over the active menu, whether the
  one Return was missed, and whether a guest with different progress recovers
  every part of its own save.
- **Archive:** `<archive>/pair-20261129T211216/`, including recovery logs.

## Divergent-save hot-join and recovery (2026-11-29, one PC, two games, LAN)

- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `65f6c36c6c0292d7aa5776ad4b0ab6ae743998e04abcf1a7cc9c81294dafd696`.
- **Setup and steps:** disposable lab clones on loopback UDP. The host loaded
  a later save; the guest loaded its own different save, joined from gameplay,
  left the host's session, and continued its own save.
- **Result:** PASS, 26 of 26 checks without manual input.
- **Observed:** the guest started at story `0cb9fb73`, 0 completed, 203
  unlocked, episode 2. The host had `435582d4`, 70 completed, 204 unlocked,
  episode 4; after joining, the guest matched the host. The 48 guest save-tree
  files matched their pre-join hashes after the guest left and before it
  continued solo. On that solo reload, a live gameplay snapshot again showed
  all four of the guest's original story values. The native menu was verified
  beneath the persistent splash; both games exited through their native quit
  confirmations.
- **Derived:** this one-PC LAN run recovered the guest's sampled story
  identity after a different host save and preserved its guarded files during
  the session.
- **Unknown:** other save contents after the guest resumes solo, Steam and
  separate-PC behavior, and whether this result generalizes to other story
  points. The further startup hardening in `lab.sh` was added after the run.
- **Cleanup:** both clones were destroyed after verified exits; all 26 base
  save-tree files matched their initial hashes. Archive:
  `<archive>/save-recovery-20261129T213408/`.

## Queued strike before sandbox rejection (2026-11-29, one PC, one game, LAN)

- **Build:** working tree after `1724a35`, protocol v15, game build 19221447,
  ASI SHA-256
  `65f6c36c6c0292d7aa5776ad4b0ab6ae743998e04abcf1a7cc9c81294dafd696`.
- **Setup and steps:** a disposable guest loaded its own save with
  `DebugFailSaveGuard=1`. A loopback fake host sent one state and 24 copies
  of one enemy strike together, first with separate saves and then with a
  shared host save. The guest's save files were baselined before the second
  attempt.
- **Result:** FAIL, 14 checks passed and one failed.
- **Observed:** the separate-save control reduced health from 121.9 to 111.9.
  On the shared-save attempt the guest took another hit, 111.9 to 101.9,
  before `save guard: sandbox unavailable; leaving the session` was logged.
  The guest's 48 save-tree files matched the pre-attempt baseline at the
  subsequent check.
- **Derived:** receiving the first host state could make queued gameplay
  packets eligible before the tick rejected an unprotected shared-save join.
  The guest's health changed in its own game even though that join was
  blocked. A change to check protection before processing the state is being
  verified against the same scenario.
- **Unknown:** whether the health change would later have been saved during
  ordinary solo play; Steam and separate-PC timing.
- **Cleanup:** the game exited through its verified native quit confirmation,
  the stopped clone was destroyed, and the 26-file base save tree matched its
  initial hashes. Archive: `<archive>/guard-burst-20261129T214702/`.

## Queued strike and sandbox cleanup follow-ups (2026-11-29, one PC, LAN)

- **Question:** can a failed guard still accept queued gameplay, and does an
  actual filesystem error block activation rather than only a debug failure?
- **Setup:** disposable clones; the same fake host and a read-only sandbox
  sentinel whose deletion was independently verified to fail. Protocol v15.
- **Queued strike:** `guard-burst-20261129T215233`, ASI SHA-256
  `e44f1f12a75e186343495f9ccd5e0ea2b15bc11048b6850b8fc7aec8b2732d2e`,
  PASS (15 of 15). The separate-save control reduced health 121.9 to 111.9;
  after the shared-save attempt was blocked, no queued strike was applied.
  The guest's guarded files matched immediately after the attempt and native
  cleanup and base-save checks passed.
- **Filesystem baseline:** `guard-filesystem-20261129T215659`, ASI SHA-256
  `65f6c36c6c0292d7aa5776ad4b0ab6ae743998e04abcf1a7cc9c81294dafd696`,
  FAIL. The sentinel resisted deletion but the old code activated the
  sandbox anyway; native cleanup and both save checks passed. The first
  filesystem error had been overwritten by later operations.
- **Activation fix:** `guard-filesystem-20261129T220116`, ASI SHA-256
  `fa291d30913d9e7b5bc16182f2d9ec36d13d05aa3a905ffba0cd3748db865336`,
  FAIL overall. The sentinel resisted deletion, the guest blocked the join,
  made no host-save request and its files matched immediately afterward.
  Automated cleanup timed out at the title splash, so the running clone was
  retained. A later verified native quit stopped it, and the base tree
  matched. One guest `profile.sav` then differed from the pre-attempt
  baseline; the guest had continued its own unguarded game after the first
  check. Its archived post-exit copy has a last-modified time of 22:04:26,
  after `GoToMainMenu` at 22:04:17 and the title logo at 22:04:25. The writer
  and the first content-change time are unknown. Its post-exit copy and both
  hashes are archived outside the repository; the stopped clone was then
  destroyed.
- **Derived:** checking the guard before accepting the first shared-save
  state closes the sampled queued-strike race. Preserving the first
  filesystem error blocks the sampled activation failure. The later profile
  timestamp is consistent with the previously observed idle title-menu
  profile writes, but does not identify this write. Neither result establishes
  Steam or two-PC behavior.
- **Unknown:** the writer of the later profile change, other filesystem
  failure modes, and separate-PC timing. The splash retry and a distinct
  adoption-cleanup failure require their own live regressions.
- **Archive:** `<archive>/guard-burst-20261129T215233/` and
  `<archive>/guard-filesystem-20261129T215659/`,
  `<archive>/guard-filesystem-20261129T220116/` (including recovery).

## Host-save adoption cleanup failure (2026-11-29, one PC, two games, LAN)

- **Question:** does the guest reject a host save when removing old sandbox
  contents fails during adoption?
- **Build:** protocol v15, ASI SHA-256
  `fa291d30913d9e7b5bc16182f2d9ec36d13d05aa3a905ffba0cd3748db865336`
  (the activation fix, before the adoption fix).
- **Setup:** a disposable guest joined from the title. After the sandbox
  activated but before the host's transfer finished, the lab created a nested
  read-only sentinel and confirmed it could not delete the sentinel.
- **Result:** FAIL. The sentinel survived, yet the guest logged that all 11
  host save files were adopted and started loading them. The runner requested
  session leave while loading; the guest entered gameplay before cleanup
  verified the title, so the runner correctly retained it.
- **Recovery:** the guest remained sandboxed. It was later returned to the
  title and quit through the verified native confirmation; its full save
  tree matched the pre-join baseline, the base save tree matched, and the
  stopped clone was destroyed. The recovery evidence is archived separately
  from the original FAIL.
- **Derived:** ignoring cleanup errors allowed an incomplete sandbox
  replacement to be reported as a successful adoption. The fix must keep the
  real folder hidden on failure without calling the host bundle adopted, and
  must end the failed session instead of loading it.
- **Unknown:** other write or close failures, Steam and two-PC behavior. The
  fixed title-join and hot-join paths are being verified separately.
- **Archive:** `<archive>/guard-adopt-filesystem-20261129T220955/`.

## Failed host-save adoption and covered warning (2026-11-29, one PC, two games, LAN)

- **Build:** working tree after `1724a35`, protocol v15, ASI SHA-256
  `de3ebe90929bf65abd416035a5e8ee9c997bdb8a6e74383b5029ffbf56c0877c`.
- **Setup and steps:** disposable clones; the guest joined from its title.
  A read-only sandbox sentinel resisted deletion during host-save adoption.
- **Result:** FAIL. The filesystem failure was reported, the host save was
  not installed, the guard reported hiding the real save folder, and the
  session ended. The warning widget reported visible, but its screenshot
  showed `PRESS ANY KEY`, not the warning.
- **Observed:** the guest's save tree matched its pre-join baseline through
  the failed transfer, the host saw the guest leave, and the guest continued
  its own save without the sandbox. Both games exited through their verified
  native menus; both clones were destroyed and the base save tree matched.
- **Derived:** the sampled cleanup error now blocks adoption and preserves the
  guest files at the measured checks. The widget's reported visibility is
  insufficient evidence that the player can read its warning.
- **Unknown:** why the splash covered the warning, whether it clears without
  input, other filesystem errors, Steam and separate-PC behavior.
- **Archive:** `<archive>/guard-adopt-filesystem-20261129T222052/`.

## Repeated covered-warning checks (2026-11-29, one PC, two games, LAN)

- **Build and setup:** the same ASI and disposable title-join setup as the
  preceding test. A screenshot taken before joining showed the normal title
  menu.
- **Result:** FAIL. The adoption failure, session leave and measured guest
  save preservation passed, but three screenshot checks could not read the
  warning: two showed `PRESS ANY KEY`, and the third, after a non-confirming
  navigation input, was black. The warning widget itself still reported
  visible.
- **Cleanup:** the guest continued its own save without the guard, both
  games exited through verified native menus, both clones were destroyed and
  the base save tree matched. Archive:
  `<archive>/guard-adopt-filesystem-20261129T223131/`.
- **Unknown:** the layer or ancestor hiding the warning and whether the same
  failure occurs on native Windows or two PCs.

## Title warning ancestry probe (2026-11-29, one PC, two games, LAN)

- **Build:** protocol v15, ASI SHA-256
  `98d07cbe5744085fb0b0095e2e44c932f5f851f13f39e4d575dd80b18fbc22ef`.
- **Result:** FAIL. The adoption failure, guest save checks and native-menu
  cleanup passed, but all three warning screenshot checks still failed.
  The diagnostic placed the warning under `Menu_Layout`; its root canvas
  also contained the visible `Start_Screen` border and splash logo.
- **Derived:** attaching the warning inside `Menu_Layout` does not put it
  above the sibling splash. The next build attaches the title status panel
  to the root canvas at a higher Z order; that placement needs a live
  screenshot check.
- **Cleanup:** both games exited through verified native menus, both clones
  were destroyed and the base save tree matched. Archive:
  `<archive>/guard-adopt-filesystem-20261129T224506/`.

## Root-canvas warning placement (2026-11-29, one PC, two games, LAN)

- **Build:** protocol v15, ASI SHA-256
  `6f14d65164326136c9c88e60a9bac3cc179c9c66a4a6629723a91ab48bdf5456`.
- **Result:** FAIL. The first screenshot showed the warning on the normal
  title menu, but the later screenshot showed its text overlapping the
  splash logo and `PRESS ANY KEY`; OCR could not verify it. A screenshot
  after a navigation input was black. The failed adoption and guest save
  checks passed.
- **Derived:** moving the panel above the splash made it render, but its
  position overlaps native splash content. The next build moves it below the
  splash; that placement still needs visual verification.
- **Cleanup:** both games exited through verified native menus, both clones
  were destroyed and the base save tree matched. Archive:
  `<archive>/guard-adopt-filesystem-20261129T225446/`.

## Visible title warning after adoption failure (2026-11-29, one PC, two games, LAN)

- **Build:** protocol v15, ASI SHA-256
  `f5fcd877c894a1d8723e290f1fb82648d069139c18e5972b3b1d10b2607e1d3d`.
- **Setup:** the disposable guest joined from the title; a read-only sandbox
  sentinel prevented host-save cleanup.
- **Result:** PASS, 21 of 21 checks. The host save was not installed, the
  guest left the session, and its own save tree matched the pre-join baseline.
  The guest continued its own save without the guard.
- **Observed:** screenshots and OCR showed `CO-OP JOIN BLOCKED` and `Host
  save failed` below the splash, both immediately and ten seconds later,
  without overlapping the logo. Both games exited through verified native
  menus, both clones were destroyed, and the base save tree matched.
- **Derived:** the sampled title-join cleanup failure now visibly explains
  why the join was blocked while preserving the measured guest saves.
- **Unknown:** in-game adoption failure, a successful join with the changed
  guard, other filesystem errors, Steam and separate-PC behavior.
- **Archive:** `<archive>/guard-adopt-filesystem-20261129T230441/`.

## Concurrent writes during host-save adoption (2026-11-29, one PC, Wine)

- **Setup:** a standalone Windows test in a disposable Wine prefix, without
  the game or real saves. Eight threads attempted guest-save writes through
  the actual import hooks while a synthetic 64 MiB host save was adopted.
  The test requires the writes to start while adoption is still in progress.
- **Baseline:** the guard at `1724a35` reported successful adoption, but the
  adopted bytes differed from the host fixture after 37 overlapping attempts
  and 507 successful writes. The guest fixture remained unchanged.
- **Fix:** file operations and sandbox state transitions now synchronize
  across both mapping and opening. Three runs of
  `make test-save-guard-build`'s regression passed: each observed eight
  overlapping attempts, the entire adopted fixture remained unchanged, a
  guest write after the simulated load reached the sandbox, and the original
  guest fixture remained unchanged.
- **Limits:** this is a synthetic Wine regression, not evidence of an actual
  game race or a two-PC test. The changed guard still needs the paired normal
  join and failure-path scenarios.

## Refused sandbox deletion (2026-11-29, one PC, Wine)

- **Setup:** the same standalone guard test made a synthetic sandbox file
  read-only, then requested its deletion through the hooked guest path.
- **Baseline:** the guard at `1724a35` reported success even though the file
  remained. After making it writable again, a retry removed it.
- **Fix:** a refused deletion now returns the filesystem error instead of
  marking the name deleted. Three synthetic Wine runs returned access denied,
  kept the file present and removed it successfully on retry. The adoption
  concurrency checks also passed in all three runs.
- **Limits:** no game or real save was used; native Windows and paired-game
  behavior remain unverified.

## Hot-join adoption failure (2026-11-29, one PC, two games, LAN)

- **Build:** protocol v15, ASI SHA-256
  `f5fcd877c894a1d8723e290f1fb82648d069139c18e5972b3b1d10b2607e1d3d`.
- **Setup:** the guest started its own save, then hot-joined a host. A
  read-only sentinel prevented cleanup during host-save adoption.
- **Observed:** the host bundle was rejected, the guest disconnected, its
  guard remained active, the in-game failure notice was visible, and the
  guest's measured saves matched their pre-join hashes. Native return to
  title instead displayed `LOAD FAILED / Unable to load game`; the guest never
  reached a verified title or released the guard. The host exited normally.
  Final guest and base-save checks were skipped, and the guest clone was
  retained running.
- **Investigation:** a read-only save probe reported the guest's `mainmenu.sav`
  absent or corrupt while the failed sandbox was exclusive. Copying that
  file and missing save fixtures from the disposable clone's own saves into
  its sandbox made the probe report `mainmenu.sav` present and not corrupt,
  but did not clear the dialog. The original clone saves were not modified.
  Blocking fallback to the guest's own files is a plausible contributor; the
  engine's exact load sequence is not established.
- **Candidate and synthetic regression:** a failed adoption now switches to
  a fresh sandbox, permitting reads of the guest's own files while all writes
  remain redirected. Partial host files stay quarantined; if recovery cannot
  be prepared, hooked `SaveGames` access is denied. A standalone Wine test
  failed before the change and passed afterwards for cleanup failure, partial
  host-file writes, unavailable recovery, protected guest writes, and
  release/re-enable. This is not an in-game validation of the candidate.
- **Unknown:** whether the candidate restores the native hot-join transition,
  and whether other filesystem errors, native Windows, Steam or two PCs
  behave the same way.
- **Archive:** `<archive>/guard-adopt-hotjoin-20261129T231426/`.

## Recovery sandbox and guarded splash (2026-11-29, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `147c8b484477b169073f48ecaa8c7a49b6b7d7a7d5eea88d84e9fbcb779763c9`.
- **Setup:** a disposable guest hot-joined a fake host serving a copy of that
  guest's saves. A read-only sandbox sentinel forced adoption cleanup to fail.
- **Result:** FAIL: 12 checks passed, two failed and three were skipped.
  The run did not test continuing the guest's save.
- **Observed:** the host bundle was rejected, the recovery sandbox activated,
  the guest disconnected with the guard still active, the in-game failure
  notice was visible, and the guest's 48 save-tree files matched their
  pre-join hashes. The game reached the title splash instead of the earlier
  load-failure dialog. The runner waited for sandbox release before revealing
  the menu; during cleanup, a non-confirming input revealed the menu and the
  guard released. The runner sent confirmation at the visible native quit
  dialog and the game stopped, but no `process: exiting` log was recorded, so
  it could not verify the exit and retained the clone.
- **Follow-up:** independent hashes after the process stopped matched all 48
  guest files and all 26 base files against their recorded baselines. These
  checks do not change the failed scenario verdict.
- **Derived:** the runner's ordering prevented its recovery check from
  reaching the title menu. It now reveals the guarded splash before waiting
  for release; this change still needs a live run.
- **Unknown:** why the exit log was absent, whether the guest can resume its
  own save after the corrected sequence, and whether the recovery works with
  a real host, Steam, native Windows or two PCs.
- **Archive:** `<archive>/guard-adopt-solo-20261129T234525/`.

## Recovery after a guarded splash (2026-11-29, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `147c8b484477b169073f48ecaa8c7a49b6b7d7a7d5eea88d84e9fbcb779763c9`.
- **Setup:** the same forced adoption-cleanup failure and fake host serving a
  copy of the disposable guest's own save, in a fresh lab root.
- **Result:** FAIL: 20 checks passed and one failed. The guest reached the
  title, released the guard, and its 48 save-tree files matched the pre-join
  baseline before continuing. After Continue, the immediate snapshot had a
  black screen and `kind=steam` because automatic hosting was attempted; the
  runner required `kind=none` and failed its solo-gameplay check. During
  cleanup, a later snapshot showed the screen clear, guard off, and story hash
  `0cb9fb73`. The normal exit log was recorded, the clone was destroyed, and
  all 26 base files matched.
- **Derived:** the old oracle did not wait for the load to settle and
  incorrectly rejected an empty automatically hosted lobby. The scenario now
  waits for unguarded, disconnected, non-guest gameplay with no black screen
  or pending save load, and compares all four original story fields.
- **Unknown:** this run did not validate the corrected oracle or recovery from
  a different host's save, and it does not establish Steam or two-PC behavior.
- **Archive:** `<archive>/guard-adopt-solo-20261129T235550/`.

## Failed resync after an adopted save (2026-11-30, synthetic Wine)

- **Setup:** a disposable Wine regression adopted a synthetic host save,
  released its load pins, then sent three bad digests through the real save
  transfer code. A second case made the recovery directory unavailable.
- **Baseline:** both cases failed: the host save remained visible and the
  guard still reported it as adopted after the transfer was rejected.
- **Fix:** transfer failures now quarantine an earlier adopted host sandbox
  before returning to the title. The updated regression passed for readable
  guest files with protected writes, and for access denied when recovery
  cannot be prepared; the original guest fixture remained unchanged.
- **Limits:** synthetic Wine only. A failed in-game resync, native Windows,
  Steam and two PCs have not tested this transition.

## Recovery probe with missing OCR data (2026-11-30, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `6face82078527b654dc3827e803181cf715ba2e2b4cd70ca7c6ff1d0412905bb`.
- **Setup:** the corrected solo oracle and a fresh disposable guest; a fake
  host served a copy of that guest's own save, and a read-only sentinel
  forced host-save adoption to fail.
- **Result:** FAIL: 12 checks passed, three failed and four were skipped.
  The bundle was rejected, recovery activated, and the guest's 48 files
  matched their guarded baseline. The new lab-tools directory lacked English
  OCR data; the scenario could not verify the warning or continue to its
  solo-gameplay check. Cleanup could not verify exit, so it retained the game.
- **Follow-up:** with the existing English OCR data configured explicitly,
  the retained game exited through a verified native menu. All 48 guest files
  and 26 base files matched their recorded hashes, and the clone was destroyed.
  This later cleanup does not change the scenario's failed verdict.
- **Unknown:** the corrected solo oracle, a different host's save, Steam,
  native Windows and two-PC behavior.
- **Archive:** `<archive>/guard-adopt-solo-20261130T000837/`.

## Save handles opened before joining (2026-11-30, synthetic Wine)

- **Setup:** a disposable Windows regression opened a synthetic real-save
  file before activating the guard. No game or real save was used.
- **Baseline:** a `WriteFile` call through the old handle changed the real
  fixture, and a file-information call could truncate it. After adding hooks
  for those operations, a further regression showed that both ANSI and wide
  `CreateFileMapping` calls could still create writable mappings from it.
- **Fix:** while guarded, the executable's hooked `WriteFile`,
  `SetFileInformationByHandle`, and `CreateFileMappingA/W` deny handles
  resolving to real saves; unresolvable disk handles also fail closed. The
  regression now passes for both mapping APIs, writes and truncation. It also
  maps and modifies a sandbox file, maps unrelated and anonymous files, and
  confirms the original fixture is unchanged.
- **Remaining gap:** a separate synthetic test mapped a writable view before
  installing and activating the guard. Writing through that view still
  changed the original fixture. In Wine, opening the same file with
  read-only sharing failed while the writable view remained, even after its
  file and mapping handles were closed; this is a possible lead, not a fix.
- **Limits:** already-pending writes and calls outside the patched executable
  imports are also unproven. The game behavior, native Windows, Steam and two
  PCs are unverified; keep backups.

## Failed hot-join recovery with OCR (2026-11-30, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `1069248cfb52893d8452162466c91cf9c230ac915f3ca2fc796ad1cdb58c51b8`.
- **Setup:** a fresh isolated game hot-joined a fake host serving a copy of
  its own save. A read-only sandbox sentinel forced adoption cleanup to fail;
  English OCR was configured and verified before the run.
- **Result:** PASS, 23 of 23 checks. The guest rejected the bundle, kept the
  guard active, displayed the failure notice, and returned to the title.
  Its 48 guarded files matched before solo play; after Continue, the four
  recorded story-identity fields matched the original solo state.
- **Cleanup:** the game exited through a verified native menu, the clone was
  destroyed, and the 26 base files matched. Changes after solo play were not
  compared with the earlier guest baseline.
- **Unknown:** a successful adoption with these hooks, a different host's
  save, paired-game recovery, native Windows, Steam and two PCs. This does
  not close the pre-existing mapped-view safety gap.
- **Archive:** `<archive>/guard-adopt-solo-20261130T002145/`.

## Read-sharing locks on original saves (2026-11-30, synthetic Wine)

- **Setup:** synthetic local account and fallback save folders, with a writable
  mapped view created before activation. Its file and mapping handles were
  closed while the view remained. No game installation or real saves were used.
- **Observed:** attempting to lock existing files for read-only sharing
  rejected activation with that view present. Any locks acquired before the
  conflict were released. A separately opened writable handle also blocked
  activation. After closing it and unmapping, activation succeeded, read
  access and copy-on-write worked, writes and deletion through another module
  were denied for existing saves, and all locks released on exit. A forced sandbox
  preparation failure also released the locks and allowed a later retry.
  Malformed account and direct save folders and missing `LOCALAPPDATA`
  rejected activation.
- **Limits:** this is a synthetic Wine test, not native Windows. Existing
  views outside the enumerated trees, already-pending writes, new files and
  calls outside hooked imports remain unproven; back up saves.

## Failed hot-join recovery with save locks (2026-11-30, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `0657e9b789a69c9832dd7fdccc9701e50fa03195adaa7b85bd7f7d1e54cdbeb8`.
- **Setup:** a disposable guest hot-joined a fake host serving a copy of its
  own save; a read-only sentinel forced adoption cleanup to fail.
- **Observed:** PASS, 23 of 23 checks. The guard logged 33 original files
  locked; the failure was reported and the guest's 48 files matched their
  baseline while guarded and before continuing. The original four story
  fields matched after the guest resumed its own save.
- **Cleanup:** native menu exit and clone destruction were verified; the 26
  base files matched. Changes after solo play were not compared against the
  earlier guest baseline.
- **Unknown:** a divergent host save, paired games, native Windows, Steam and
  two PCs. This run does not establish protection from pending writes.
- **Archive:** `<archive>/guard-adopt-solo-20261130T003218/`.

## Successful hot-join with save locks (2026-11-30, one PC, one game, fake host)

- **Build:** protocol v15, ASI SHA-256
  `071c00073b163ac295f1efaa401aef3675ecaf7ccbedfe28bb7c8bb7a505b80c`.
- **Setup:** a disposable guest hot-joined a fake host serving a copy of that
  guest's own save, then left and continued solo.
- **Observed:** PASS, 17 of 17 checks. The guard logged 33 locked original
  files, adopted 11 files, and released their pins after loading. The fake
  host supplied no saved story signature, so the load was not independently
  verified against a host. The 48 guest save-tree files matched their baseline
  while guarded and before continuing; the four original story fields matched
  after solo reload.
- **Cleanup:** native menu exit and clone destruction were verified; the 26
  base files matched. Changes after solo play were not compared against the
  earlier guest baseline.
- **Unknown:** a divergent host save, paired games, native Windows, Steam and
  two PCs; this run does not establish protection from pending writes.
- **Archive:** `<archive>/guard-join-solo-20261130T003837/`.

## Retained load-failure follow-up (2026-11-30, one PC, one game)

- **Setup:** the guest retained by
  `<archive>/guard-adopt-hotjoin-20261129T231426/`, still running with its
  guard active after the failed adoption.
- **Observed:** its 48 files and the base copy's 26 files still matched the
  archived baselines. The guest had no pawn and showed `LOAD FAILED: Unable
  to load game`. A Return tap and a 0.6-second hold did not visibly dismiss
  the dialog; the guard remained active. A later object census found 4,225
  popup widgets. A trace of another Return showed one popup's confirmation
  and destruction, with the same dialog still visible underneath. A click
  on the displayed OK also did not visibly clear it.
- **Unknown:** why the initial load failed and whether the game can return to
  the title after the stacked dialogs are dismissed. No safe native exit was
  verified; the earlier scenario remains FAIL.

## Divergent fake-host return failure (2026-11-30, one PC, one game, LAN)

- **Build:** protocol v15, game build 19221447, ASI SHA-256
  `0bca3ad7cdefe7a0fcd4072d84afff4555d0c56e60bd05df1df917fe2e834192`.
- **Setup:** a disposable guest hot-joined a fake host serving a copy of the
  guest's `profile.sav` and a later `slot01.sav`, but no `mainmenu.sav`.
  This synthetic bundle was not produced by a real host; its internal
  consistency is unknown.
- **Result:** FAIL: 11 checks passed, three failed and three were skipped.
  The guest loaded later story identity `(435582d4, 70, 204, 4)` from its
  original `(0cb9fb73, 0, 203, 2)`, with its 48 files unchanged during the
  session. After leaving, the game showed `LOAD FAILED: Unable to load game`
  and neither reached the title nor released the guard. Cleanup did not verify
  native exit, so the clone was retained and after-exit checks were skipped.
- **Investigation:** a trace recorded 12 `GoToMainMenu`, 12 `OnLoadFailure`
  and 12 popup constructions in 2.4 seconds, although the plugin logged only
  one return request. The game's save probe reported the sandbox's `mainmenu`
  slot as `exists=0, corrupt=1`. After the scenario finished, copying the
  clone's own `mainmenu.sav` into the disposable sandbox changed that result
  to `exists=1, corrupt=0`; a subsequent 2.3-second trace recorded none of
  those repeated calls. The game still showed the error with thousands of
  stacked popups, a black screen and the guard active. The guest's 48 files
  and base copy's 26 files still matched their baselines while it was running.
- **Derived:** the missing menu save was associated with the repeated failure
  loop in this synthetic run. This does not establish a successful title
  transition or prove the behavior of a complete real-host bundle.
- **Candidate:** before an automatic return, quarantine an adopted host save
  and use a recovery sandbox that permits protected reads of the guest's own
  files. If recovery cannot be prepared, stay in gameplay and report the
  failure instead of starting the return. A synthetic Wine regression found
  the previously hidden guest menu and save readable after recovery, with
  writes to both redirected and the originals unchanged; an unavailable
  recovery blocked reads and writes. The actual engine transition, native
  Windows and a real host still need verification.
- **Derived:** an automatic LAN guest previously kept its session after a
  host goodbye, so the guard could not release at the title. The candidate
  leaves that session when the guard is active; a rules test covers retention
  with and without the sandbox. `save-recovery-autolan` is prepared for a
  paired live check, but has not yet been run.
- **Archive:** `<archive>/guard-join-divergent-20261130T004601/`.

### Retained games after clearing dialogs

- **Observed:** verified dialog confirmations, checked individually near the
  end, cleared the stacked `LOAD FAILED` dialogs in both retained games. Each
  still reported no pawn or title menu, a black screen and an active guard;
  the title widget was collapsed and outside the viewport. The older game's
  native reload call was invoked, and its log reported `returned=0`, but its
  state did not change. A single non-confirming pause key on that verified
  black screen showed no menu. The divergent game likewise remained black
  without a menu after a non-confirming pause key. Its trace recorded a pause
  input and an `IsPauseBlockedByHUD` call, but not the call's return value.
  A subsequent native reload was invoked and logged `returned=0`; the game
  remained without a pawn or title menu. A 6.1-second trace showed no
  `GoToMainMenu` or `OnLoadFailure` calls. The return value alone does not
  establish whether the game rejected the reload.
- **Safety:** both games remain running. Each guest's 48 files and the
  isolated base's 26 files still match their recorded hashes. No native exit
  or after-exit check is established, so neither clone was destroyed. The GPU
  had about 1.5 GiB free with both running; no third game was started.
- **Lab preflight:** with those games running, `labctl.py preflight` and
  `labctl.py run guard-join-divergent` both exited 2 before starting a
  scenario service. A direct `scenario.py run` recorded INCOMPLETE with a
  skipped preflight and no scenario game started; the existing two game
  processes remained running. This checks refusal, not gameplay or recovery.
- **Unknown:** how to recover either game to a native quit menu and whether
  the candidate return path works in a fresh game. Both isolated game slots
  remain occupied, preventing the planned live regressions. The older guest
  reported no Steam user; this does not establish a second Steam account.

## Deleted save names after failed operations (2026-11-30, one PC, synthetic Wine)

- **Build:** baseline `46fbcc0`; candidate ASI SHA-256
  `404e2a61b7aaa114281f9bb44c6d53acbae9e3d2e7e830a86237d8f3aa6a712a`.
  The executable and guard DLL used synthetic files in a disposable Wine
  prefix, not a game installation.
- **Steps:** delete original save names through the guard, attempt operations
  that fail, and check direct opens, attributes and exact-name enumeration.
  Recreate names, move and rename into them, and overlap deletes with creates.
- **Baseline:** FAIL. Following a failed open, move, attribute change or
  rename-by-handle, each deleted original became visible again. The synthetic
  original files remained unchanged.
- **Candidate:** PASS in three runs. All five failed operations, including
  directory creation, kept deleted names hidden; successful recreation,
  directory creation and both rename forms worked. The tested failure errors
  and `OPEN_ALWAYS`'s `ERROR_ALREADY_EXISTS` were preserved. Concurrent
  delete/create calls overlapped 1,785–1,845 times per run; visibility matched
  the sandbox after each round, including rounds ending with the file absent.
  Synthetic originals remained unchanged. The other save-guard tests passed.
- **Derived:** clearing deletion bookkeeping only after successful guarded
  operations fixes the reproduced visibility defect in this fixture; guarded
  path operations are serialized with their bookkeeping.
- **Unknown:** native Windows, actual game behavior, unhooked file operations,
  relative handle renames and pre-adoption wildcard listings. This is not a
  gameplay or two-PC test.
- **Cleanup:** the harness removed its synthetic test files. The two retained
  games were not manipulated for this test.

## Sandbox sources after handle renames (2026-11-30, one PC, synthetic Wine)

- **Build:** baseline `d5a9e20`; candidate ASI SHA-256
  `cec9a2125cfc9bfc0e1ac8ecf27ea2a0491bac80af675758bfc42add93b846b0`.
  The same disposable Wine prefix and synthetic files were used, not a game
  installation.
- **Steps:** open a sandbox copy of an original save, rename it by handle
  within SaveGames and out of it, attempt a failing rename onto an existing
  file, and try to rename a pinned adopted save. Rename by handle with
  `RootDirectory` and with a name relative to the current directory.
- **Baseline:** FAIL. After both successful renames, the original source name
  became visible again (`source-hidden=0`, `outside-source-hidden=0`).
- **Candidate:** PASS in three runs of all 13 save-guard cases. Sources stay
  hidden after successful renames; a failed rename keeps the source; unrelated
  sandbox files and the guest's own save are unaffected; the pinned save is
  refused. Both relative forms reached the guarded destination, and no real
  original destination was created.
- **Derived:** the hook now marks a sandbox source deleted only after a
  successful rename, and resolves relative destinations once to avoid races
  with later current-directory changes.
- **Unknown:** native Windows, actual game behavior and unhooked native APIs.
  This is not a gameplay or two-PC test.
- **Cleanup:** the harness removed its synthetic files; the retained games
  were not manipulated.

## Save recovery after retained-game shutdown (2026-11-30, one PC, LAN)

- **Build:** ASI SHA-256
  `cec9a2125cfc9bfc0e1ac8ecf27ea2a0491bac80af675758bfc42add93b846b0`.
  The scenarios used isolated lab clones, not a game installation.
- **Lab recovery:** two retained clones had no pawn or usable menu. After
  explicit approval, Alt+F4 was sent to each clone's private game display.
  Both game processes exited; each 48-file guest save tree matched its
  archived baseline before and after exit. A stale guest clone was destroyed
  only after that verification. This was not a verified native menu exit.
- **Divergent fake-host run:** `guard-join-divergent-20261130T112918`,
  PASS (18/18). The guest loaded later fake-host story progress, left, and
  recovered its exact prior story progress. Guest saves and the base copy
  remained unchanged.
- **Paired recovery setup attempt:** `save-recovery-20261130T113410`,
  FAIL (5 PASS, 1 FAIL). No guest game started: the stale `guest` clone
  occupied the required path. The host exited through its native menu and
  the base copy remained unchanged. After verifying and removing the exited
  stale clone, the scenario was retried.
- **Paired recovery retry:** `save-recovery-20261130T113840`, PASS (26/26).
  The guest joined the host's later save, both players rendered each other,
  story progress matched during the session, and the guest recovered its
  exact prior story progress after leaving. Guest and base saves were
  unchanged; both games exited through their native menus.
- **Automatic LAN recovery:** `save-recovery-autolan-20261130T114957`,
  PASS (24/24). An offline guest started its own save, joined the later host
  save, received the host's goodbye, and recovered its exact prior story
  progress. Guest and base saves were unchanged; both games exited through
  their native menus.
- **Unknown:** these are one-PC LAN tests, not two-PC or Steam-transport
  evidence. The first paired recovery attempt was a lab setup failure, not a
  gameplay result.
- **Archives:** all run evidence is retained under
  `~/TheysGone-lab/archive/` on the lab PC.

## Horde revalidation after save recovery (2026-11-30, one PC, two games, LAN)

- **Build:** ASI SHA-256
  `cec9a2125cfc9bfc0e1ac8ecf27ea2a0491bac80af675758bfc42add93b846b0`.
- **Run:** `horde-20261130T120156`, FAIL (33 PASS, 2 FAIL, 1 SKIP).
  Both isolated games joined the host's later save, rendered each other,
  exited through native menus, and left the guest and base save trees
  unchanged.
- **Natural horde:** the host displayed 120 nearby crowd members; the guest
  displayed 0. The guest independently generated 120 local members. The
  natural crowd still does not replicate.
- **Local placement and movement:** a manager-spawned member appeared on
  collision-supported ground; the reported API position stayed 101 cm from
  the requested point after native updates, with a matching visible
  component. The component frame override still failed, with 2,986 cm
  position error; native movement after the override was SKIP because the
  override did not hold.
- **Damage ordering:** five horde replicas preceded 83 forwarded hit events;
  none preceded the first replica. One unstreamed stand-in hit was blocked;
  no hit reached the guest before any horde replica.
- **Derived:** the guest-side native crowd can be generated and a single
  manager-spawned member can be placed near a supported ground point, but
  this does not replicate the host's natural crowd or establish persistent
  crowd movement. The damage-ordering guard passed this run's measured case.
- **Unknown:** multi-run reliability, broader concurrent-attacker timing,
  two-PC behavior, horde lifecycle/performance at scale, and a working
  per-member movement method.
- **Archive:** `~/TheysGone-lab/archive/horde-20261130T120156/`, including
  `results.json`, logs, snapshots and screenshots.

## Drop-in/out and broad co-op revalidation (2026-11-30, one PC, two games, LAN)

- **Build:** ASI SHA-256
  `cec9a2125cfc9bfc0e1ac8ecf27ea2a0491bac80af675758bfc42add93b846b0`.
- **Drop-in/out:** `dropinout-20261130T121405`, INCOMPLETE (31 PASS,
  2 SKIP). The guest joined from the title, left and returned to its own save,
  hot-rejoined from gameplay, and kept its saves unchanged. Both games exited
  through native menus and the base copy stayed unchanged. The two skipped
  checks would require intentionally crashing the guest; the lab does not do
  that, so this is not reported as PASS.
- **Broad co-op:** `coop-20261130T122543`, PASS (57/57). Both flashlights
  synchronized on and off in both directions; time and weather followed the
  host; eight debug-spawned enemies replicated and engaged the guest through
  its stand-in. The session stayed connected at 101, 400 and 800 m, through a
  guest checkpoint reload, and after teleports in both directions. Story
  signatures matched throughout. Both games exited through native menus;
  guest and base saves were unchanged.
- **Limits:** one-PC LAN only. This does not establish Steam transport,
  two-PC behavior, natural enemy replication or crash recovery.
- **Archives:** `~/TheysGone-lab/archive/dropinout-20261130T121405/` and
  `~/TheysGone-lab/archive/coop-20261130T122543/`, including results, logs,
  snapshots and screenshots.

## Supervised broad co-op revalidation (2026-11-30, one PC, two games, LAN)

- **Build:** ASI SHA-256
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
- **Run:** `coop-20261130T183617`, 671 seconds, **FAIL** (57 PASS,
  3 FAIL, 2 SKIP). Both isolated games joined, rendered each other's avatars
  and matched story signature `0cb9fb73/0`.
- **Gameplay checks:** both players' flashlights synchronized on and off in
  both directions; the guest followed host time and weather; eight
  debug-spawned enemies replicated and engaged the guest through its
  stand-in. The session stayed connected at 101, 400 and 800 m, through the
  guest's checkpoint reload, and after teleports in both directions. Story
  signatures still matched at the end.
- **Shutdown and saves:** both games were quit through their native menus.
  The Windows supervisors reported exit code 0, but the OS recorded signal
  11 for both game processes. The detach logs were present, but do not
  override the OS crash records; both clean-shutdown checks failed and both
  clones were retained. Guest and base-copy saves matched their baselines.
- **Scope:** this is a paired one-PC LAN result, not a two-PC, Steam-transport
  or three-player test. Gameplay checks passed, but the scenario is a FAIL
  because clean shutdown was not verified. Archived evidence:
  `~/TheysGone-lab/archive/coop-20261130T183617/`.

## Story scenario startup failure (2026-11-30, one PC)

- **Build:** ASI SHA-256
  `cec9a2125cfc9bfc0e1ac8ecf27ea2a0491bac80af675758bfc42add93b846b0`.
- **Run:** `story-20261130T123847`, FAIL. The host never reached gameplay and
  stopped answering the initial debug snapshot. The captured game display was
  black; the plugin log reached name/class initialization and Steam/UDP
  startup, then ended without a gameplay controller or crash report.
- **Recovery attempt:** Escape did not change the display. After approval,
  Alt+F4 and the advertised `WM_DELETE_WINDOW` protocol were each sent to the
  isolated game window. Neither exited the process. The lab's `stop` command
  correctly refused to stop the active game; no process was killed and no
  further game instance was launched at that time.
- **Save safety:** a read-only comparison after the close attempts found all
  26 isolated base save files matched the run baseline. The failed scenario
  could not verify the clone's exit or final clone-save state.
- **Recovery:** the user rebooted Cachy. After reboot, no game process or lab
  service remained and the base save tree still matched. The interrupted
  clone was moved, not deleted, to
  `~/TheysGone-lab/archive/retained-story-host-20261130T123847/`.
- **Retry:** `story-20261130T130719`, PASS (32/32), on a fresh clone. The guest
  loaded the host's later story, did not start a copy of PBC2, and stayed
  connected when the host started it. After leaving, the guest continued its
  own story. Guest and base saves were unchanged; both games exited through
  native menus.
- **Unknown:** why the first fresh host clone remained on a black screen
  before gameplay. The successful retry does not establish two-PC or Steam
  transport behavior.
- **Archives:** `~/TheysGone-lab/archive/story-20261130T123847/` and
  `~/TheysGone-lab/archive/story-20261130T130719/`.

## Horde POI steering follow-up (2026-11-30, one PC, two games, LAN)

- **Build:** ASI SHA-256
  `c1f15b23a1017e0d055688ec0af36ea8c783e449eed62f71b28585dd3b55c3a4`.
- **Run:** `horde-20261130T151024`, FAIL (30 PASS, 5 FAIL, 4 SKIP).
- **Natural horde:** the host displayed 122 nearby crowd members; the guest
  displayed 0. The guest generated 120 local members, confirming local
  generation but not replication of the host's crowd.
- **POI probe:** with `[Research] HordePoiControl=1`, the group-level
  `SetPOI` call did not change `GetPOI` to the selected candidate. The
  immediate readback stayed on the original POI, and the rollback call's
  immediate readback matched it. This did not verify all controller state.
  No steering/movement measurement followed
  because the setter did not select the target. This does not establish that
  the group setter is the only viable POI API.
- **Placement and transform:** a manager-spawned member was 108 cm from the
  collision-supported target after spawning and 103 cm after native updates;
  its visible component matched the queried transform. The frame-driven
  component override still missed by 2,946 cm, so native movement resuming
  after a held override was SKIP.
- **Damage ordering:** five horde replicas preceded 114 forwarded hit events,
  with none before the first replica. Five unstreamed stand-in hits were
  blocked.
- **Cleanup and saves:** the host exited through its native menu. The guest
  did not exit, so its clone was retained. The guest's original save tree and
  the isolated base save tree both matched their archived baselines while the
  guest process remained active; this is not an after-exit verification.
  Menu and normal close requests did not exit the guest. A window-manager
  close removed its visible game window while the game process remained
  running. No process was killed and no further scenario was started.
- **Post-reboot recovery:** the user rebooted the lab PC. Preflight found no
  visible game or active lab service; the stopped guest's 48 original files
  and the base's 26 files matched their respective archived baselines. The
  retained guest clone was moved, not deleted, to
  `~/TheysGone-lab/archive/retained-horde-guest-20261130T151024/`.
  This verifies the hashes after reboot, not a normal guest exit.
- **Quit diagnosis:** the screenshot shows the native quit confirmation and
  the runner sent Return, but the game did not exit or produce its normal
  exit log. The screenshot and logs do not establish why shutdown hung.
- **Derived and next:** natural horde replication and the component transform
  override remain unresolved; the measured damage-ordering guard passed this
  run. A subsequent actor-setter run and static trace are documented below;
  neither immediate readback establishes complete rollback.
- **Archive:** `~/TheysGone-lab/archive/horde-20261130T151024/`, including
  `results.json`, logs, snapshots and screenshots.

## Horde POI actor and shutdown follow-up (2026-11-30, one PC, two games, LAN)

- **Build:** ASI SHA-256
  `d963185d3ae54d5d3a08946e408c3983589c25259223a697649320609abc5c54`.
- **Setup:** the `horde` scenario used isolated clones, the later host save
  and `[Research] HordePoiControl=2` to probe group `SetPOIActor` with a
  live candidate actor and the original actor for rollback.
- **Run:** `horde-20261130T154712`, FAIL (28 PASS, 5 FAIL, 5 SKIP). The
  guest joined the host's save, both avatars rendered and story signatures
  matched. The host displayed 120 nearby natural crowd members; the guest
  displayed 0, then generated 120 locally.
- **POI and movement:** `SetPOIActor` did not select the candidate in the
  immediate `GetPOI` readback. The rollback call's immediate readback was
  the original POI. The test did not measure steering. A grounded manager
  spawn remained 101 cm from its requested target after native updates;
  the component frame override missed by 3,090 cm, so movement resuming
  after a held override was SKIP.
- **Damage:** five horde replicas preceded 113 forwarded hits, with none
  before the first replica. The unstreamed-hit guard check was SKIP because
  no pre-stream hit occurred.
- **Guest shutdown:** its `end` command logged restoration of debug saving
  and damage state, then a first-chance access violation was logged in
  `kernel32.dll` with a `ws2_32.dll` stack. The command returned no
  acknowledgement, subsequent snapshots failed, and the guest process
  disappeared without a normal-exit log. No native quit was verified.
  The retained result mailbox still contains the prior `god-off` request,
  even though the `end` result was logged; that log is emitted before the
  acknowledgement file is written.
  The logged ASI stack value points into its `.bss` data section, not
  executable code; it does not identify a plugin call site. The fault
  handler reports first-chance exceptions, so the log does not prove that
  this exception caused the disappearance.
- **Host shutdown:** the scenario observed the native quit confirmation and
  a `process: exiting` log. The OS also recorded a SIGSEGV on that host
  process's Steam IPC thread during shutdown. The runner scored host exit
  PASS, but the log alone did not establish a clean process exit.
  A subsequent read-only GDB inspection of the retained core could not read
  the faulting instruction or unwind its stack, so it did not identify a
  call site or establish the cause.
- **Runner follow-up, not a live run:** the new journal query matched this
  host SIGSEGV retrospectively and returned no guest record. The runner now
  fails and retains a clone for a reported game crash; absent or unavailable
  reports leave clean shutdown unverified (SKIP) and the clone retained.
  Crash reports may arrive late or be absent, so the query cannot prove a
  clean exit. Its behavior during a new scenario has not been live-tested.
- **Saves and recovery:** post-run preflight found no visible game or active
  lab service. The retained guest's 48 original files and the isolated
  base's 26 files matched their recorded baselines. The guest clone was
  moved, not deleted, to
  `~/TheysGone-lab/archive/retained-horde-guest-20261130T154712/`.
  This is a post-disappearance hash check, not a verified normal guest exit.
- **Unknown:** the cause of either shutdown failure, whether either POI
  setter affects delayed controller state despite the immediate readback,
  and two-PC behavior. Investigate shutdown before relying on repeatable
  unattended lab runs.
- **Archive:** `~/TheysGone-lab/archive/horde-20261130T154712/`, including
  results, logs, snapshots and screenshots. OS coredump metadata identifies
  the host process; it does not explain the guest's disappearance.

## POI controller state follow-up (build 19221447, static analysis)

- **Observed in disassembly:** the group `SetPOI` and `SetPOIActor` paths
  reach controller routine RVA `0x4c67c0`. The actor path reads an actor
  pointer at offset `0x348`. Group `GetPOI` reads through controller offset
  `0x588`, while setter branches also modify state at `0x590`, `0x598` and
  controller flags at `0x5b0`/`0x5b1`.
- **Derived:** an immediate `GetPOI` match alone cannot establish that all
  state touched by a setter was restored, or rule out a delayed effect.
  The roles of those other fields and the setters' later effects have not
  been verified live. The two preceding runs established only the reported
  immediate readbacks, not complete rollback.
- **Further static trace:** at RVA `0x4c0127`, another controller path tests
  bit 0 of `0x5b1`, reads the value at `0x590` and byte at `0x5a9`, then
  calls `0x4c67c0` with those values. This supports a deferred reuse of
  separate state; the conditions and effects have not been verified live.
- **Safety:** group POI mutation and restoration commands are disabled,
  including when the former `HordePoiControl` option is present. The lab
  scenario records steering as SKIP and does not issue those commands.
  Read-only `poi-info` remains available.
- **Next:** understand and independently observe the complete state and
  restoration mechanism before attempting another isolated mutation; also
  investigate the abnormal shutdowns before relying on unattended runs.

## Synthetic exit-supervisor probe (one PC, no game)

- On a disposable Wine 11.22 prefix, a synthetic Windows parent launched a
  synthetic child and read its process exit code. Normal return produced 0,
  an explicit error return produced 37, and an OS `SIGKILL` delivered only to
  the verified synthetic child produced 1. No game process was signalled.
- Sending `SIGSEGV` to the sleeping synthetic child did not reproduce the
  host's fatal crash: the child continued and returned its planned code. An
  initial attempt to force a native fault did not reach the fault. A later
  child-targeted native preload reset the synthetic child's signal handler
  and raised `SIGSEGV`; the OS recorded signal 11 and the parent reported
  exit code 1. This was Wine, not Proton or the game.
- **Proton follow-up:** without a headless display, the normal synthetic
  control stalled for over 30 seconds; a native backtrace showed it waiting
  in Wine's `server_init_process_done`. Only the identified synthetic
  supervisor and its Proton Steam shim were terminated.
- With the lab's headless gamescope setup, a file-instrumented synthetic
  parent reported child exit codes 0 and 37 for normal and explicit-error
  controls. Gamescope itself exited with a shell-reported SIGSEGV (status
  139) after both controls, so that outer status is not evidence of the
  child's exit code. This was a disposable Proton prefix, not a game run.
- A preload-targeted synthetic child received a fatal native `SIGSEGV` under
  Proton, confirmed by its OS crash record. However, the parent's file trace
  did not record a result in the preload runs, even though both parent and
  child were observed running. An inline fault attempt without the preload
  returned code 3 rather than reaching its fault. Thus native-fault exit
  supervision under Proton remains **unverified**, as does its effect on
  Steam and the game. The lab must continue to report clean exits as SKIP
  and retain clones until independently verified.

## Windows exit-code diagnostics and native teardown (2026-11-30)

- **Synthetic Proton controls:** removing the runtime-wide preload and using
  GDB only on the verified synthetic child produced an OS-confirmed native
  SIGSEGV. The Windows parent recorded exit code 1. The actual opt-in lab
  supervisor then recorded 0 for normal return, 37 for explicit error and 1
  for the same fatal-native-fault control. No game was signalled. Gamescope
  itself segfaulted on exit in these synthetic controls, independently of
  the reported Windows child code.
- **Live title-only run:** `shutdown-20261130T170210` used one isolated game
  with ASI SHA-256
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
  The game reached its native title, the runner observed and confirmed
  Quit to Desktop, and the game and service stopped. No gameplay, joining,
  horde mutation or paired co-op was exercised.
- **Contradiction:** the Windows supervisor recorded exit code **0**, and the
  ASI logged `process: exiting`, but the OS recorded game PID 18540 receiving
  SIGSEGV on thread `IPC:CSteamEngin` during shutdown. A zero Windows exit
  therefore does **not** establish clean native teardown. The run was
  **FAIL**, with 4 PASS, 1 FAIL and 1 SKIP; the crash-record check prevented
  the Windows zero from masking the crash.
- **Correction and scope:** the runner never promotes a zero Windows code to
  a clean-shutdown PASS, including when there is no OS crash record. Missing
  native-exit proof remains SKIP; nonzero Windows codes and OS game crashes
  fail the run. The new supervisor is opt-in diagnostics, not a clean-exit
  verifier or a fix for the crash.
- **Saves and recovery:** the title-only clone's guarded saves and the base
  copy's saves matched their baselines after exit. The clone was retained,
  logs and reports were archived outside the repository, and preflight was
  idle. The game was not killed.
- **No-co-op-ASI baseline:** a separate `shutdown-clean` clone moved only its
  copied `TheysGone.asi` out of the loader's directory, used the normal direct
  launch without the Windows supervisor, and reached the native title.
  Screenshots verified the selected Quit row and its confirmation before
  Return was sent. The game stopped, but the OS again recorded SIGSEGV on
  `IPC:CSteamEngin` (game PID 19727). Complete title-save and base-save trees
  matched their pre-quit baselines afterward. No gameplay or co-op ran, and
  the clone was retained without killing the game.
- **Derived, not a cause:** the co-op ASI and Windows supervisor are not
  required to reproduce this title-shutdown crash. The ASI loader and
  branding pak remained in that baseline; this was not a fully stock-game
  control. The fault's cause and any relationship to the separate
  gamescope shutdown crash remain unknown. Only Proton Experimental was
  installed; no alternate runtime was installed or substituted.

## Horde revalidation after Windows exit diagnostics (2026-11-30, one PC, two games, LAN)

- **Builds:** the isolated executable SHA-256
  `17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`
  matches build 19221447 in the repository manifest. The ASI SHA-256 was
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
- **Run:** `horde-20261130T182212`, 592 seconds, **FAIL** (31 PASS,
  3 FAIL, 5 SKIP). The two isolated LAN clients joined, rendered each
  other's avatars and matched story signature `435582d4/70`.
- **Natural horde:** after the host's two generator calls, its active crowd
  group reported 120 members and the host saw 120 visible crowd members.
  The guest saw zero. The guest then generated 120 local members; a later
  read saw 121 after the separate manager-spawn probe. This still fails
  host-to-guest natural-horde replication.
- **Other enemy traffic:** the guest log recorded five `swarmer_horde_c`
  enemy-pawn replicas and 101 forwarded hits, with no hit before the first
  replica. One unstreamed stand-in hit was blocked. These checks passed but
  do not mean the 120 crowd-managed horde members were replicated.
- **Crowd probes:** read-only POI inspection passed; setter/rollback probes
  remained disabled. A manager-spawned guest-local member stayed about
  102 cm from its collision-supported target after native updates, with the
  visible component matching the queried transform. The separate frame
  override failed by 3,082 cm, so native movement resuming after that
  override remained SKIP.
- **Shutdown and saves:** both games were quit through their native menus
  and stopped. The host Windows supervisor reported exit code 0, but the OS
  recorded SIGSEGV (signal 11) for game PID 22817; host clean shutdown
  failed. The guest supervisor also reported 0, with no OS crash record;
  clean guest shutdown remained SKIP, not PASS. Both clones were retained.
  The guest's own save tree and the isolated base copy's saves matched
  their baselines. After verifying the lab was idle, the clones were moved
  intact to
  `~/TheysGone-lab/archive/retained-horde-host-20261130T182212/` and
  `~/TheysGone-lab/archive/retained-horde-guest-20261130T182212/`.
- **Static interpretation:** production `FinishEnemyScan` selects from the
  AI-pawn scan (`g_enemyScan.pawns`); the horde diagnostic separately
  observes crowd-group members and their mesh components. Raising the
  ordinary pawn stream cap alone would not represent this 120-member
  crowd. A separate crowd-member replication path and a safe way to render
  and track its moving members on the guest are still needed. The POI
  controller's pending state remains insufficiently understood, so no
  mutation was attempted.
- **Scope:** this was a paired one-PC LAN run, not a two-PC, Steam-transport
  or three-player test. Archived evidence:
  `~/TheysGone-lab/archive/horde-20261130T182212/`.

## Separate gameplay and shutdown verdicts, host fault and startup hang (2026-12-01, one PC, two games, LAN)

- **Change under test:** the lab scorer now reports a gameplay verdict and a
  shutdown verdict. A shutdown crash is `KNOWN` only when every OS crash
  record is SIGSEGV on thread `IPC:CSteamEngin` (the no-ASI baseline
  signature), the journal has no errors and the Windows exit code is absent
  or 0. Anything else fails shutdown. The `shutdown` scenario stays strict.
  The ASI SHA-256 was unchanged:
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
- **Run 1:** `coop-20261201T105606`, 732 s: 53 PASS, 2 FAIL, 2 SKIP, 2 KNOWN
  (gameplay FAIL, shutdown KNOWN). Both games' shutdown crashes matched the
  known signature and were scored separately, as intended. Gameplay failed
  because the idle host, without god mode, was grabbed by a debug-pack
  swarmer, the screenshot shows the escape prompt, and it died (HP
  121.9 → 0). It respawned at its checkpoint, and the 101 m distance check
  ran during the death. *Fix:* the scenario turns on host god mode before
  `spawn-pack` and adds a "host survives the enemy pack" check.
- **Run 2:** `coop-20261201T111300`, 851 s: 40 PASS, 12 FAIL, 4 SKIP, 1 KNOWN
  (gameplay FAIL, shutdown KNOWN for the guest). Observed:
  - The host survived the pack (health 121.875).
  - The 101/400/800 m distance checks passed, and so did the guest's
    checkpoint reload past the play area.
  - About a minute later the host's plugin logged
    `exception 0xc0000005 at DaysGone.exe+0x2b954fe (read 0x1c0)` on
    thread 516. The process ended without an OS crash record or an exit
    token, and every later host check failed.
  - In the 5 s before the fault, the host built 14 human-NPC replicas
    (`*_mod_head_morph`) streamed from the guest's region 800 m away. Eight
    of them were partial and were rebuilt about 1–3 s later; the last three
    were rebuilt 1.2 s before the fault.

  *Derived (static):* the faulting instruction is in a 1,244-instruction
  engine function that indexes 64-byte matrices by 16-bit bone indices. A
  read at `0x1c0` is bone 7 of an array whose data pointer is null. That
  fits a skinning pass that reads an empty bone-transform array, for
  example a slave part following a master pose that has none. *Unknown:*
  - which component faulted;
  - whether the replica rebuild caused it. Seven earlier `coop` host logs
    built 15–28 such replicas, one with 14 rebuilds, without a fault.

  No code change was made from this single sample.
- **Run 3:** `coop-20261201T113144`, FAIL: the host never reached gameplay.
  Its plugin log stopped at 11:32:25, after Steam and UDP startup. That is
  the same point as `story-20261130T123847`, before the first plugin tick;
  normal startups log `perf` about 7 s later. The display stayed black. The
  process kept using CPU (about 70% of one core over 20 s, 11 minutes
  after launch). Escape changed nothing and the debug control never
  answered.
  - A 10 s `/proc` sample showed one worker thread using about 47% of a
    core, repeatedly calling the ntsync wait ioctl with a timeout. The
    main thread used about 4% and mostly waited in `ntsync_schedule`. The
    audio threads were active.
  - A stack sample was not possible: `ptrace_scope` is 1 and there is no
    passwordless sudo.
  - No process was killed; the game was still running when this entry was
    written.
- **Saves:** the guest's own save tree matched its baseline in runs 1 and 2.
  The base-copy check was SKIP because the host's exit was not verified.
- **Scope:** paired one-PC LAN only. The scorer behaved as designed on real
  crash records. Roadmap item 1's PASS criterion is not met yet: no run has
  completed gameplay since the change.
- **Archives:** `~/TheysGone-lab/archive/coop-20261201T105606/`,
  `coop-20261201T111300/` and `coop-20261201T113144/`; retained clones
  `retained-coop-{host,guest}-20261201T105606/` and
  `retained-coop-{host,guest}-20261201T111300/`.

### Gameplay pass after recovering the startup hang (2026-12-01, one PC, two games, LAN)

- **Recovery:** after authorization, sent SIGTERM to only the stuck isolated
  host clone (PID 53425). It exited within one second. `labctl preflight`
  then reported IDLE. No guest clone existed for the failed startup run; the
  host clone was retained at
  `~/TheysGone-lab/archive/retained-coop-host-20261201T113144/`.
- **Run:** `coop-20261201T115722`, 684 s, **PASS** (gameplay PASS, shutdown
  KNOWN): 57 PASS, 3 SKIP, 1 KNOWN. This is the first gameplay PASS with the
  new split verdict. The known host shutdown SIGSEGV on `IPC:CSteamEngin`
  was classified separately; the guest had no crash record but its clean
  exit could not be verified, so shutdown remained unverified for the guest.
- **Gameplay observed:** host and guest joined and rendered each other's
  avatars; both flashlight directions and off transitions passed; time and
  weather synchronized; the guest saw all 8 host enemy replicas and combat
  hit the stand-in; the host survived the enemy pack. Story signature
  `0cb9fb73/0` matched at join, after checkpoint reload and at the end.
  Separation at 101, 400 and 800 m, guest checkpoint reload/respawn, both
  teleport directions, continued connection and avatar recovery all passed.
- **Save safety:** guest saves and isolated base-copy saves matched their
  baselines after exit. The two game clones were retained intact at
  `~/TheysGone-lab/archive/retained-coop-host-20261201T115722/` and
  `retained-coop-guest-20261201T115722/`. A final `labctl preflight`
  reported IDLE.
- **Crash follow-up:** neither log contains a fault. However, neither host
  nor guest logged a `*_mod_head_morph` human-NPC replica in this run, so
  this does not retest the replica rebuild sequence that preceded the
  earlier host access violation. That failure remains open; this pass only
  establishes the tested gameplay paths on one PC.
- **Scope:** one-PC LAN only; not evidence for two-PC Steam transport, natural
  horde-crowd replication, or more than two players.

### Targeted human-NPC replica rebuild regression (2026-12-01, one PC, two games, LAN)

- **Run:** `replica-rebuild-20261201T130353`, 630 s, **PASS** (gameplay PASS,
  shutdown KNOWN). The archived run is
  `~/TheysGone-lab/archive/replica-rebuild-20261201T130353/`.
- **Reproduction:** after the guest crossed the play-area boundary and
  checkpoint-reloaded, it returned to the 800 m region. Its ambient spawner
  requested 14 Marauders and returned true; `crowd-probe` selected all 14.
  The host logged two partial `m_mod_head_morph`/`f_mod_head_morph` replica
  builds, then completed both rebuilds. The strict scenario recorded fresh,
  responsive host snapshots for 20 s after the partial builds. No host
  gameplay fault was recorded in the run log.
- **Save safety and shutdown:** the guest's own saves and the isolated base
  copy matched their baselines. Both menu-quit shutdowns again produced the
  known SIGSEGV on `IPC:CSteamEngin`; both clones were retained, separately
  from the gameplay PASS. `labctl preflight` reported IDLE afterward.
- **Conclusion:** this establishes that the risky rebuild path can be
  reproduced and survived once; it does not explain or rule out the
  intermittent host access violation. The fault remains open. Do not repeat
  this unchanged scenario without a new stress hypothesis or diagnostic.
- **Scope:** paired one-PC LAN only; not a two-PC, Steam-transport or
  multi-player result.

### Native listener readiness and teardown (2026-12-01, one PC, two games)

- **Hypothesis:** both isolated games can initialize distinct Steam users,
  and the host can attach an idle native Steam listener before a guest join.
  The run used game build 19221447 and ASI SHA-256
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
  Both games started solo with the matching native replication research
  settings; no guest join was attempted.
- **Run:** `native-readiness-20261201T135337`, **FAIL** (478 s). Both games
  reached gameplay, but the guest logged `Steam is not initialized (no
  Steam user)`, so distinct-user readiness was SKIP. The host logged
  `UWorld::Listen returned true`; its network probe showed the world owned
  the same `SteamNetDriver` with `ServerConnection=null` and
  `ClientConnections=0`. The initial scorer incorrectly failed that
  listener check because it did not parse Unreal's class-and-path format.
  This is evidence of a host listener, not a connected client.
- **Teardown:** both games remained responsive after the probe and ended
  their protected debug sessions. The guest reached the title and quit via
  its menu. The host's return-to-title request instead briefly removed its
  pawn, then loaded a pawn into a black screen; the title was not reached
  and the runner retained the live clone. During that return, the experimental
  hook logged dropped `ServerUpdateLevelVisibility` and
  `ClientUpdateLevelStreamingStatus` calls on the local host controller.
  Escape did not reveal a menu.
  A normal Alt+F4 close request stopped the isolated host; the OS recorded
  the known `IPC:CSteamEngin` SIGSEGV on both game exits. This host return
  failure is distinct from that known shutdown crash.
- **Save evidence:** after the guest's debug session restored saving and it
  returned to the title, its isolated `SaveGames/profile.sav` changed; all
  other guarded files matched. Its modification time was during that
  transition, consistent with the normal title profile write. The run did
  not transfer a host save. The old scenario incorrectly required a solo
  profile to stay unchanged after saving was restored; the revised check
  verifies the guest saves while the protected debug session is active.
  The isolated base save tree matched its baseline after both games stopped.
- **Derived:** a second initialized Steam user and safe native-listener
  teardown are prerequisites for the native join spike. The readiness
  scenario no longer starts a listener; it checks only isolated solo
  startup and Steam identities.
- **Unknown:** whether the listener caused the return-to-title failure,
  whether the guest can connect, and whether native movement, combat and
  enemy presentation work for the required duration. One-PC startup and an
  idle listener do not establish Steam co-op or two-PC behavior.
- **Cleanup:** preflight reported IDLE. Both stopped clones were moved
  intact to `~/TheysGone-lab/archive/retained-native-readiness-{host,guest}-20261201T135337/`;
  the run and host recovery log are in
  `~/TheysGone-lab/archive/native-readiness-20261201T135337/`.

### Native settings without a listener (2026-12-01, one PC, two games)

- **Hypothesis:** with the same native research settings but no
  `net-listen`, both solo games return to the title, and the guest's saves
  remain unchanged while its protected debug session is active.
- **Run:** `native-readiness-20261201T141017`, **INCOMPLETE** because the
  guest again had no initialized Steam user. Both games reached and remained
  in solo gameplay. The guest's guarded saves matched during the debug
  session, both debug sessions restored their settings, and both games
  returned to the title and quit through their native menus. The isolated
  base save tree matched its baseline.
- **Shutdown:** the host had the known `IPC:CSteamEngin` SIGSEGV; the
  guest's clean shutdown was unverified, with no OS crash record. Both
  clones were retained. Preflight reported IDLE, and the stopped clones
  were moved intact to
  `~/TheysGone-lab/archive/retained-native-readiness-{host,guest}-20261201T141017/`.
- **Derived:** the settings alone did not reproduce the preceding host
  return failure in this control. Listener activation and its associated
  hooks remain possible causes, not a proven diagnosis. No native join,
  replication or two-PC behavior was tested.
- **Archive:** `~/TheysGone-lab/archive/native-readiness-20261201T141017/`.

### Native host listener without streaming-RPC drops (2026-12-01, one PC, one game)

- **Hypothesis:** an idle native listener can return the host to the title
  when the experimental streaming-RPC drops are disabled.
- **Run:** `native-listener-20261201T142052`, **PASS** (221 s), with
  `DropStreamingStatus=0` and `DropLevelVisibility=0`. The Steam user
  initialized, `UWorld::Listen` returned true, and the world-owned
  `SteamNetDriver` had no server or client connection. The host responded
  in solo gameplay 60 seconds after the listener started, its saves
  matched during the protected debug session, and the debug session restored
  its settings. The listener was not re-probed after the wait, so its
  continued presence is unverified. The host returned to the title and quit
  via its native menu; the isolated base save tree matched its baseline. The
  ASI SHA-256 was
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
- **Shutdown and cleanup:** the host had the known `IPC:CSteamEngin`
  SIGSEGV on exit. Preflight reported IDLE, and the stopped clone was moved
  intact to
  `~/TheysGone-lab/archive/retained-native-listener-host-20261201T142052/`.
- **Derived:** disabling the filters is consistent with the earlier failed
  host return being related to streaming-RPC suppression, but this was a
  host-only run rather than the earlier two-game setup, so it does not
  prove the cause. Previous guest connections disconnected amid streaming
  RPCs when these filters were absent; this result does not make that a
  viable joined configuration.
- **Unknown:** joined-guest teardown, a safe way to filter only guest
  streaming RPCs, and native movement, combat and enemy replication remain
  untested by this run.
- **Archive:** `~/TheysGone-lab/archive/native-listener-20261201T142052/`.

### Mid-mission LAN join regression (2026-12-01, one PC, two games)

- **Hypothesis:** a guest joining during the host's PBC2 mission loads the
  host's open-world snapshot, stays beside the host through the scripted
  PBC2-to-PBC3 transition, and retains its own saves.
- **Run:** `midjoin-20261201T142758`, **PASS** (636 s; gameplay PASS,
  shutdown KNOWN). The guest joined from its title screen, verified the
  host's offered open-world save and displayed the host's mission without
  starting its own copy. Both avatars were present, the guest's screen was
  not black, and it was 1.7 m from the host. After the debug command ended
  PBC2 and PBC3 started, the session and both avatars remained present;
  the guest still waited in open-world progress.
- **Save and shutdown evidence:** the guest's isolated title startup changed
  its checkpoint and profile before the join baseline was taken. Its own
  saves then matched that baseline after exit, and the isolated base save
  tree matched. Both games quit through their native menus; both had the
  known `IPC:CSteamEngin` SIGSEGV on exit. Preflight reported IDLE, and both
  stopped clones were retained intact in
  `~/TheysGone-lab/archive/retained-midjoin-{host,guest}-20261201T142758/`.
- **Scope:** one-PC custom LAN, with a debug-driven mission transition. This
  does not show guest participation in mission objectives, native
  replication, Steam transport, two-PC play, or more than two players.
  The ASI SHA-256 was
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
- **Archive:** `~/TheysGone-lab/archive/midjoin-20261201T142758/`.

### Guest fault after story catch-up (2026-12-01, one PC, two games)

- **Hypothesis:** after a host completes an open-world job, the guest catches
  up to the new host save and remains connected through a scripted
  PBC2-to-PBC3 transition.
- **Run:** `catchup-20261201T143959`, **FAIL** (742 s). The host's completed
  count rose from 70 to 71; the guest loaded and verified the host's new
  save, matched its story signature and regrouped 0.9 m away. It remained
  connected at the start of PBC2. After the host entered PBC3, the guest
  stopped answering snapshots and both avatars disappeared.
- **Fault evidence:** just before the guest stopped logging, a partially
  loaded `skizzo_head_skizzo` companion replica was created with 486 bones
  and no additional parts. Four milliseconds later the ASI logged
  `0xc0000005` at `DaysGone.exe+0x1d58ec8`, reading `0x40`; no plugin
  detach followed. The handler records first-chance exceptions, so the line
  alone is not proof of an unhandled fault. The guest did not answer later
  snapshot requests, `lab.sh stop` found it no longer running, and no OS
  coredump or supervised exit code was available.
- **Static follow-up:** the isolated executable's SHA-256 matched build
  19221447. `tools/re/dis.py` places the fault at `mov rcx,[r8+0x40]`
  inside a function referencing `D3D11UAV.cpp` and
  `Direct3DDevice->CreateShaderResourceView`. This is consistent with a
  null D3D11 resource pointer, but does not identify why it was null or
  prove that the replica caused it. The earlier mid-join run survived a
  similar partial Skizzo replica.
- **Possible call chain:** two values in the handler's scanned stack were
  `DaysGone.exe+0x1e0070b` and `+0x28d65c5`. The first follows a virtual
  call whose wrapper moves `r9` into `r8`; the second follows a virtual call
  that loads `r9` from `[rax+0x30]`. The binary has a table containing the
  wrapper and faulting function at offsets matching those virtual slots.
  This suggests an earlier null resource may have been forwarded, but the
  handler scans stack words rather than unwinding frames, and the active
  virtual table was not captured. The chain is a hypothesis, not proof.
- **Save and cleanup evidence:** the runner marked guest and base save
  checks SKIP because it could not verify a normal guest quit. After
  preflight reported IDLE, an independent comparison against the archived
  baselines found zero changes in all 48 guarded guest files and 26 isolated
  base files. The host quit through its native menu with the known
  `IPC:CSteamEngin` SIGSEGV. Both stopped clones were retained intact in
  `~/TheysGone-lab/archive/retained-catchup-{host,guest}-20261201T143959/`.
- **Derived and unknown:** job catch-up worked in this run, but the complete
  mission-chain regression did not. The D3D11 failure, any connection to
  replica loading, and two-PC behavior remain unverified. A recorded
  gameplay exception now fails the scenario even without an OS crash record;
  that classification does not assert the exception was unhandled.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261201T143959/`. The ASI
  SHA-256 was
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.

### Companion-suppression control (2026-12-01, one PC, two games)

- **Hypothesis:** if the previous fault requires creating a companion
  replica, suppressing friendly replicas throughout the same catch-up and
  PBC2-to-PBC3 transition should avoid that particular fault. A failure at
  the same site despite suppression would argue against that requirement;
  one passing run cannot establish causation for an intermittent fault.
- **Control:** a session-only ASI skipped friendly replicas before mesh
  creation; it was not a production fix. Both games used that ASI
  (SHA-256
  `e3d0fe0c93ea03aeb202dfc0e6831edc3d4cb9aaf1a0b07e07e6472282b27751`)
  and the optional Windows exit supervisor, unlike the unsupervised failing
  run. The guest log recorded three suppressed Skizzo replicas and no
  Skizzo replica creation or gameplay exception.
- **Run:** `catchup-20261201T150906`, **PASS** (714 s; gameplay PASS,
  shutdown KNOWN). The guest caught up from 70 to 71 completed jobs and was
  0.9 m from the host. It remained connected in free roam with both player
  avatars present through the debug-driven PBC2-to-PBC3 transition.
  Guest and isolated-base saves matched their guarded baselines. Both games
  quit through their native menus; both had the known `IPC:CSteamEngin`
  SIGSEGV despite Windows exit code 0. Preflight reported IDLE, and the
  stopped clones were retained intact in
  `~/TheysGone-lab/archive/retained-catchup-{host,guest}-20261201T150906/`.
- **Derived and unknown:** the control is consistent with, but does not
  prove, a relationship to companion rendering; the preceding failure was
  intermittent and the launch supervision also differed. Disabling the
  companion is not acceptable co-op behavior and was not committed.
  A further diagnostic can request all advertised companion mesh objects
  before creating a replica, then require evidence that a complete Skizzo
  replica actually appeared. A loaded UObject does not prove its GPU
  resource is ready. Any passing result remains one-PC evidence only.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261201T150906/`.

### Complete companion mesh control (2026-12-01, one PC, two games)

- **Hypothesis:** requesting every advertised companion mesh and deferring
  creation until all four mesh UObjects are present can exercise the same
  catch-up/PBC3 path without a partial Skizzo replica. This tests a narrower
  asset-loading hypothesis than suppressing companions altogether.
- **Control:** a session-only ASI added that guard before replica creation;
  both games used SHA-256
  `dc991922485c555ddabdbb1795e24b0b77a16a3cffbe23bba4d72544079e9c07`
  with the Windows exit supervisor. No normal gameplay code was changed.
- **Run:** `catchup-20261201T153602`, **PASS** (684 s; gameplay PASS,
  shutdown KNOWN). The guest caught up from 70 to 71 completed jobs and was
  0.9 m from the host. Both player avatars remained present through the
  debug-driven PBC2-to-PBC3 transition, while the guest waited in free roam.
  At 15:45:15.116 the guest logged `waiting for companion 5 (4 meshes)`;
  at 15:45:16.143 it built Skizzo with 486 bones and 3 parts. Earlier
  Skizzo replicas 3 and 4 also had all 3 parts. There was no partial Skizzo
  build or gameplay exception in the guest log. These are construction
  logs, not visual proof of the companion's final rendering.
- **Save and shutdown evidence:** guest and isolated-base hashes matched.
  Both games quit through their native menus; both had the known
  `IPC:CSteamEngin` SIGSEGV despite Windows exit code 0. Preflight reported
  IDLE. Both stopped clones were retained intact in
  `~/TheysGone-lab/archive/retained-catchup-{host,guest}-20261201T153602/`.
- **Derived and next diagnostic:** the intended complete-mesh control was
  exercised and survived once, but UObject presence does not establish GPU
  resource readiness. Neither this nor the suppression control proves the
  intermittent fault's cause. Do not ship either diagnostic as a fix.
  Before another story run, arrange a targeted capture of the failing
  resource's owner and readiness/lifetime, so a recurrence can distinguish
  incomplete render data from a released resource or an unrelated renderer
  path. No new engine offsets are justified by these controls.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261201T153602/`.

### Matched native-listener filter controls (2026-12-01, one PC, one game)

- **Hypothesis:** the global streaming-RPC drops interfere with the listen
  host's own return-to-title streaming. Compare host-only listeners with
  both filters disabled and enabled, using the same ASI and Windows exit
  supervisor. No guest joins either run.
- **Unfiltered:** `native-listener-20261201T154834`, **PASS** (242 s;
  gameplay PASS, shutdown KNOWN). Fresh probes before and after the
  60-second hold showed the same named world-owned idle `SteamNetDriver`,
  with no server/client connection. A captured gameplay image showed
  normal daylight rendering, not a black screen. Protected host saves and
  isolated-base hashes matched. The host returned to the native title and
  quit through its menu; it had the known `IPC:CSteamEngin` SIGSEGV despite
  Windows exit code 0.
- **Global filters enabled:** `native-listener-drops-20261201T155323`,
  **FAIL** (194 s; gameplay FAIL, shutdown UNVERIFIED). The same
  before/after listener checks, gameplay capture, protected host-save
  check and debug-session restoration passed. The host then failed its
  title-return check and remained running. Its log recorded dropped
  `ServerUpdateLevelVisibility` and `ClientUpdateLevelStreamingStatus`
  on `BendDefaultPlayerController_C_0` during the return. The probe showed
  that local controller had `NetConnection=null` and `Player=LocalPlayer`.
  A subsequent screenshot was entirely black.
- **Recovery and save evidence:** a normal Alt+F4 window-close request
  stopped the filtered host; its Windows supervisor reported exit code 0,
  which does not establish clean native teardown. Preflight reported IDLE.
  An independent post-IDLE check found zero changes in all 26 isolated-base
  files. Keep the runner's historical base-check SKIP and shutdown
  UNVERIFIED verdict; these later observations do not rewrite them.
  Both control clones were retained intact under
  `~/TheysGone-lab/archive/retained-native-listener-host-20261201T154834/`
  and `retained-native-listener-drops-host-20261201T155323/`.
- **Derived:** the matched controls implicate global suppression of local
  host streaming calls, rather than listener creation alone. The narrow
  correction requires a live reflected controller `NetConnection` before
  dropping a matching RPC. A null, stale or unreadable connection preserves
  the engine call; an unreadable property is logged. No offsets are added.
  This still does not establish safe filtering for a joined guest.
- **Correction regression:** `native-listener-drops-20261201T160018`,
  **PASS** (222 s; gameplay PASS, shutdown UNVERIFIED), using the
  connection-gated ASI SHA-256
  `e3938dcc45ea4f380974c995c1d0fad86023a30b1f92e02dd72c352d95dd79b3`.
  The same named idle listener was present before and after the 60-second
  hold. During return, the log explicitly preserved both local
  `ServerUpdateLevelVisibility` and `ClientUpdateLevelStreamingStatus`
  calls because there was no live `NetConnection`. The host reached its
  title menu, quit at the native confirmation and logged process detach.
  Protected host saves and isolated-base hashes matched. Windows reported
  exit code 0 with no OS crash record, which is not clean native-shutdown
  proof. Preflight reported IDLE; the stopped clone was retained intact in
  `~/TheysGone-lab/archive/retained-native-listener-drops-host-20261201T160018/`.
  This reproduces and fixes the observed host-only return failure, not
  joined-guest replication or teardown. `make test build` passed the C++
  tests and all 187 Python tests; the requested Snyk scanner was unavailable.
- **Build and archives:** both controls used ASI SHA-256
  `fb60852845244d51fe9fda90a9fca1dd35d1d6ae9fe2a1a9d795a86a44d40eb3`.
  Run archives use their scenario/run names under
  `~/TheysGone-lab/archive/`; the failed run also retains
  `host-after-window-close.log`, its supervisor report and
  `post-idle-base-check.txt`.

### Complete companion mesh catch-up rerun (2026-12-01, one PC, two games)

- **Run:** `catchup-20261201T173759`, **PASS** (675 s; gameplay PASS,
  shutdown KNOWN), using the session-only complete-mesh diagnostic ASI
  SHA-256
  `dc991922485c555ddabdbb1795e24b0b77a16a3cffbe23bba4d72544079e9c07`.
  The guest joined the host's save, matched story progress at 70 completed
  jobs, caught up to 71 after the host's job, and was 0.9 m from the host.
  Both avatars remained visible through the PBC2-to-PBC3 transition.
- **Diagnostic evidence:** guest log recorded
  `diagnostic: waiting for companion 6 (4 meshes)` at 17:46:10.544 and
  built replica 6 with 486 bones and 3 parts at 17:46:13.742. This wait
  and build occurred as PBC2 was starting, before the guest observed PBC3
  at 17:46:51.111. During PBC3, replica 8 was also logged with 486 bones
  and 3 parts. No partial Skizzo build or gameplay exception appeared in
  the guest log. These logs establish UObject-level construction only,
  not GPU resource readiness or final rendering.
- **Control verdict:** the main catch-up scenario passed, but
  `score-complete-companion.py` returns **INCOMPLETE** because its specific
  requirement is a deferred build after the guest observes PBC3; this run's
  only deferred build preceded that marker. Do not count this as another
  completed PBC3 control or as evidence that the intermittent fault is
  fixed.
- **Save and shutdown evidence:** guest-owned saves and the isolated base
  copy were unchanged. Both games quit through their native menus; both
  recorded the known `IPC:CSteamEngin` SIGSEGV despite Windows exit code 0,
  so both clones were retained. Lab status was inactive after the run.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261201T173759/`.

### Broad co-op feature check and cleanup timeout (2026-12-01, one PC, two games)

- **Run:** `coop-20261201T175419`, **FAIL** (gameplay FAIL, shutdown
  KNOWN), using the normal packaged ASI SHA-256
  `e3938dcc45ea4f380974c995c1d0fad86023a30b1f92e02dd72c352d95dd79b3`.
  The run recorded 55 PASS checks before cleanup. Both players' flashlight
  on/off states, host time (18.80) and weather (1) reached the partner.
  Eight host enemy sources produced eight guest replicas; five targeted the
  guest's stand-in, but no enemy hit was recorded. Both stayed connected at
  101, 400 and 800 m. The guest's checkpoint reload, regroup at 2 m and
  final story-signature match also passed.
- **Failure and manual recovery:** the host returned to a `FIGHT OR FLIGHT`
  loading tip during the scripted return-to-title step. The runner timed out
  before the host reached the title and recorded two cleanup FAILs; this is
  the run's gameplay FAIL, not a failed co-op feature check. After the run,
  pressing the displayed Continue key advanced through the title splash; the
  host then quit through the native menu. Its log recorded `process: exiting`
  and the supervisor later reported Windows exit code 0. Keep the original
  runner verdict unchanged; this post-run recovery is not a clean-shutdown
  reclassification. The guest had the known `IPC:CSteamEngin` SIGSEGV.
- **Save and clone evidence:** the runner passed the guest-owned-save check
  but skipped its base-copy check because host cleanup was unverified.
  Independently comparing the 26 base-copy files against the run baseline
  found zero changes. Both clones were retained; after manual quit, preflight
  was IDLE. The title-loading prompt needs explicit cleanup handling before
  this scenario can be relied on for an unattended final verdict.
- **Archive:** `~/TheysGone-lab/archive/coop-20261201T175419/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-coop-{host,guest}-20261201T175419/`.

### Drop-in/out and own-save rejoin (2026-12-01, one PC, two games)

- **Run:** `dropinout-20261201T181550`, **INCOMPLETE** (gameplay
  INCOMPLETE, shutdown KNOWN), using the normal packaged ASI above. The
  guest joined from its title, left while the host kept playing, and the
  host removed its avatar. The guest returned to its own save, then
  hot-joined again from gameplay; the host and guest saw each other and
  story progress matched after rejoin. All 29 executed checks passed.
- **Limit and safety:** the two deliberate guest-crash checks were SKIP
  because the lab does not safely inject a game crash; they are not passes.
  The guest's own saves and isolated base copy were unchanged. Both games
  recorded the known `IPC:CSteamEngin` SIGSEGV and both clones were retained.
  Preflight was IDLE afterward.
- **Archive:** `~/TheysGone-lab/archive/dropinout-20261201T181550/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-dropinout-{host,guest}-20261201T181550/`.

### Story save ownership and mission isolation (2026-12-01, one PC, two games)

- **Run:** `story-20261201T182922`, **PASS** (gameplay PASS, shutdown
  KNOWN), using the normal packaged ASI. The guest joined the host's later
  save at 70 completed jobs from its earlier story, started within 1.8 m,
  and did not start a copy of the host's PBC2 mission. The guest saw the
  host's mission, left, and returned to its own earlier story progress.
- **Save and shutdown evidence:** guest-owned saves and the isolated base
  copy were unchanged. Both games quit through their native menus; both
  recorded the known `IPC:CSteamEngin` SIGSEGV despite Windows exit code 0.
  Both clones were retained and preflight was IDLE.
- **Archive:** `~/TheysGone-lab/archive/story-20261201T182922/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-story-{host,guest}-20261201T182922/`.

### Joining during PBC2 (2026-12-01, one PC, two games)

- **Run:** `midjoin-20261201T184153`, **PASS** (gameplay PASS,
  shutdown KNOWN), using the normal packaged ASI. The guest joined after
  the host had started PBC2. The host offered its pre-mission open-world
  snapshot; the guest loaded that progress, stayed out of PBC2 locally,
  saw the host's mission from 1.7 m away, and remained connected through
  the PBC2-to-PBC3 transition with both avatars visible.
- **Save and shutdown evidence:** guest-owned saves and the isolated base
  copy were unchanged. Both games recorded the known `IPC:CSteamEngin`
  SIGSEGV despite Windows exit code 0. Both clones were retained and
  preflight was IDLE.
- **Archive:** `~/TheysGone-lab/archive/midjoin-20261201T184153/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-midjoin-{host,guest}-20261201T184153/`.

### Standard co-op regression after guest checkpoint reload (2026-12-01, one PC, two games, LAN)

- **Run:** `coop-20261201T185857`, **FAIL** (gameplay FAIL, shutdown
  KNOWN), using the normal packaged ASI SHA-256
  `e3938dcc45ea4f380974c995c1d0fad86023a30b1f92e02dd72c352d95dd79b3`.
  Results recorded 40 PASS, 13 FAIL, 4 SKIP and one KNOWN check. Initial
  join, avatars, story signature, both flashlight directions and off states,
  time, weather, eight enemy replicas, enemy targeting and two recorded
  12-point hits all passed. Both games stayed connected and alive at 101,
  400 and 800 m; the guest also reloaded its checkpoint and respawned.
- **Session loss and host fault:** after that respawn, the host snapshot had
  no connection state and the guest reported disconnected; neither side had
  a live partner avatar, and teleport failed because there was no partner.
  The host then had no pawn and logged an access violation at
  `DaysGone.exe+0x2b954fe` (read `0x1c0`) at 19:08:36.586. In the preceding
  four seconds, the host log showed 14 enemy replicas (IDs 5-18) requesting
  unloaded meshes and rebuilding from two to three parts; the last rebuild
  was logged about 1.1 seconds before the exception. This is temporal
  association only, not proof that mesh rebuilding caused the fault.
- **Cleanup and save evidence:** the host stopped answering snapshots after
  the fault, so its menu quit and the base-copy save check were unverified.
  The guest quit through its native menu and its own saves were unchanged.
  Both clones were retained; after the run the lab preflight was IDLE. The
  run did not reach the title cleanup path and does not test the new
  Continue-tip handler.
- **Archive:** `~/TheysGone-lab/archive/coop-20261201T185857/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-coop-{host,guest}-20261201T185857/`.

### Paired join and title cleanup regression (2026-12-01, one PC, two games, LAN)

- **Attempt and run:** `pair-20261201T191610` started no games because the
  retained clones from the previous run occupied the lab's fixed `host` and
  `guest` names. After verifying the lab was idle, those clones were moved
  intact into the archive and the runner was retried as
  `pair-20261201T191738`, **FAIL** (gameplay FAIL, shutdown KNOWN), with the
  same packaged ASI. The retry recorded 17 PASS, one FAIL, two KNOWN and two
  SKIP checks.
- **Join and menu evidence:** host and guest reached gameplay, joined,
  rendered each other's avatars and matched story signatures. The menu
  screenshot visibly showed the CO-OP page, `JOIN GAME`, `HOST LAN GAME`,
  `PLAYER SETTINGS`, `BACK`, and `Steam unavailable - LAN only`. The
  automated OCR check failed to recognize the full rows and status, so the
  scenario remains FAIL; visual inspection is not a scripted PASS.
- **Cleanup and saves:** both games returned to the title, displayed the
  native quit confirmation and stopped; those cleanup checks passed. Both
  then recorded the known `IPC:CSteamEngin` SIGSEGV. The guest's own saves
  and isolated base-copy saves were unchanged. Both clones were retained,
  moved intact to unique archive names, and the lab preflight was IDLE.
  This run did not show the `FIGHT OR FLIGHT` Continue prompt, so it
  exercises the normal title cleanup path but not the prompt-specific key
  handling.
- **Archive:** `~/TheysGone-lab/archive/pair-20261201T191738/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-pair-{host,guest}-20261201T191738/`.

### Standard co-op rerun after intermittent host fault (2026-12-01, one PC, two games, LAN)

- **Run:** `coop-20261201T193031`, **PASS** (gameplay PASS, shutdown
  KNOWN), using the normal packaged ASI SHA-256
  `e3938dcc45ea4f380974c995c1d0fad86023a30b1f92e02dd72c352d95dd79b3`.
  All 57 gameplay checks passed. Both flashlight directions and off states,
  time and weather sync, eight enemy replicas and one actual 12-point enemy
  hit passed. Both stayed connected and alive at 101, 400 and 800 m.
- **Checkpoint, reconnect and story:** the guest reloaded its checkpoint and
  respawned; unlike `coop-20261201T185857`, this run kept the session and both
  avatars, matched story signatures, and completed guest-to-host and
  host-to-guest teleports. The host's separate access violation is therefore
  intermittent in this paired setup; this pass does not establish its cause
  or a fix.
- **Cleanup and saves:** both native title-menu quit checks passed. The
  guest's own saves and isolated base-copy saves were unchanged. Both games
  recorded the known `IPC:CSteamEngin` SIGSEGV, and both clones were
  retained; preflight was IDLE afterward. The command log contains no `E`
  input, so this run exercised normal menu cleanup, not the
  `FIGHT OR FLIGHT` Continue-tip branch.
- **Archive:** `~/TheysGone-lab/archive/coop-20261201T193031/`;
  retained clones:
  `~/TheysGone-lab/archive/retained-coop-{host,guest}-20261201T193031/`.

### Distinct Steam users in the one-PC lab (2026-12-03, one PC, two games)

- **Setup:** the desktop Steam client was switched to the PC's second
  account; the sandboxed client (`--steam-home`) stayed on the first. The
  previous desktop `registry.vdf` and `loginusers.vdf` are backed up on the
  lab PC under `~/TheysGone-lab/steam-account-backup-20261203T181642/`.
- **First run:** `native-readiness-20261203T181920`, **FAIL**. The host
  reported the desktop account; the guest reported no Steam user. Host quit
  failed with "session did not end" because drop-in hosting reopens an
  empty INVITE ONLY lobby right after `leave-session`. The runner now treats
  an empty Steam host lobby with no partner as solo play; a unit test covers
  both that case and a session with a partner.
- **Observed cause:** a sandboxed probe game, with the desktop client
  running, reported the desktop account. `ss` showed the game connected to
  `127.0.0.1:57343`, which the desktop client was listening on. The sandbox
  shared the host network namespace, so the sandboxed client could not bind
  that port. Private `/dev/shm`, IPC and `/tmp` did not separate the clients.
- **Second blocker:** with the desktop client stopped, the sandboxed client
  registered the game but SteamStub showed "Application load error
  6:0000065432". That client had no app manifest or library entry for Days
  Gone. Adding a reflink copy of the game, the manifest and a library entry
  fixed it; the probe then reported the sandboxed account.
- **Fix:** `lab.sh start --steam-home` now runs the sandbox under `pasta`
  in its own network namespace (address 10.89.0.2/24, no port forwarding in
  either direction), maps the real user back with `bwrap --unshare-user`,
  and reaches the sandboxed display through its X socket file. The first
  sandboxed start registers the game with that client. With the desktop
  client running, a probe then reported the sandboxed account and accepted
  input through the new display path.
- **Rerun:** `native-readiness-20261203T185816`, **PASS** (gameplay PASS,
  shutdown UNVERIFIED: no exit supervisor). Both games reached gameplay,
  opened and closed protected debug sessions and reported distinct
  initialized Steam users. The guest's own saves and the base copy were
  unchanged, and both games quit through their native menus. Clones were
  retained and archived as
  `~/TheysGone-lab/archive/retained-native-readiness-{host,guest}-20261203T185816/`.
- **Not established:** Steam transport, lobbies, invites or native
  replication between the two accounts. This is still one PC, not two-PC
  evidence.
- **Correction (same day):** the sandboxed client in this run was offline.
  Its `connection_log.txt` shows "GetCMListForConnect -- web API call
  failed" and repeated "Logged Off" reconnects: Steam resolves names from
  `resolv.conf`, whose host stub `127.0.0.53` is unreachable in the pasta
  namespace. The guest game still reported its cached user, so this run
  established distinct users but not an online second account. See the next
  entry for the fix.

### Steam lobby co-op between two accounts on one PC (2026-12-03, one PC, two games, Steam)

- **Change:** debug commands `host-steam [private|friends|public]` and
  `join-steam <lobbyId>`, Steam fields (user, lobby, partner, members,
  owner, visibility) in the snapshot, and a `steam-pair` scenario. The host
  plays under the desktop account and opens a public lobby; the title-screen
  guest, under the sandboxed account, joins it by ID. The run then checks
  flashlights both ways, time, weather, a debug enemy pack, leaving to the
  guest's own save, and a hot-rejoin of the same lobby.
- **Run 1:** `steam-pair-20261203T192103`, **FAIL**. The public lobby
  opened; the guest's `JoinLobby` returned `EChatRoomEnterResponse` 5. The
  sandboxed client was offline (previous entry's correction). A DNS probe
  inside the namespace timed out against `127.0.0.53` and answered through
  pasta's `--dns-forward`. `lab.sh` now forwards DNS to `10.89.0.1` and
  bind-mounts a sandbox `resolv.conf` naming it; the host's own
  `resolv.conf` is untouched.
- **Run 2:** `steam-pair-20261203T194335`, **FAIL**. The guest joined the
  lobby, connected over SteamNetworkingMessages and installed the host's save
  (11 files) over Steam. About 6 s into loading it the guest died:
  `fault: exception 0xc0000005 at DaysGone.exe+0x1e00206 (read
  0x40000000b)`, stack starting at `d3d11.dll+0x1bb00b`; gamescope then
  segfaulted after its child exited. This signature appears in no archived
  lab log. The guest's Windows exit code was `0xffff7001`. The runner now
  stops waiting for a join when the game exits or reports a join failure,
  and prints the last fault line.
- **Run 3:** `steam-pair-20261203T200537`, **PASS** (gameplay PASS,
  shutdown KNOWN: both games recorded the known `IPC:CSteamEngin` SIGSEGV
  after exit code 0). Both games were in the Steam session; the guest was a
  non-owner member of the host's public lobby and each named the other as
  partner. Avatars, story signature (`0cb9fb73`), flashlights both ways,
  time (18.56) and weather followed; 8 host enemies streamed as 8 guest
  replicas and hit the guest's stand-in for 12. The guest left, returned to
  the title, continued its own unchanged save, and hot-joined the same
  lobby again from its own world with matching story. The host kept its
  public lobby throughout. The guest's own saves and the base copy were
  unchanged.
- **Observed:** Steam lobby join, Steam transport, host-save transfer over
  Steam and the core co-op loop between two accounts work in the one-PC
  lab. **Unknown:** the run 2 guest load fault (1 of 2 loads after the DNS
  fix); whether Steam send failures during save transfer still occur (not
  scored); invites and friends-only lobbies. Both clients share one PC and
  one public IP, so this is not two-PC or real-network evidence.

### Steam drop-in/out, crash recovery and save transfer pacing (2026-12-03, one PC, two games, Steam and LAN)

- **Change:** the lab's transport is a run setting. `steam-dropinout`,
  `steam-catchup`, `steam-midjoin` and `steam-coop` run the LAN scenarios
  through the host's public Steam lobby. `lab.sh crash <name>` SIGKILLs one
  clone's own game. `dropinout` now crashes the guest, then the host, and
  checks that each side recovers.
- **Steam variants:** `steam-dropinout-20261203T204848` (83 checks),
  `steam-coop-20261203T210829` (67), `steam-catchup-20261203T211856` and
  `steam-midjoin-20261203T212943`: all **PASS** (gameplay PASS, shutdown
  KNOWN, the `IPC:CSteamEngin` SIGSEGV at quit). Guest saves and the base
  copy were unchanged in every run.
- **Guest crash:** the host noticed within the 5 s peer timeout, kept
  playing, removed the avatar, and its lobby dropped to one member. The guest
  restarted, its own save's Continue row was intact, and it rejoined with
  matching story.
- **Host crash:** the guest's host-loss timer returned it to the title and
  then to its own save. The restarted host's story hash matched the
  pre-crash value. It opened a new lobby and the guest hot-joined it.
- **LAN regression:** `dropinout-20261203T214013`, **FAIL** (guest never
  reached gameplay: "Couldn't reach the host"). Since the sandboxed second
  Steam account (`3a91a42`), sandboxed guests live in a pasta network
  namespace, where `127.0.0.1` is their own loopback. `lab.sh` now forwards
  the clone's own UDP port. Sandboxed guests join, and auto-LAN guests peer,
  through the pasta gateway `10.89.0.1`; pasta keeps the source port. Rerun
  `dropinout-20261203T220645`: **PASS** (gameplay PASS, shutdown KNOWN),
  including both crash recoveries.
- **Steam send failures:** host logs held 1.5k–8k `steam: send failed
  (result 25)` lines per run. Result 25 is `k_EResultLimitExceeded`:
  SteamNetworkingMessages rejected unreliable messages because its send
  queue was full, which also drops gameplay packets. The cause was the
  guest's save pulls: 24 × 1 KB chunks per tick, re-requested every 0.5 s,
  with no limit on outstanding requests.
  - A fixed 96-chunk window still failed 1755 sends in
    `steam-dropinout-20261203T222324`. They all came in the hot-join after
    the host crash, where the guest pulled the save from gameplay while the
    host streamed about 90 kB/s of pose to it.
  - The window is now adaptive: it starts at 32 chunks, halves (to at least
    8) when pulls go unanswered, and grows by one chunk per window of
    arrivals (at most 128). Steam send failures are logged once per streak.
  - `steam-dropinout-20261203T231416`: **PASS** (gameplay PASS, shutdown
    KNOWN; 79 of 83 checks PASS, the rest shutdown SKIP/KNOWN). No failed
    sends in either game's four sessions. All four 7.7 MB transfers took
    51–53 s, about the same as before; the window settled at 63–67 chunks.
- **Lab logs:** the plugin truncates `TheysGone.log` at startup, so
  crash-and-recover runs had kept only each game's last session. The lab
  now copies a game's earlier log to `<name>-run<N>.log` before restarting
  it.
- **Steam lobby loss:** `steam-dropinout-20261203T225129`, **FAIL**. The
  host's desktop Steam client left its public lobby about 48 s after
  creating it ("no longer in lobby"), then refused or failed every new
  `CreateLobby` (`io failure` 234 and 1). Its connection log shows no
  disconnect. The guest joined the stale lobby ID, which still listed the
  host, and correctly gave up after 20 s with "Couldn't reach the host". The
  next run passed with no change. Recorded as a Steam-side transient. The
  host keeps retrying lobby creation every 30 s, but the session was lost.
- **Observed:** drop-in/out, guest and host crash recovery, catch-up and
  mid-join over Steam between two accounts, and save transfer without send
  queue overflow. **Derived:** the 145 kB/s transfer rate is bounded by the
  pull rate and round trip, not by Steam failures. **Unknown:** behavior on
  a real network or two PCs, and the cause of the Steam lobby loss.

### Crash baseline and native Steam join (2026-12-04, one PC, two games, Steam)

- **Crash baseline (no code change):** across the lab archive, the host
  access violation at `DaysGone.exe+0x2b954fe` (read `0x1c0`) appears in 2
  of 40 logs with heavy guest replicas and in 0 of 3 fresh runs. The startup
  black-screen hang appears in 4 of 455 logs, none since 2026-12-01. Both
  stay recorded as known intermittents.
- **Scenario:** `native-join` starts both clones, has the host listen on its
  `SteamNetDriver`, connects the sandboxed guest account to it, possesses a
  spawned pawn for the guest, takes it over on the guest, walks, spawns a
  swarmer next to the guest on the host, checks the guest proxy's movement
  and death state, holds the session for 10 minutes with a probe each minute, then
  returns the local player, disconnects and checks both games and saves.
- **Run 1** `native-join-20261204T000823`, **FAIL**: the guest never
  started. Its pasta forward of `127.0.0.1/27777` collided with the host's
  port; the guest config now sets its own `Port`.
- **Run 2** `native-join-20261204T002325`, **FAIL** on checks only: join,
  takeover, walk, enemy spawn and death and the 10-minute hold passed. The
  revert check read the generic debug reply instead of the log line, and
  `profile.sav` changed on both games (a timestamp at bytes 170–175 and
  per-player counters near 8200). Story slots and the base copy were
  unchanged. The scenario now reads the revert from the log and allows
  `profile.sav` changes, printing them.
- **Run 3** `native-join-20261204T004356`, **FAIL**: every gameplay check
  and the guest's title return passed, but the host kept
  `ClientConnections=1` for over 2 minutes. `GoToMainMenu` keeps the world
  and never calls `LoadMap`, so the guest's `SteamNetDriver` survived at
  its title. Added the research command `net-disconnect`, which runs the
  engine's `disconnect` command on a native client.
- **Run 4** `native-join-20261204T010948`, **FAIL**: the guest's copy of the
  enemy moved 1.4 m (0.2 m from the host's copy) and died. After
  `net-disconnect` the host dropped the connection and kept playing, but:
  - The guest faulted 1 s later at `DaysGone.exe+0x27cc11f` (write
    `0x5d8`). `disconnect` travels to `?closed`, which calls `LoadMap` of the
    current map without a pending game. During the old world's purge a
    BendGame `BeginDestroy` path (`exe+0x27cc0d0`) walks
    `UWorld::PlayerControllerList` (`world+0x560`) and writes through each
    `TWeakObjectPtr::Get()` without a null check. Stock `LoadMap` destroys
    only the local player's controller, so the replicated controller left
    in the list resolves to null.
  - The host faulted at its own `main-menu` 7 s later at
    `DaysGone.exe+0x4544e0` (read `0x35d8`) from `exe+0x585e83`. That
    function reads an object's `+0x3d8` field, IsA-checks it against a
    BendGame class and calls a getter on the result even when the check
    fails. Derived, not verified: the field is the orphaned guest pawn's
    `Controller`, which the engine left behind when it destroyed the
    connection's controller.
  - Fixes (research code): the `LoadMap` passthrough without a pending game
    drops every `PlayerControllerList` entry except the local player's
    controller, and the host destroys each `net-possess` pawn once its
    controller is gone.
- **Run 5** `native-join-20261204T014843`, **FAIL**: join, takeover, walk
  (8.5 m), enemy received (15 to 16 proxies) and killed (tearOff), the
  10-minute hold, revert and the host dropping the connection passed. The
  enemy-move check failed at 0.9 m against a 1 m threshold; the guest's copy
  was 0.6 m from the host's. Neither `0x27cc11f` nor `0x4544e0` recurred,
  but:
  - The guest faulted 2 s after `net-disconnect` at
    `DaysGone.exe+0x2c5763c` (read `0x378`), in the game-mode setup function
    `exe+0x2c573c0` that stock `LoadMap` (`exe+0x2c013a0`) calls when it
    reloads the map for `?closed`. Days Gone never reloads a map through
    stock `LoadMap`.
  - The host faulted in the pawn reaper's `K2_DestroyActor` at
    `DaysGone.exe+0x1abfd5d`, called from the IsA check at `exe+0x585e6f`.
    Blueprint frames sit between the two: the pawn's own teardown script
    reaches the native function that follows the stale controller pointer.
  - Fixes (research code): `net-disconnect` arms a 10-second window in
    which the `LoadMap` passthrough keeps the current world instead of
    reloading it, and ProcessEvent skips every script event on the reaped
    pawn and its components while it is destroyed. The enemy-move check now
    needs 0.5 m of movement and a guest copy within 2 m of the host's.
- **Run 6** `native-join-20261204T022441`, **FAIL** on teardown only: every
  gameplay check passed (walk 8.6 m with copies 0.0 m apart, enemy moved
  1.0 m and stayed 1.0 m from the host's copy, enemy death, 10-minute hold,
  2.7 m walk after it), and neither game faulted; both quit through their
  menus. After `net-disconnect` the guest kept its `SteamNetDriver` and
  server connection, so the host never dropped the guest. Stock `Browse`
  does not shut the driver down for `?closed`; `LoadMap` does it first,
  through `UEngine::ShutdownWorldNetDriver` (`exe+0x2c0d870`, called at
  `exe+0x2c017bb`), which the skip had bypassed. The skip path now calls it
  before keeping the world.
- **Run 7** `native-join-20261204T024811`, **FAIL** before the test: the
  host stopped at its startup black screen (log ends after the XInput
  line), the known startup hang. Killed and rerun unchanged.
- **Run 8** `native-join-20261204T025901`, **FAIL** on teardown: every
  gameplay check passed again (walk 8.5 m and 6.6 m after 10 minutes,
  copies 0.0 m apart; enemy moved 0.9 m, 1.4 m from the host's copy, and
  died). `net-disconnect` now shut the guest's driver down
  (`SteamNetDriver_0 -> null`), the host dropped the connection and the
  guest stayed in its world and reached its title. The guest's probe still
  counted a server connection, presumably the driver object waiting for
  garbage collection. 20 s after the guest left, the host faulted again at
  `DaysGone.exe+0x1abfd5d` under `exe+0x585dd0`, with no reaper line
  logged before it, so the pawn still had a live controller. Disassembly
  of `exe+0x585dd0`: it reads a cached player controller at `this+0xcf0`,
  IsA-checks that controller's `+0x3d8` (taken to be its camera manager)
  and copies a 0x40-byte view from it. The timing fits garbage collection
  freeing the guest's controller under an object that still caches it.
  The `TheysGone.asi` frames in that stack are stack-scan noise
  (pthread helpers and an address past `.text`). The reaper now destroys
  the pawn as soon as its controller loses its `NetConnection` and logs
  every live object caching that controller at `+0xcf0`.
- **Run 9** `native-join-20261204T032427`, **FAIL** on teardown: gameplay
  passed again (enemy moved 0.6 m, 0.5 m from the host's copy; 6.9 m walk
  after 10 minutes). The host faulted 18 s after the guest left at
  `DaysGone.exe+0x587491` (read −1), in the same class's code:
  `[[this+0xcf0]+0x350]+0x168`, the cached controller's `Pawn` and then
  its `RootComponent`, through a freed controller. The reaper again logged
  nothing; it silently drops a pawn that is no longer live, so the engine
  most likely destroyed the guest pawn with its controller and the stale
  holder is another object. The reaper now records the controller at
  possess time and logs the pawn, controller, connection and every
  `+0xcf0` holder whenever the session ends.
- **Run 10** `native-join-20261204T034657`, **FAIL** on teardown (same
  fault as run 8). The new log settled the question: 1 s after the guest
  left, the guest's pawn, controller and connection were all gone, so the
  engine destroys both itself. The only live object still caching the
  departed controller at `+0xcf0` was
  `AmbientSpawnGenerator_C_1`, the ambient enemy spawner the game creates
  for each player; it keeps ticking and faults once garbage collection
  frees the controller about 20 s later. The reaper now destroys that
  generator as soon as the session ends. The scenario's guest check now
  asks whether the game world still has a net driver; the detached
  `SteamNetDriver` object stays listed until garbage collection.
- **Run 11** `native-join-20261204T040927`, **FAIL** on the host's quit
  only. Every gameplay check passed (walk 8.6 m and 8.3 m after 10
  minutes, copies 0.0 m apart; enemy moved 2.2 m, 0.6 m from the host's
  copy, and died). After `net-disconnect` the guest's world had no net
  driver, the host dropped the connection, the reaper logged the session's
  end and destroyed `AmbientSpawnGenerator_C_1`, and the host remained
  running for 82 s without the old fault. The guest reached its title and quit
  through its menu (exit code 0). At its own `main-menu` the host then faulted
  at `DaysGone.exe+0x294eaeb`, a virtual call from `UWorld::Tick`
  (`exe+0x294e240`) through the global at `exe+0x4d4b028`, whose object had
  been freed. That global's only writer is `ABendPlayerController`'s init
  (`exe+0x783c20`), which stores the controller's `+0xab0` actor there, so
  the joined player's controller had replaced the host's own; run 6, whose
  guest controller was never destroyed, reached the menu cleanly. The
  research tick now restores the global to the local player's controller
  once a second.
- **Run 12** `native-join-20261204T043521`, **FAIL** on one check: the
  guest's copy of the new enemy moved 0.0 m, but the host's own log showed
  its enemy standing still too (`moved=0.0`), and the copy sat 0.0 m from
  the host's. Everything else passed, including the teardown: the
  singleton pin fired on the host at join (the guest's controller had
  replaced it with the guest's `AmbientSpawnGenerator_C_1`, so the global
  is the world's current ambient spawner) and on the guest at takeover and
  hand-back. The reaper destroyed the departed generator, neither game
  logged a fault, and both quit through their menus with exit code 0. The
  lab reports clean shutdown as SKIP at best under Wine, as in every
  scenario; the `coop` scenario's host hit the known shutdown crash
  instead. The scenario now moves the enemy with the new host command
  `move-owned-enemy` (a 4 m teleport) and needs the guest's copy to move
  at least 3 m.
- **Runs 13 and 14** `native-join-20261204T045802` and
  `native-join-20261204T051743`, **PASS** both (gameplay PASS, shutdown
  KNOWN), unchanged code between them. Walks of 8.5 m after the takeover
  and 5.0 m and 4.0 m after the 10-minute hold, copies 0.0 m apart; the
  guest gained a new enemy proxy (15 to 16 proxies), which moved 4.0 m
  after the host's 4 m teleport and ended 0.0 m from the host enemy; a
  proxy death state was observed (health −400, tear-off). Proximity does not
  prove their identity. **Appearance correction:** in both archived
  `enemy moved` probes, the host swarmer had a skeletal mesh and animation
  instance, while the nearby guest proxy had `SkeletalMesh=null` and
  `AnimInstance=null`; the test did not demonstrate a visible enemy.
  The host dropped the connection and its pawn remained alive, the guest's
  world lost its net driver and reached its title; both clone save checks
  before exit (apart from the allowed `profile.sav`) and the final base-copy
  check were unchanged, and both quit through their menus. The host's
  OS crash record in both is the known lab Steam-thread SIGSEGV
  (`IPC:CSteamEngin`, exit code 0) seen in the regular scenarios.
- **Save-protection correction:** the guest log shows that its initial debug
  session ended immediately after `net-takeover` changed the active pawn,
  restoring the earlier saving state. Its saving block and god mode did not
  remain active for the joined session. The unchanged pre-exit story-slot
  hashes are observations, not proof that saving was continuously blocked.
  The updated scenario restarts and verifies the debug saving block for the
  taken-over pawn and retains the original hash baselines for a post-exit
  check; the first attempt failed before rearming (below).
- **Verdict for roadmap item 3 (one PC):** the two scripted `native-join`
  runs passed their gameplay checks: the guest joined via `SteamNetDriver`,
  walked intermittently during a 10-minute hold, observed movement on a
  new proxy near a debug-spawned enemy and a proxy death state, and
  disconnected before both menu quits. The nearby proxy lacked a skeletal
  mesh and animation, and proximity did not prove its identity. Host shutdown
  matched the known lab crash; guest clean shutdown was unverified.
  **Correction:** those checks did not exercise the question's enemy fight
  or demonstrate continuous walking, so they do not fully answer the spike.
  **Unknown:** natural AI combat against the guest, guest damage,
  interaction, missions, UI, streaming over distance, more than one guest
  and two PCs. This is research code driven by debug commands
  (`net-listen`, `net-connect`, `net-possess`, `net-takeover`,
  `net-disconnect`), with a debug-spawned enemy moved by teleport.

### Guarded native combat, first attempt (2026-12-04, one PC, two games, Steam)

- **Build:** `ac3266f` plus uncommitted lab and research diagnostics; game
  build 19221447.
- **Setup and steps:** two disposable lab clones with distinct Steam users;
  both loaded their own saves, opened debug sessions and enabled protection.
  The guest joined the host's native listener and took over its joined pawn.
  The test retained both original save-hash baselines, allowing only profile
  changes.
- **Result:** **FAIL**, `native-combat-20261204T093148`. The guest's original
  debug session ended at takeover as expected, but the new `begin` failed
  with `Debug sessions require a living, settled gameplay pawn on foot`.
  The test stopped before spawning an enemy or testing combat.
- **Observed:** the guest changed local pawn at 09:38:21.788 and rejected
  `begin` at 09:38:24.849, about 3.1 seconds later. It returned control to
  its own controller, and both games quit through their menus. Story-slot
  hashes matched both baselines after exit; allowed profile changes were
  reported. The base-copy saves were unchanged. The host matched the known
  Steam-thread shutdown SIGSEGV; the guest's clean native exit remained
  unverified.
- **Derived:** `DebugBegin` requires five seconds of pawn settling. The
  attempt was within that nominal window, although the combined error also
  covers other prerequisites. The scenario now waits for an explicit
  settled status before rearming; that change requires a new live run.
  Early native cleanup now attempts a verified disconnect and retains both
  running clones if it cannot establish that shutdown is safe.
- **Unknown:** whether protection can be rearmed after settling, whether the
  guest is continuously protected during takeover, and all combat and
  presentation outcomes. This was not a two-PC test.
- **Cleanup:** stopped clones were retained intact in the lab archive; the
  lab preflight reported idle. No player install or saves were touched.

### Guarded native combat, second attempt (2026-12-04, one PC, two games, Steam)

- **Build:** `ac3266f` plus uncommitted lab and research diagnostics; game
  build 19221447. ASI SHA-256
  `9cc36351bd1b75d370c42f3c2cb3ec5326eaabf2b428278f16bcdbe4d0e3e35d`.
- **Setup and steps:** fresh disposable clones under two Steam users.
  After native join and takeover, the runner waited for the joined pawn
  to settle, started a new debug session, checked saving on both games,
  walked the guest and requested one swarmer from the ambient generator.
- **Result:** **INCOMPLETE**, `native-combat-20261204T094326`. The debug
  status reported `active=1 currentPawn=true savingBlocked=true` on both
  games before the spawn request. The guest walked 8.6 m and the host's copy
  ended 0.0 m away. The generator returned `true`, but no newly active AI
  was identified in the 75-second sample; targeting, hits and appearance
  were not tested.
- **Observed:** the host's baseline contained 23 swarmer actors, including
  15 hidden, alive authority pawns with controllers. Across all 22 sampled
  probes, none of the parsed actors changed name, hidden state, position,
  controller or target relative to the baseline. This does not rule out an
  activation between samples. No combat screenshot was taken because the
  runner returned early. The guest's world released its driver, the host
  dropped the connection and its pawn remained alive for 30 seconds, and
  both reached menu quits.
  Story-slot hashes matched both baselines after exit; profiles changed as
  allowed and the base-copy saves were unchanged. Host shutdown matched
  the known Steam-thread SIGSEGV; guest clean native exit remained
  unverified.
- **Derived:** the original detector counted hidden pool members as active,
  which could miss a later activation of an existing pawn. It has been
  changed to require a non-hidden, alive authority pawn with a controller;
  that classification did not hide any observed activation in this run.
  The next run requests 10 swarmers, a count that previously activated
  two in a separate solo experiment, and captures screenshots even when no
  AI is found. Neither change guarantees a spawn.
- **Unknown:** AI behavior, hits, guest rendering, continuous saving
  protection through takeover, and two-PC behavior. `true` from the spawn
  request is not proof of a spawned or visible enemy.
- **Cleanup:** stopped clones were retained intact; the lab preflight
  reported idle. No player install or saves were touched.

### Guarded native combat, third attempt (2026-12-04, one PC, two games, Steam)

- **Build:** `ac3266f` plus uncommitted lab and research diagnostics; game
  build 19221447. ASI SHA-256
  `9cc36351bd1b75d370c42f3c2cb3ec5326eaabf2b428278f16bcdbe4d0e3e35d`.
- **Setup and steps:** fresh disposable clones under two Steam users. The
  guest joined the host's native listener, took over its pawn, rearmed the
  debug save block after settling and walked. The host requested ten pooled
  swarmers and the runner sampled AI state for 75 seconds.
- **Result:** **INCOMPLETE**, `native-combat-20261204T095813`. Both games
  reported `active=1 currentPawn=true savingBlocked=true` before spawning.
  The guest walked 8.6 m and the host's copy ended 0.0 m away. The generator
  returned `true`, but no active AI was observed, so targeting, damage,
  enemy appearance and combat remained untested.
- **Observed:** the baseline contained 24 parsed swarmer actors and none met
  the active detector. Across 22 sampled probes, their names, roles, hidden
  and alive states, controllers, targets, positions and health did not
  change; an activation between samples remains possible. The guest capture
  showed the game world without a visible enemy. The host capture instead
  showed a loading tip; the runner counted only capture success and did not
  score that image as gameplay. Host debug probes continued to answer, and a
  later snapshot after disconnect reported a live pawn. Neither proves what
  the host was seeing during the sample.
- **Derived:** increasing the request did not advance the combat question.
  Stop repeating the same ambient request after these two consecutive runs
  without an observed active AI. The scenario now detects a recognized
  loading tip as a visual failure and otherwise leaves gameplay visibility
  unverified; replaying the archived host image through its OCR detected the
  tip. The presentation control below exercised the screenshot scoring.
  The stricter uncertain-join cleanup has unit tests, but its failure path
  has not been exercised live.
- **Unknown:** whether the host loading image was a persistent game screen
  or a capture artifact, whether it affected spawning, AI combat, continuous
  save protection through takeover and two-PC behavior. A solo/listener/join
  comparison with screenshots and pool probes is the next distinct question.
- **Cleanup:** the guest returned its controller, both native connections
  closed and both games quit through their menus. Story-slot hashes matched
  both baselines after exit; profiles changed as allowed and the base-copy
  saves were unchanged. Host shutdown matched the known lab Steam-thread
  SIGSEGV; guest clean native exit remained unverified. Both stopped clones
  were moved intact into the run archive under the lab deployment lock, and
  the lab preflight reported idle.

### Native presentation stage control (2026-12-04, one PC, two games, Steam)

- **Question:** does the host capture show a loading tip before a second
  game starts, only after opening a listener, or only after the guest joins?
  Do passive swarmer-pool observations change at those stages?
- **Method:** the `native-presentation` scenario captures two screenshots
  five seconds apart, a host snapshot and a host network/pool probe while
  the host is solo, both games are solo, the listener is open, the guest has
  joined and after guest takeover. It requests no enemies. A recognized
  loading tip fails that visual check; absence of one is not proof of
  gameplay visibility and remains SKIP. The normal protected native
  disconnect, post-exit save checks and clone-retention rules apply.
- **Build and result:** `ac3266f` plus uncommitted lab and research
  diagnostics, game build 19221447, ASI SHA-256
  `9cc36351bd1b75d370c42f3c2cb3ec5326eaabf2b428278f16bcdbe4d0e3e35d`.
  `native-presentation-20261204T101830` **FAIL** (gameplay FAIL, shutdown
  KNOWN) because the scorer recognized loading tips after joining and
  takeover. This is a one-PC control, not a two-PC test.
- **Observed:** manual inspection showed the host's game world in all six
  pre-join images: solo, both-solo and listener. Both host and guest images
  after joining showed loading screens. Both host images after takeover
  still showed loading screens, while both guest images showed its game
  world. The host loading images were captured roughly 10 to 45 seconds after
  the join intercept; they are samples, not continuous video. OCR missed
  the second joined images because their next-tip prompt was absent; the
  scorer left those visual checks SKIP. The two games used distinct
  Gamescope sockets. The host snapshot nevertheless reported a live pawn,
  `black=false` and save `loading=false` at every stage; those fields do not
  prove the viewport was showing gameplay. The host's pre-join probes each
  parsed 23 swarmers, and the post-join probes parsed 38; none met the
  active-AI detector at any sampled stage. No spawn was requested.
- **Also observed:** after takeover both games reported their current pawn's
  debug save block, and the guest walked 8.5 m with the host's copy ending
  0.0 m away. The guest returned control, its world released the driver and
  the host listener dropped the connection. The host pawn remained alive
  for 30 seconds; that check did not establish visible gameplay.
- **Derived:** the loading images appeared only after native joining in
  this control, not merely from starting the second game or listener.
  This association does not establish whether the host game or its
  compositor produced the image, nor whether it caused the earlier spawn
  failures. The OCR prompt check catches some, not all, loading screens;
  screenshots still require inspection. A next control should capture
  per-instance focus and UI ownership alongside a host input/movement probe.
- **Unknown:** host gameplay visibility and input during the loading images,
  their cause, the effect on enemy spawning, continuous save protection
  through takeover, and two-PC behavior.
- **Cleanup:** both games exited through their menus. Post-exit story-slot
  hashes matched both baselines; only allowed profiles changed and base-copy
  saves were unchanged. Host shutdown matched the known lab Steam-thread
  SIGSEGV; guest clean native exit remained unverified. Both stopped clones
  were moved intact into the run archive under the deployment lock; the lab
  preflight reported idle.

### Native host input and focus control (2026-12-04, one PC, two games, Steam)

- **Question and method:** is the host's loading image associated with its
  own game UI or a different focused window, and does host input move the
  same local pawn before and after the guest joins? The presentation
  scenario used the earlier stages, added per-instance Xwayland/Gamescope
  focus and in-viewport widget probes, and held W for four seconds on the
  protected host at the listener and takeover stages. No enemy was spawned.
- **Build and result:** `1053f02` plus uncommitted lab diagnostics, game
  build 19221447, ASI SHA-256
  `9cc36351bd1b75d370c42f3c2cb3ec5326eaabf2b428278f16bcdbe4d0e3e35d`.
  `native-presentation-20261204T104201` **FAIL** (gameplay FAIL, shutdown
  KNOWN), not a two-PC test.
- **Observed presentation:** manual inspection showed the host world in all
  six pre-join images and in the image after listener-stage input. Both
  host and guest joined images showed loading screens. Both host takeover
  images and its post-input image showed loading screens; both guest
  takeover images showed gameplay. These are samples, not continuous video.
  At the joined and takeover probes, the host's `UI_LoadingScreenWidget_C`
  owned in-viewport images including a spinner flagged visible; the listener
  probe did not list that widget. The guest's joined probe also listed it,
  but its takeover probe did not. The widget and image flags do not
  independently prove what was drawn.
- **Observed focus and movement:** at all sampled host stages,
  `GAMESCOPE_FOCUSED_WINDOW`, `_NET_ACTIVE_WINDOW` and X input focus
  identified the same Days Gone window, whose reported PID matched the
  host game process. The guest had its own focused Days Gone window.
  `GAMESCOPE_FOCUSED_APP` was absent, so the then-current scorer marked
  compositor focus SKIP even though the window evidence was archived; the
  scorer now also accepts the observed window property. The host's same
  locally controlled pawn moved 14.8 m under W before joining and 0.0 m
  after takeover. The pre-join post-input image shows vegetation and rocks
  ahead, so obstruction remains a plausible reason for no movement; the
  result does not prove that input was blocked. The guest moved 8.4 m and
  the host's copy ended 0.0 m away.
- **Derived:** the host loading image coincided with its own in-viewport
  loading widget and its focused game window. This supports a host-game
  loading UI problem rather than merely the wrong focused window, but does
  not identify the function or lifecycle event that created the widget.
  The snapshot's `black=false` and save `loading=false` did not detect it.
  Determine what requests the host loading UI during the join before
  suppressing or removing it.
- **Unknown:** why the host widget appeared or remained, whether the host
  could move in an unobstructed direction, the effect on ambient spawning,
  continuous save protection through takeover, and two-PC behavior.
- **Cleanup:** both games exited through their menus; both matched the known
  lab Steam-thread SIGSEGV at shutdown. Story-slot hashes matched both
  post-exit baselines, only profiles changed as allowed, and base-copy saves
  were unchanged. Both stopped clones were archived intact under the lab
  deployment lock, and the lab preflight reported idle.

### Native loading join trace (2026-12-04, one PC, two games, Steam)

- **Question and method:** which host loading-related events occur during a
  guest join but not with an idle listener? The protected
  `native-loading-trace` control collected separate ProcessEvent summaries,
  captured both displays after joining, and held S on the host after the
  earlier W movement. It did not spawn enemies or take over the guest.
  Summaries aggregate calls by class and function, not in event order, and
  tracing can affect timing.
- **Build and result:** `1053f02` plus uncommitted lab diagnostics, game
  build 19221447, ASI SHA-256
  `676f2e34d5c427053851536cb97dcc2a0b597cf6259b7c5f8c7a94ebd1825e24`.
  `native-loading-trace-20261204T110513` **FAIL** (gameplay FAIL, shutdown
  UNVERIFIED), not a two-PC test.
- **Observed:** the host's idle-listener trace recorded 128 distinct
  class/function entries in 10.2 seconds; the join trace recorded 916 in
  14.8 seconds. Only the join trace included
  `UI_LoadingScreenWidget_C.Construct`, loading-screen audio events, the
  loading level's `cin_main_menu_C.ReceiveBeginPlay`, and the host local
  controller's `ServerUpdateLevelVisibility` with `loading_screen` visible.
  It also recorded `ReceiveBeginPlay` on the remote controller. Both host
  and guest joined screenshots showed loading tips on manual inspection,
  even where OCR returned SKIP rather than recognizing the tip. The host
  moved 15.2 m under W at the listener stage and 0.0 m under S after
  joining; input delivery versus obstruction is still unresolved.
- **Derived and unknown:** the loading widget is constructed during the
  observed join window, but aggregate counts do not show whether it follows
  the controller or level events, what called it, or why it remained.
  Neither the host snapshot nor save-loading flag identified the visible
  loading screen. Capture ordered events and callers before attempting a
  fix; do not infer that hiding the widget is safe. Continuous save
  protection and two-PC behavior remain unverified.
- **Cleanup and later verification:** the native connection closed and both
  guarded save checks passed before debug protection was restored. The
  automated menu quits failed: both games remained on loading screens, so
  the run's post-exit checks were SKIP. Later, with the isolated game
  windows identified and no `LOAD FAILED` dialog visible, normal Alt+F4
  requests exited the guest and host. Post-exit hashes matched both guarded
  baselines and the base copy, with no permitted profile changes either.
  The Windows supervisors recorded zero exits; the host also had the known
  Steam-thread SIGSEGV, while no guest OS crash record was found. A zero
  exit does not prove a clean native shutdown, so guest shutdown remains
  unverified. Final evidence and both stopped clones were archived intact
  under the deployment lock; preflight was idle.

### Ordered native loading caller trace (2026-12-04, one PC, two games, Steam)

- **Question and method:** which calls surround the host loading widget's
  construction during a native guest join? The protected
  `native-loading-trace` control compared an idle listener with a join. It
  logged up to 32 selected loading-related ProcessEvent entries in order
  with native executable caller stacks; the trace is not a complete event
  sequence and can affect timing. No takeover or enemy spawn was attempted.
- **Build and result:** `42ea234` plus uncommitted tracing changes, game
  build 19221447, ASI SHA-256
  `b524455480bd0de8b847eb77543ee8b497ccb6235145742560336af416bc141a`.
  `native-loading-trace-20261204T113330` **FAIL** (gameplay FAIL, shutdown
  UNVERIFIED), not a two-PC test.
- **Observed:** the idle listener recorded 128 distinct class/function
  entries in 10.3 seconds and no selected loading events; the join recorded
  333 in 14.8 seconds. In the host log, the remote controller's BeginPlay
  entry appeared at +4.567 s, the loading level's
  `cin_main_menu_C.ReceiveBeginPlay` at +4.576 s, the loading widget's
  `Construct` at +4.583 s, the local controller's loading-level visibility
  event at +4.584 s, and loading audio events at +4.585 s. The widget and
  level BeginPlay stacks share the same enclosing native frames. Both
  joined screenshots from each game showed loading tips on manual
  inspection, including the second pair that OCR marked SKIP. The host
  moved 15.1 m under W at the listener stage and 0.0 m under S after
  joining; input versus obstruction remains unresolved.
- **Derived:** the recorded native stack enters `exe+0x59a1c0` via its
  `exe+0x59a5f0` return address, then `exe+0x59bc00` and
  `exe+0x5bec90`, before activating the loading level. On this build,
  the class-registration code names `ABendAmbientGenerator` and its
  constructor installs a vtable whose `+0x460` slot points to
  `exe+0x59a1c0`. The reflected `BendGameplayStatics.ShowLoadingScreen`
  thunk also calls `exe+0x5bec90`; the observed caller requests its enabled
  state. The widget was constructed within the loading level's BeginPlay
  call chain, not merely alongside it.
- **Unknown:** the stack does not identify which ambient-generator instance
  made the request, why it ran, or why the loading state persisted. The
  remote controller appeared first, but timing alone does not prove it
  caused the request. Identify the generator and its controller before
  changing the loading screen or its initialization. Continuous save
  protection through takeover and two-PC behavior remain unverified.
- **Cleanup and later verification:** the native connection closed and both
  guarded save checks passed before debug protection was restored. Both
  automated menu quits failed and the scenario retained the games. After
  identifying each isolated window and confirming no visible `LOAD FAILED`
  dialog, normal window-close requests stopped both games. All 37 host,
  48 guest and 26 base-copy baseline files matched after exit, with no
  profile changes. The host had the known Steam-thread SIGSEGV; the guest
  had no OS crash record. Both Windows supervisors reported zero exits,
  which does not establish a clean guest shutdown. The stopped clones and
  final evidence were archived intact under the deployment lock; lab
  preflight was idle.

### Ambient generator loading attribution (2026-12-04, one PC, two games, Steam)

- **Question and method:** which generator and controller surround the host's
  loading-widget construction during a native join? The protected
  `native-loading-trace` control compared an idle listener with a join. An
  opt-in, verified vtable hook forwarded the ambient generator's Tick and
  associated selected ProcessEvent entries with the generator, its controller
  and that controller's network connection. The hook was removed after each
  trace. Tracing can affect timing; no takeover or enemy spawn was attempted.
- **Build and result:** `e158673` plus uncommitted attribution changes, game
  build 19221447, ASI SHA-256
  `b70462f90750bede453266ae0da9e8a964540d6bfdba3c3aeb493374f8b5ff19`.
  `native-loading-trace-20261204T120256` **FAIL** (gameplay FAIL, shutdown
  UNVERIFIED). This is one-PC evidence, not a two-PC test.
- **Observed:** the listener trace covered 10.7 seconds and 122 distinct
  class/function entries; the join trace covered 16.8 seconds and 244 entries.
  The hook was installed on the host's `AmbientSpawnGenerator_C_0` vtable and
  removed after both traces. At +4.427 s the remote controller began play.
  At +4.437 s the loading level began play and at +4.443 s the host loading
  widget was constructed while `AmbientSpawnGenerator_C_1` was ticking. That
  generator's `+0xcf0` controller was `BendDefaultPlayerController_C_1`,
  whose `NetConnection` was the live `SteamNetConnection_0`. The local
  controller's loading-level visibility event and loading audio followed
  within 3 ms, in the same generator Tick. The host showed gameplay before
  joining; both joined screenshots on each game showed loading tips on
  inspection. The host moved 15.1 m under W at the listener stage and 0.0 m
  under S after joining; input versus obstruction remains unresolved.
- **Derived:** the recorded `exe+0x59a5f0` return address follows the Tick
  branch that tests generator byte `+0xe3d`, sets raw state `+0xb38` to 1,
  calls `exe+0x59adf0`, and then sets that byte to 1. State 1 dispatches to
  `exe+0x59bc00`; when its temporary list is nonempty, that function sets the
  state to 2, requests the loading screen and passes the list and
  `exe+0x58e090` completion function to `exe+0x2bbac60`. These offsets and
  control-flow observations are specific to build 19221447.
- **Unknown:** attribution establishes the remote generator's host-side
  request, not why loading persists or whether the guest's loading screen has
  the same cause. The trace did not follow the generator's later state or
  establish that its completion function ran. Observe both before changing
  generator behavior or suppressing loading. Continuous save protection
  through takeover, natural combat and two-PC behavior remain unverified.
- **Cleanup and later verification:** the native connection closed and both
  guarded save checks passed before debug protection was restored. Both menu
  quits failed and the runner retained the games. After identifying the
  isolated windows and confirming no visible `LOAD FAILED` dialog, normal
  window-close requests stopped them. All 37 host, 48 guest and 26 base-copy
  baseline files matched after exit. The host had the known Steam-thread
  SIGSEGV; the guest had no OS crash record. Both Windows supervisors reported
  zero exits, which does not establish a clean guest shutdown. The stopped
  clones and final evidence were archived intact under the deployment lock;
  lab preflight was idle.

### Ambient loading completion trace (2026-12-04, one PC, two games, Steam)

- **Question and method:** follow the loading generator's raw initialization
  state over time and capture the guest's loading-event callers in the
  protected `native-loading-trace` scenario. The extended trace is
  observational and does not change generator behavior.
- **Build:** `824b055` plus uncommitted follow-up diagnostics, game build
  19221447, ASI SHA-256
  `62a0353c8413e8bb1a488d7b930b98547a20ca01a94a8c6ff5885b5f1438a4b6`.
- **Result:** `native-loading-trace-20261204T122853` **FAIL** (gameplay FAIL,
  shutdown UNVERIFIED). Connectivity was lost during startup; the completed
  run and its retained clones were inspected after it returned. This is a
  one-PC test, not evidence of two-PC gameplay.
- **Observed:** the first host solo screenshot was black; the second, five
  seconds later, and the listener screenshots showed gameplay. Both games'
  joined screenshots showed loading tips. The host moved 15.2 m under W at
  the listener and 0.0 m under S after joining; an obstruction or input focus
  could also explain the latter. The host's and guest's loading widgets were
  constructed inside the respective joining controller's ambient generator
  Tick, with a live Steam connection. On both, the first post-Tick sample and
  the final trace-off sample read `stateRaw=3` and `startedRaw=1`, separated
  by 32.9 s on the host and 32.1 s on the guest. Each log contains one Tick
  sample and one final sample, not continuous state observations; no later
  Tick sample was logged.
- **Derived:** in build 19221447, `exe+0x58e375` can set raw state 3 from
  state 2 when its completion checks succeed. The retry-exhaustion branch at
  `exe+0x59aeae` can also set state 3. A later state-3 dispatch reaches
  `exe+0x59aee0`, whose path resets the state to 0 at `exe+0x59b7d8`. The two
  endpoint samples do not prove which branch set state 3, that the completion
  callback ran, or that the generator continued ticking between them.
- **Unknown:** why loading persists and whether either world is paused.
  Compare the controller-reported pause state before and after the join
  before changing generator behavior or suppressing loading.
- **Cleanup and later verification:** both connections closed and guarded
  saves matched before debug protection was restored. Menu quits and a
  graceful window-close request did not stop the games; after verifying the
  isolated windows and loading screens, normal Alt-F4 requests did. All 37
  host, 48 guest and 26 base-copy baseline files matched after exit. Both
  Windows supervisors reported zero and no OS crash records were found;
  clean native shutdown remains unverified. The stopped clones and separate
  post-exit verification were archived intact under the deployment lock;
  lab preflight was idle.

### Native loading pause control (2026-12-04, one PC, two games, Steam)

- **Question and method:** is either world reported paused after the native
  join? The protected `native-loading-trace` compared fresh controller timing
  probes at the listener and joined stages on both games. No takeover or
  enemy spawning was attempted.
- **Build:** `ecb6e02` plus uncommitted lab diagnostics, game build
  19221447, ASI SHA-256
  `62a0353c8413e8bb1a488d7b930b98547a20ca01a94a8c6ff5885b5f1438a4b6`.
- **Result:** `native-loading-trace-20261204T125622` **FAIL** (gameplay FAIL,
  shutdown UNVERIFIED). Both joined screenshots showed loading tips. The
  original scenario incorrectly scored the two unpaused readings as FAIL;
  that assertion is now reversed. The independently failing loading
  screenshots still make the run FAIL.
- **Observed:** at the listener and again after joining, each game reported
  `paused=0`, `global=1.0000` and `camera-tick=0`. The host moved 15.1 m
  under W before joining and 0.0 m under S afterwards; focus or obstruction
  remains an alternative explanation. Each joining controller's generator
  requested loading and had one post-Tick sample and a final sample of
  `stateRaw=3`, `startedRaw=1`, separated by 32.7 s on the host and 32.2 s
  on the guest. The pin to the local controller's generator was logged
  between those samples on both games.
- **Derived:** a persistent controller-reported pause or global slowdown at
  the sampled moments does not explain the loading screens. The pin and lack
  of later Tick samples are correlated, but the displaced pointer was not
  identified in this trace and the samples do not establish cause. Compare
  the traced generator directly with the world singleton and the local
  controller's generator before changing their behavior.
- **Cleanup and QA:** native connections closed and guarded saves matched
  before protection was restored. The normal menu quits did not finish;
  verified isolated windows were on loading screens, not `LOAD FAILED`
  dialogs, and exited after normal Alt-F4 requests. All 37 host, 48 guest and
  26 base-copy baseline files matched after exit. The host had the known
  Steam-thread SIGSEGV; the guest had no OS crash record. Both supervisors
  reported zero, which does not establish a clean native shutdown. The
  stopped clones and post-exit evidence were archived under the deployment
  lock and preflight was idle. This is one-PC evidence, not two-PC gameplay.

### Native loading singleton association (2026-12-04, one PC, two games, Steam)

- **Question and method:** does the generator requesting loading equal the
  world singleton before the local-generator pin, and what is it afterwards?
  The protected `native-loading-trace` compared their pointer values during
  sampled Tick calls and at trace-off. It did not change generator behavior.
- **Build:** `ecb6e02` plus uncommitted lab and trace diagnostics, game build
  19221447, ASI SHA-256
  `6ff62a97e5845053f91406223f5c1c6e30d58ad1246e59b26c08462f9cea2fbc`.
- **Result:** `native-loading-trace-20261204T131607` **FAIL** (gameplay FAIL,
  shutdown UNVERIFIED). Manual inspection of both joined screenshot pairs
  showed loading tips, including the host images that OCR marked SKIP.
- **Observed:** on each game, the two Tick samples came before the pin and
  showed the loading generator equal to the world singleton and different
  from the local controller's generator. The raw state changed from 2 to 3
  between those samples. At trace-off, 30.8 s later on the host and 30.3 s
  later on the guest, state remained 3, the world pointer differed from the
  loading generator, and matched the local generator pointer. The pin was
  logged in between; this build compared pointer values without separately
  testing the final targets' liveness. Both games reported `paused=0` and
  `global=1.0000` before and after joining. The host moved 15.2 m under W
  before joining and 0.0 m under S afterwards; focus or obstruction remains
  possible.
- **Derived:** build 19221447 has two distinct calls to the same virtual
  Tick slot `+0x460`: the captured loading stack contains the actor-dispatch
  return `exe+0x262372d`, while a separate `UWorld::Tick` path calls through
  the world singleton at `exe+0x294eaeb`. The latter path is selected by a
  branch on an unidentified world byte at `+0x301`; its meaning and whether
  it ran here are unknown. The pin coincides with the end of observed Tick
  samples, but does not by itself prove why actor-dispatched ticks stopped
  or loading persisted. The state-3 writer is also unproven.
- **Next:** read the loading actor's tick-enabled status and Tick caller
  stacks in both samples, without changing generator or widget behavior.
- **Cleanup and QA:** native connections closed and protected saves matched.
  Menu quits failed; verified isolated windows showed loading screens, not
  `LOAD FAILED` dialogs, and exited after normal Alt-F4 requests. All 37
  host, 48 guest and 26 base-copy baseline files matched after exit. The
  guest had the known Steam-thread SIGSEGV; the host had no OS crash record.
  Both supervisors reported zero, which does not establish a clean shutdown.
  The stopped clones and post-exit evidence were archived under the
  deployment lock and preflight was idle. This is one-PC evidence.

### Native loading actor tick status (2026-12-04, one PC, two games, Steam)

- **Question and method:** after the local-generator pin, is the loading
  generator's actor tick disabled? The protected `native-loading-trace`
  sampled `IsActorTickEnabled`, the raw generator state and world/local
  singleton associations at its Tick hook and at trace-off. It did not alter
  the generator or pin behavior.
- **Build:** uncommitted diagnostic build, game build 19221447, ASI SHA-256
  `26492d12689685685765b8c48c205766a70389e7dcdba642ecb85c040535bec2`.
- **Result:** `native-loading-trace-20261204T134205` **FAIL** (gameplay FAIL,
  shutdown UNVERIFIED). Both first joined screenshot pairs visibly showed
  loading tips. This is one-PC evidence, not two-PC gameplay.
- **Observed:** on both games, the single sampled Tick occurred at about
  +4.9 s with `stateRaw=3`, `startedRaw=1`, `world-singleton=same`,
  `local-generator=other`, and `actor-tick=true`; its stack included
  `exe+0x262372d`. At trace-off about 30 s later, the fields remained 3 and
  1, the world pointer differed from the loading generator and matched the
  local generator, and `actor-tick=true`. No second Tick sample occurred.
  Both games reported `paused=0`, `global=1.0000`, and a live native Steam
  connection; the host moved 15.1 m under W before joining and 0.0 m under S
  afterwards, where focus or obstruction remains possible. The guest saw a
  Deacon proxy. Neither loading screen advanced.
- **Derived:** the loading actor's tick-enabled flag remained true; this
  rules out that flag being disabled at the sampled endpoint, not all
  scheduler or dispatch causes. The singleton changed back to the local
  generator while no later hook call for the loading generator was observed.
  This association is consistent with the world singleton tick path being
  redirected, but does not prove that path is the only expected dispatcher or
  that the pin caused the stuck loading. Keep the singleton pin: it also
  prevents the host world tick from using a departed controller's generator.
- **Cleanup and QA:** the scenario's own menu cleanup failed and marked
  shutdown UNVERIFIED. Both verified isolated windows showed loading tips,
  not `LOAD FAILED`; normal Alt-F4 then stopped both games. All 37 host,
  48 guest and 26 base-copy files matched their baselines after exit. The
  host had the known Steam-thread SIGSEGV; the guest had no OS crash record.
  Both Windows supervisors reported zero, which does not establish clean
  shutdown. Stopped clones and evidence were archived under the deployment
  lock and idle preflight was confirmed.
- **Next:** instrument all ambient-generator Tick targets while keeping the
  pin enabled. Compare calls to the loading generator and local generator
  before and after the singleton changes; do not infer a fix from a true
  actor-tick flag or remove the teardown safety pin.

### Native loading trace blocked by Steam identity (2026-12-07, one PC, two games)

- **Hypothesis:** with the local-generator pin enabled, the local generator
  continues receiving Tick calls after a native join while the loading
  generator stops. The new trace samples both targets and their call counts.
- **Run:** `native-loading-trace-20261207T135328`, game build 19221447,
  ASI SHA-256 `19330f01ec22c2b08ab2030527650b307baddbdc72cdad6464cda6bad33ca075`.
  The isolated-lab preflight was idle; the earlier stopped clones were
  preserved before this run. Both games reached solo gameplay, but both
  reported the same initialized Steam user. The distinct-user check failed
  before either native listener or trace was started. No observation from
  this run answers the Tick hypothesis.
- **Cleanup and QA:** gameplay **FAIL**, shutdown **KNOWN**. Both games
  exited via their menus; the host had the known Steam-thread SIGSEGV and
  the guest's clean shutdown remains unverified. The isolated base save
  hashes matched after exit; the stopped clones were retained, and the
  post-run idle preflight passed. This is one-PC evidence, not a joined
  session or a two-PC test.
- **Next:** restore and verify a distinct authenticated sandbox Steam user
  before another native trace. The same reported identity alone does not
  establish why the sandbox Steam client did not provide a distinct user.

### Native loading generator Tick comparison (2026-12-07, one PC, two games, Steam)

- **Question:** with the singleton safety pin enabled, does the local
  generator keep receiving Tick calls while the loading generator stops?
  After the sandbox Steam user signed in, the protected
  `native-loading-trace-20261207T144409` used the same ASI as the preceding
  attempt and verified distinct Steam users at runtime.
- **Observed:** the native Steam join succeeded, but both joined games showed
  loading tips and the gameplay verdict was **FAIL**. Both trace hooks were
  installed and removed. On the host, the loading generator's first sampled
  Tick was before the pin; its count was 1 then and 43 at trace-off 32.9 s
  later. On the guest it was 1 before the pin and still 1 at trace-off
  32.2 s later. At trace-off the local generator's cumulative counts were
  2,239 on the host and 2,198 on the guest. The post-pin local samples'
  caller stacks included `exe+0x294eaf1`, while the first loading samples
  included `exe+0x262372d`. Both loading generators still reported
  `actor-tick=true` and raw state 3 at trace-off.
- **Derived and unknown:** the local Tick hook continued firing after the
  pin on both games. The guest loading hook recorded no further calls after
  its first pre-pin sample. The host received 42 more calls, but the
  five-second sample interval does not show when they occurred relative to
  the pin. The hook does not prove complete dispatch coverage, and the
  measurements do not establish why loading persisted or whether the pin
  caused it. No generator behavior was changed.
- **Cleanup and QA:** scripted menu cleanup failed with both games still on
  loading screens, so the recorded shutdown verdict is **UNVERIFIED**.
  After verifying the screens, normal window-close requests stopped both
  games. Post-exit hashes matched all 37 host, 48 guest and 26 base-copy
  baseline files; both supervisors reported zero, while the host had the
  known Steam-thread SIGSEGV and the guest had no OS crash record. These
  observations do not prove clean native shutdown. Post-exit evidence and
  stopped clones were archived intact; the lab preflight was idle.
  This is one-PC evidence, not two-PC gameplay.
- **Next:** capture the loading generator's per-call timing and dispatch
  around the pin, particularly the host's additional 42 calls, before
  changing generator behavior. Keep the pin and do not rerun without a
  specific new hypothesis.

### Companion resource trace and catch-up verification (2026-12-04, one PC, two games, LAN)

- **Question and method:** capture the ownership/liveness of Skizzo's
  streamed `SkeletalMesh` UObjects and their assigned poseable components
  around replica creation, without changing normal replica behavior. The
  opt-in `[Research] CompanionResourceTrace=1` also samples the verified
  global `BendGameplayStatics.IsAsyncLoadingActive` query. This query is not
  per-asset readiness. No verified reflection API or build-specific layout
  exposes the mesh's GPU render resource, so every trace records
  `gpu-ready=unknown`. Access-violation logs now include x64 register context.
- **Runs:** `catchup-20261204T144143` and `catchup-20261204T145329`
  exercised the guarded host-save catch-up and PBC2-to-PBC3 transition.
  Both had all ordinary gameplay checks pass but were scored FAIL because
  the new diagnostic check ran before the delayed companion records appeared.
  Their archived logs later contained the expected resource traces. The
  check was moved to the end of the scripted catch-up path. The corrected
  run, `catchup-20261204T150441`, passed gameplay in 577 seconds; the runner
  validated 32 trace lines covering ownership and component assignment.
- A fresh run, `catchup-20261204T155420`, passed gameplay and save-safety
  checks in 598 seconds and stayed connected through PBC2-to-PBC3. Its 32
  companion trace lines contained no guest `fault: exception`. The run
  generated and archived a fresh guest reflection dump with 7,454 classes.
- **Observed:** in the corrected run the guest first requested the missing
  Skizzo head while global async loading was active. When the head became a
  live UObject, its outer chain reached its asset package; the created
  poseable component was live, owned by a world actor, and reported the same
  SkeletalMesh assignment. At that point the replica had 486 bones and no
  additional parts; the other three advertised mesh UObjects were not yet
  present. About 3.2 seconds later all four mesh UObjects were live and
  assigned, the replica had three additional parts, and global async loading
  was idle. These are UObject/assignment observations only, not GPU
  readiness measurements.
- The fresh reflection dump includes `SkeletalMesh` and its `LODInfo`, but
  no reflected per-mesh GPU/render-resource readiness API. Non-reflected
  native layout remains unresolved; neither this run nor the dump explains
  the intermittent D3D11 fault.
- **Fault and cleanup:** none of the four catch-up guest logs contained a
  `fault: exception` entry. This does not prove the earlier intermittent
  fault is fixed or that the replica caused it. The final run's gameplay and
  guest/base save-baseline checks passed. In the fresh run both menu quits
  stopped the games, but host and guest each had the known lab-baseline
  `IPC:CSteamEngin` SIGSEGV. Both clones were retained intact, and preflight
  confirmed the lab idle.
- **Derived and unknown:** the trace establishes the asset package and
  component/world ownership at replica construction, and shows the partial
  replica becoming complete in a later rebuild. Global async-loading state
  did not identify per-mesh GPU readiness. The D3D11 fault's resource owner,
  readiness, and causal relationship to Skizzo remain unknown. No production
  replica behavior was changed. A follow-up opt-in now records the
  build-specific `SetSkeletalMesh` virtual target at byte offset `0x928`;
  that target has not yet been captured in a live run or validated offline.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261204T150441/`; retained
  clones are in `~/TheysGone-lab/archive/catchup-20261204T150441-clones/`.
  The fresh reflection run is archived at
  `~/TheysGone-lab/archive/catchup-20261204T155420/`, with retained clones
  at `~/TheysGone-lab/archive/catchup-20261204T155420-clones/`.
  The two earlier scorer-timing runs are archived under
  `catchup-20261204T144143/` and `catchup-20261204T145329/`, with their
  stopped clones retained in matching `-clones/` directories.

### Companion setter target and quit-warning OCR (2026-12-04, one PC, two games, LAN)

- **Build and setup:** commit `adac327`, ASI SHA-256
  `e2f11dd15f24f4e8b8b535ded2c9275d67fbbe626ec065118cca69ff711e29ad`;
  the isolated executable matched the SHA-256 in
  `config/steam-19221447.json`. Both disposable clones used
  `Research.CompanionResourceTrace=1` and the Windows exit supervisor.
  The previous stopped catch-up clones were moved intact into their archive;
  a subsequent Bash deployment-lock check verified their placement and IDLE
  before this run. The initial move's lock command had failed under the
  remote account's default fish shell; it was not a locked move.
- **Run:** `catchup-20261204T164710`, **FAIL**, 612 seconds; the recorded
  gameplay and shutdown verdicts are both FAIL. Every scripted join,
  host-save catch-up, PBC2-to-PBC3, avatar and companion diagnostic check
  passed, but cleanup did not verify the host's quit confirmation and left
  its game running. The guest stopped with an OS-recorded SIGSEGV whose
  thread name was unavailable; this cannot be classified as the known
  Steam-thread baseline.
- **Observed:** 32 companion records captured
  `set-mesh-virtual-rva=0x27f88f0` on live `PoseableMeshComponent`s with the
  advertised meshes assigned. Skizzo first appeared with 486 bones and no
  additional parts, then with three parts 4.027 seconds later. The fresh
  reflection dump contained 7,454 classes. No guest `fault: exception` was
  recorded during gameplay; this does not resolve the original
  `DaysGone.exe+0x1d58ec8` fault.
- **Native inspection:** `tools/re/dis.py` and `objdump` on the verified
  isolated executable confirm that the reflected setter thunk at
  `0x2e857c0` calls virtual byte offset `0x928` at `0x2e8582e`. The captured
  target spans `0x27f88f0` to `0x27f8a4d`, compares and writes component
  field `0x688`, matching the reflected `SkinnedMeshComponent.SkeletalMesh`
  property at decimal offset 1672. It dispatches slots `0x298`, `0x2b0`,
  `0x9b0` and `0x9d0`; the directly called helper at `0x27fd230` clears a
  component array. These observations do not measure per-mesh GPU
  readiness. A follow-up trace now records the active component vtable RVA
  so the indirect callbacks can be identified without selecting a guessed
  static table. Normal replica behavior is unchanged.
- **Reproduced lab failure and fix:** full-frame OCR of the archived host
  confirmation read `unsaved pragress`, so the strict unsaved-progress
  warning check correctly refused to confirm. The existing enlarged center
  crop recognized `unsaved progress` in the same image. Cleanup now retries
  that crop after a full-frame miss, still requiring both the quit heading
  and the warning; it does not accept misspelled warnings or a title-menu
  Quit row alone. Focused tests cover the fallback and refusal without a
  warning.
- **Independent cleanup:** the retained host screenshot showed the native
  quit heading and warning. Return was sent at that confirmation, the game
  exited, its helpers stopped, and preflight reported IDLE. Its supervisor
  reported zero and the OS recorded the known `IPC:CSteamEngin` SIGSEGV;
  the guest's zero supervisor report does not explain its unclassified OS
  crash. All 48 guarded guest files and 26 isolated-base files matched
  their baselines after both games stopped. The original FAIL results were
  preserved; `post-cleanup-verification.json` and `host-post-cleanup.log`
  record the independent checks.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261204T164710/`; both
  stopped clones are retained intact in the matching
  `catchup-20261204T164710-clones/` directory. This is one-PC custom LAN
  evidence, not two-PC gameplay or a production crash fix.

### Companion active vtable and native callbacks (2026-12-04, one PC, two games, LAN)

- **Build and hypothesis:** working-tree diagnostic and lab OCR changes
  based on `adac327`, ASI SHA-256
  `e38619da2bc0dce2ca043d5380cb4d9465e8b9bde8884181315439f1b88a5cbc`.
  Both isolated clones used `Research.CompanionResourceTrace=1` and the
  Windows exit supervisor. Capturing the active vtable should identify the
  setter's real indirect callbacks, unlike choosing a static table merely
  because it contains the same setter address. No gameplay behavior was
  changed.
- **Run:** `catchup-20261204T170524`, **PASS**, 599 seconds; gameplay PASS,
  shutdown KNOWN. Joining, host-save adoption, catching up after a completed
  job, staying in open-world progress through the scripted PBC2-to-PBC3
  transition, avatars and all companion diagnostic checks passed.
- **Observed:** 32 companion trace lines included 13 live, assigned
  `PoseableMeshComponent` records. Every component record had
  `component-vtable-rva=0x432fba0` and
  `set-mesh-virtual-rva=0x27f88f0`. The first Skizzo replica had 486 bones
  and no additional parts; three parts appeared 4.034 seconds later.
  The fresh reflection dump contained 7,454 classes. No guest gameplay
  `fault: exception` was recorded; every trace still said
  `gpu-ready=unknown`.
- **Verified native dispatch:** reading the captured table from the
  supported executable's `.rdata` confirmed its setter entry agrees with
  the live target. The setter's indirect slots resolve as follows:

  | Virtual byte offset | Target RVA |
  |---|---|
  | `0x298` | `0x27e9f10` |
  | `0x2b0` | `0x27eb070` |
  | `0x9b0` | `0x27fd120` |
  | `0x9d0` | `0x27cf470` |

  The creation-path callback at `0x27e9f10` loads a native mesh-data pointer
  from `SkeletalMesh+0x78`, passes it to helper `0x2b0c2b0` and one of
  constructors `0x2b63210`/`0x2b7a040`, and stores the resulting native
  object at component offset `0x840`. The `0x27eb070` callback releases
  and clears that component field. These are build-specific disassembly
  observations, not evidence that the asset's RHI buffers are initialized.
  The construction guard at `0x27defc0` uses component/parent-state
  helpers; it has not established per-mesh GPU readiness.
- **Not a readiness guard:** RTTI lookup did not identify the poseable
  component or either constructed native object's class. Separate
  `RenderResource.cpp` destructor assertions, including `0x1e101a0`,
  test a byte at offset `0x28` before reporting an unreleased
  `FRenderResource`. That byte has not been mapped to this mesh's specific
  buffers or verified through their initialization/release transitions.
  Neither a native pointer's presence nor this unrelated lifecycle check
  is a justified replacement for `gpu-ready=unknown`.
- **Cleanup and exact OCR validation:** both games received Return at
  their native quit confirmations, stopped, and logged process detach.
  On the final archived host confirmation, full-frame OCR again read
  `unsaved pragress` and failed the strict check; the enlarged crop read
  the correct warning and passed. This exercises the fallback in a live
  run without loosening confirmation requirements. The host had the known
  `IPC:CSteamEngin` SIGSEGV and a zero supervisor report. The guest also
  reported zero but had no OS crash record, so its clean native teardown
  remains SKIP/unverified, not CLEAN. All 48 guarded guest files and 26
  isolated-base files matched their baselines. Both stopped clones were
  archived intact under the deployment lock, and final preflight was IDLE.
- **Validation and next:** `make test build` passed, including 254 Python
  tests and the C++ tests. The next focused work is to identify per-LOD
  buffer initialization/release beneath the captured native callback and
  observe its resource ownership/state during loading or the original
  fault. Do not infer a crash fix, GPU readiness or two-PC compatibility
  from this passing one-PC custom-LAN run.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261204T170524/`; both
  stopped clones are retained intact in the matching
  `catchup-20261204T170524-clones/` directory.

### Companion fault path and PostLoad guard (2026-12-04, one PC, two games, LAN)

- **Offline analysis (derived, supported executable):** the Cachy lab's
  `DaysGone.exe` matches `config/steam-19221447.json`
  (`17c2fca0…30b3`). The original fault at `+0x1d58ec8` is in the D3D11
  `CreateShaderResourceView` path for a vertex buffer (references
  `D3D11UAV.cpp`), dereferencing a null `FVertexBufferRHI` (`r8`). Both
  stack candidates fit one call chain: `+0x28d65c5` returns from a
  `GDynamicRHI` call at slot `0x388` (`CreateShaderResourceView_RenderThread`,
  stride 4, format `0xd`), whose default wrapper `0x1e006e0` moves the
  buffer into `r8` and calls slot `0x138`, the faulting function. The caller
  `0x28d61f0` returns at once unless the global at RVA `0x4a73068` is set;
  that global backs `r.SkinCaching` (registered at `0x11dee5`, flags
  `0x20`, render-thread safe and not read-only). The function allocates a
  24 MB RW buffer and takes the buffer from argument 4 (the GPU-skin vertex
  factory) as `[[factory+0x30]+0x30]`. So the fault is the GPU skin cache
  creating an SRV on a skin vertex buffer whose RHI resource does not exist.
- **Loader flags (derived):** `FLinkerLoad::CreateExport`
  (`0x1a773d0`, `LinkerLoad.cpp`) ORs `0x83400` into new exports
  (NeedLoad `0x400`, NeedPostLoad `0x1000`, NeedPostLoadSubobjects `0x2000`,
  WasLoaded `0x80000`); `Preload` (`0x1a85440`) sets `0x200000` right after
  the virtual `Serialize`, before `PostLoad`. An async-loading mesh is
  therefore findable by name while it has LOD data but `PostLoad`, which
  initializes its render resources, has not run. Every one of 78 earlier
  traced Skizzo mesh resolves had flags `0x28000b` (neither bit).
- **Original fault timeline (observed, `catchup-20261201T143959`):** the head
  was requested `(loading)` at 39.864, the other three parts at
  40.94–40.97, and a head-only replica was built at 40.975 while those loads
  were in flight; the guest faulted 4 ms later. Its flags were not traced.
  The head being post-load-incomplete at that moment is the leading
  explanation, **not observed**.
- **Change:** `ue::FindLoadedObject`/`IsFullyLoaded` treat an object with
  `RF_NeedLoad` or `RF_NeedPostLoad` as not yet loaded. Companion and enemy
  replica meshes (including the rebuild check), replica materials, stand-in
  classes, bodies and animations, gear meshes, vehicle classes and the debug
  pawn look now wait until loading finishes. The companion trace adds
  `asset-loaded` and a `stage=loading` record; the lab adds the check
  "guest companion meshes assigned only after PostLoad".
- **Hypothesis:** with the guard, guest `catchup` still passes, every
  component record shows `asset-loaded=yes`, and no guest fault is
  recorded; a head caught mid-load produces `stage=loading` and a wait.
- **Run:** working tree based on `98e50ab`, ASI SHA-256
  `6be10a5c9e4dcfe4bfd5475481aacdc73657cd243185e6374b830d107eaecd04`,
  `Research.CompanionResourceTrace=1`, no exit supervisor.
  `catchup-20261204T182659`, **PASS**; gameplay PASS, shutdown KNOWN.
  Join, host-save adoption, catch-up after the job, PBC2 into PBC3 and all
  companion trace checks passed, including 13/13 component records with
  `asset-loaded=yes`.
- **Observed:** 0 guest `fault: exception`; 0 `stage=loading` records and no
  wait message. The head was requested at 18:34:19.248 and found loaded
  three seconds later; a head-only replica appeared at 22.302 and was
  rebuilt with three parts at 25.333. The window the guard closes did not
  occur, so this run shows no regression but **does not demonstrate the
  fix**. The guest's clean exit is SKIP (no exit token, as no supervisor
  ran); the host had the known `IPC:CSteamEngin` SIGSEGV. Guest and base
  saves were unchanged.
- **QA level:** fault path and flag bits derived from the supported binary;
  guard unit-checked through lab scoring and one passing one-PC LAN run.
  Unknown: whether the guard prevents the fault (it has not recurred in
  about seven traced runs), and any two-PC behavior. Fallback if it recurs
  with every component record `asset-loaded=yes`: a released rather than
  uninitialized buffer, or test with `r.SkinCaching 0` on the guest.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261204T182659/`; both
  clones were retained in place after the run, then moved intact to
  `~/TheysGone-lab/archive/catchup-20261204T182659-clones/` before the next
  scenario reused their names.

### PostLoad guard midjoin and catch-up follow-up (2026-12-04, one PC, two games, LAN)

- **Build and hypothesis:** commit `a3ca447`, ASI SHA-256
  `014431b5440e9dabd5a26100fce25b7002f1cb78b4038df178912fa51685b0f0`.
  With `Research.CompanionResourceTrace=1`, title mid-join and story
  catch-up should show whether the candidate `RF_NeedLoad`/
  `RF_NeedPostLoad` window occurs in normal asset streaming, and whether it
  coincides with the guest fault.
- **Runner recovery:** the first `midjoin` attempt,
  `midjoin-20261204T184201`, failed before starting either game because the
  prior catch-up's retained clones still occupied the live `host`/`guest`
  paths. No game launched. After confirming the lab was idle, those clones
  were moved intact into the preceding run's `-clones` archive; the failed
  run's archive contains its result and command log.
- **Runs:** `midjoin-20261204T184249`, gameplay **PASS**, shutdown KNOWN;
  `catchup-20261204T185257`, gameplay **PASS**, shutdown UNVERIFIED. The
  mid-join guest loaded the host's save during PBC2 and stayed connected
  through the host's PBC2-to-PBC3 transition. Catch-up joined the host's
  save, followed an open-job save update and stayed connected through the
  same mission transition. `make test build`, the Python 3.12 lab tests and
  `git diff --check` passed before these runs; CI and Release passed for
  `a3ca447`.
- **Observed:** mid-join captured 25 companion trace records, 9 component
  assignments; catch-up captured 32 records, 13 component assignments.
  Every component had `asset-loaded=yes`; neither run logged `stage=loading`
  or a guest `fault: exception`. In both runs the head asset was requested,
  then assigned to a head-only replica while the other three parts were
  unavailable; the complete replica appeared about three seconds later.
  This reproduces the partial-replica timing, but not a head mesh still in
  `NeedLoad`/`NeedPostLoad`. It supports neither a GPU-readiness conclusion
  nor the claim that the guard prevents the fault.
- **Shutdown and saves:** mid-join recorded the known host SIGSEGV on
  `IPC:CSteamEngin`; the guest's clean shutdown was unverified. Catch-up
  had no OS crash records but clean exits were unverified because no exit
  supervisor was used. Save-safety checks passed. Both runs' clones were
  retained intact after idle preflight.
- **Next:** stop repeating these scenarios without a new hypothesis. Map
  per-LOD vertex-buffer creation/release beneath the skin-cache call and
  establish the guest's runtime `r.SkinCaching` value. If the original
  fault recurs while each assigned asset is fully loaded, use
  `r.SkinCaching 0` only as a diagnostic control. Do not treat these passing
  one-PC runs as proof of the guard or of two-PC behavior.
- **Archives:** `~/TheysGone-lab/archive/midjoin-20261204T184249/` and
  `~/TheysGone-lab/archive/catchup-20261204T185257/`; retained clones are
  under the matching `-clones/` directories.

### Companion skin-cache setting and per-LOD path (2026-12-07, one PC, two games, LAN)

- **Hypothesis and run:** in the guarded catch-up setup, the guest reports
  `r.SkinCaching=1`. `catchup-20261207T170214`, ASI SHA-256
  `19330f01ec22c2b08ab2030527650b307baddbdc72cdad6464cda6bad33ca075`,
  passed gameplay; shutdown was KNOWN. This was an isolated one-PC LAN run.
- **Observed:** the guest reported `r.SkinCaching=1`; 13/13 companion
  component assignments reported `asset-loaded=yes`. A head-only replica
  appeared while async loading was active and was rebuilt with the other
  parts about three seconds later. There was no `stage=loading` record or
  logged guest exception. The host had the known `IPC:CSteamEngin` shutdown
  crash; guest clean teardown remains unverified despite a zero Windows exit
  code. Guest and base saves matched their baselines after exit. The setting
  in this run does not establish its value during the earlier fault, and the
  passing run does not establish GPU readiness or prove the guard fixes it.
- **Offline analysis (derived, build 19221447):** `0x2b91770` selects a
  `0xd0`-stride per-LOD record using the index at native-object
  `+0xc0 -> +0x60` and passes a section factory from that record's `+0x78`
  array to skin-cache routine `0x28d61f0`. On one factory construction path,
  `0x2b88ba0` passes a pointer to the selected mesh LOD's `+0x90` resource;
  `0x2b82440` builds and copies its vertex descriptor, and virtual method
  `0x28ce3e0` inserts descriptor streams into the factory through
  `0x1d0b5b0`/`0x1cf4a40`. The skin-cache routine reads the first stream's
  buffer and then its `+0x30` RHI pointer. The factory initialization and
  release helpers dispatch through virtual slots `+0x28` and `+0x30`; the
  corresponding methods set and clear a factory `+0x28` lifecycle byte.
  On this path the first stream is constructed from that LOD `+0x90`
  resource. Mesh-resource routine `0x2b078f0` schedules initialization for
  each LOD's `+0x90` through `0x1e11c50`; `0x2b0bf30` schedules release
  through `0x1e11dc0`. The resource's constructor installs vtable
  `0x43cbdf0`: its RHI-init method `0x2b077c0` creates and stores the
  resource's `+0x30` RHI pointer only when its data size is nonzero; its
  release method `0x1d2b640` clears that pointer. Scheduling initialization
  or observing the factory lifecycle byte does not prove that the buffer's
  RHI is ready.
- **Unknown / next:** the original fault did not record the selected mesh,
  factory, or buffer lifecycle, so neither the construction path nor an
  initialization-versus-release race is established for it. Establish the
  faulting resource's lifetime and render-thread ordering before considering
  any production readiness guard; retain `r.SkinCaching 0` only as a
  diagnostic control if the fault recurs.
- **Archive:** `~/TheysGone-lab/archive/catchup-20261207T170214/`; stopped
  clones are retained in the matching `-clones/` directory.

### Native loading per-call dispatch trace (2026-12-07, one PC, two games, Steam)

- **Build and hypothesis:** working tree based on `ea2c171`, ASI SHA-256
  `affdf790147838af77e710db5c2fa8cec58c4a2e51ead83d80b6344a86b7f04a`;
  isolated two-account Steam lab, native loading trace, save protection and
  singleton teardown pin enabled. A bounded per-call trace was intended to
  determine whether loading-generator calls occurred before or after the
  pin, including their singleton associations and candidate callers.
- **Result:** `native-loading-trace-20261207T171219` reported gameplay
  **FAIL**, shutdown **UNVERIFIED**. Both joined screenshots showed loading
  tips and automated cleanup could not reach either title menu. The timing
  checks passed for the recorded calls: host 1 before, 0 overlapping or
  after; guest 9 before, 0 overlapping or after. These are not the previous
  run's 43 host calls and cannot establish their timing.
- **Observed:** the host call completed at trace +5.143052 s before the pin
  at +5.148091 s; the guest's ninth completed at +5.147192 s before its pin
  at +5.148322 s. The loading generator matched the singleton at each
  recorded entry and exit. At trace-off, the loading counts remained 1 and
  9 while the local generator had 2,281 and 2,191 calls respectively; the
  singleton matched the local generator. Trace hooks were removed. Both
  final loading samples had raw state 3; the available samples do not
  establish the path that wrote it or its significance.
- **Derived:** candidate return address `exe+0x262372d` follows a virtual
  `+0x460` call in the actor dispatch path. Guest calls 2 through 9 instead
  contain `exe+0x294eaf1`, immediately following a `+0x460` call using the
  singleton at `exe+0x4d4b028`; later local-generator samples contain the
  same candidate. This is consistent with the pin redirecting that
  singleton dispatch to the local generator, not proof that redirecting it
  causes persistent loading. Stack scanning yields candidates, not a
  verified complete call chain. Calls completed before identification of
  the loading generator and any unhooked dispatches are not counted.
- **Cleanup and QA:** after automated cleanup failed, both isolated games
  exited following normal Alt+F4 window-close requests. The original
  automated verdict and skipped post-exit checks remain unchanged. A
  separate post-exit comparison under the deployment lock found zero
  changes in the 37 host, 48 guest and 26 base baseline files. Both Windows
  supervisors reported zero; the host had the known `IPC:CSteamEngin`
  SIGSEGV and guest clean native teardown remains unverified. Idle preflight
  passed and both stopped clones were archived intact. This is one-PC
  evidence only; loading persistence, safe continued dispatch, combat and
  two-PC behavior remain unproven.
- **Archive:** `~/TheysGone-lab/archive/native-loading-trace-20261207T171219/`
  contains the original results, final diagnostics, save comparison and
  manual cleanup screenshots; stopped clones are in the matching
  `-clones/` directory.

### Experimental horde display (2026-12-07, one PC, two games, LAN)

- **Setup and hypothesis:** isolated host and guest clones, research-only
  `CrowdDisplay=1` on both, protocol v16, ASI SHA-256
  `e09ab0bc5399be810e8f1caddd218b7a915c77e1420b1e911a3eacea08772e5a`.
  Can a host crowd be sampled and represented by guest mesh actors, with at
  least 100 matching positions within 2 m of the recorded host snapshot?
- **Result:** `horde-display-20261207T175734`: gameplay **FAIL**, shutdown
  **FAIL**. The host woke 120 visible crowd components; one complete
  snapshot matched 120 guest actor positions with a maximum sample-relative
  difference of 7.5 cm. The guest screenshot shows a dense group of
  freakers, but a still image does not establish animation or simultaneous
  movement accuracy. Animation and visibility were scored SKIP, as were
  crowd combat and unseen-enemy damage. The replicas are independently
  animated, not proven to use a shared animation instance.
- **Observed:** the host selected different crowd mesh variants six times in
  roughly 25 seconds, causing guest replicas to be rebuilt. The guest logged
  120 of 120 replicas and an update peak of 8.87 ms; host sampling peaked at
  6.41 ms. Host stream counters increased by 34,880 bytes in approximately
  10.25 seconds while sending 120 members, or about 3.4 kB/s of datagram
  payload. These are local instrumentation, not complete frame-time,
  animation or network overhead measurements; host sampling excludes the
  per-member diagnostic logging.
- **Fault:** immediately after the host debug session ended, the host recorded
  an access violation in `BlockGuestMissionStart`'s function-name
  `unordered_map` lookup. The unstripped reproduction's `.text` matched the
  tested ASI byte-for-byte, allowing the faulting instruction to be mapped.
  The map node pointer was invalid; its corruption source and any connection
  to the crowd experiment are unknown. The host did not respond to cleanup,
  and its supervisor reported nonzero exit `0xffff7001`. The guest exited
  through the native menu with the known `IPC:CSteamEngin` shutdown crash.
- **Cleanup and QA:** the automated host/base save checks remained SKIP.
  After both processes were independently confirmed stopped, a locked
  post-exit comparison found zero changes in the 48 guest and 26 base
  baseline files; no comparable host baseline was recorded. The stopped
  clones were archived intact. The original verdict is unchanged. This is
  one-PC research evidence, not proof of safe horde play or two-PC behavior.
- **Next:** investigate the invalid map node and avoid repeated mesh swaps;
  test actor lifecycle, actual animation, current-host position error,
  authoritative hits, damage safety and full frame-time cost separately.
- **Archive:** `~/TheysGone-lab/archive/horde-display-20261207T175734/`
  contains the original results, logs, screenshots, post-exit comparison
  and both retained clones.

### Horde display stability follow-up (2026-12-07, one PC, two games, LAN)

- **Setup and hypothesis:** same isolated LAN experiment after changing
  asset selection to retain a still-visible compatible mesh and animation.
  The host also skips the guest-only mission-start cache while no host save
  is adopted. ASI SHA-256
  `f7c78c64ae8d85c59c029bfc006c06f3643f3238d9286179b21c2d60902048ec`.
  The test asks whether the churn stops and whether the fault recurs; a
  clean run would not establish the original corruption's cause.
- **Result:** `horde-display-20261207T181131`: gameplay **FAIL**, shutdown
  **FAIL**. Host 120, one complete sample matched 120 guest positions with
  a maximum sample-relative difference of 7.5 cm. The host retained the
  same mesh and animation throughout the recorded horde period. Animation,
  actual simultaneous error, combat and unseen-damage safety remain
  unverified. The guest logged up to 120 replicas and an update peak of
  14.13 ms; host sampling peaked at 3.76 ms. The latter excludes diagnostic
  logging, and neither metric is a full frame-time measurement.
- **Fault:** 0.238 s after the host ended its debug session, another
  access violation occurred in an `unordered_map` lookup, this time in
  `ObserveSaveEvent`, not the mission-start cache. The debug-symbol build's
  `.text` matched the tested ASI. Both faults followed disabling god mode
  amid the horde and involved invalid map-node pointers, but do not identify
  what corrupted them or whether the display stream caused it. Do not mask
  or declare the corruption fixed; the diagnostic cache bypass was removed
  after this run. Investigate before another live run.
- **Offline symbol follow-up:** the first fault resolves to
  `BlockGuestMissionStart` looking up `fn->name.index` in its `kinds` cache;
  the second resolves to `ObserveSaveEvent` looking up the same key type in
  its separate `saveNames` cache. Both fault inside `unordered_map::find`
  while traversing/comparing a node. This rules out one shared cache as the
  common failing object, but does not identify a shared heap-corruption
  source. No corrective change is justified by these call sites alone.
- **Damage limitation:** the host logged proxy health losses forwarded while
  the horde was active. The generic health-loss fallback only checks that
  *some* streamed enemy targets the proxy; it does not identify which actor
  caused that particular loss or establish that the guest displayed it.
  The run used god mode and does not prove actual unseen damage, but this
  check cannot establish the roadmap's damage-safety criterion.
- **Cleanup and QA:** the host supervisor reported `0xffff7001`; the guest
  exited via the menu with the known `IPC:CSteamEngin` SIGSEGV. The
  automated host/base save checks remained SKIP. A separate locked post-exit
  comparison found zero changes in the 48 guest and 26 base baseline files;
  no comparable host baseline was recorded. Both stopped clones were
  archived intact. The original verdict is unchanged; this is one-PC
  research evidence only.
- **Archive:** `~/TheysGone-lab/archive/horde-display-20261207T181131/`
  contains the original results, logs, screenshots, post-exit comparison
  and both retained clones.

### Pose alignment sanitizer check (offline)

- **Observed:** running the C++ protocol suite under AddressSanitizer and
  UndefinedBehaviorSanitizer reported misaligned references to packed pose
  bone names when the pose buffer accessed its translation map.
- **Change and verification:** copy each packed name into an aligned local
  before using it as a map key. The existing protocol suite then completed
  with both sanitizers and `UBSAN_OPTIONS=halt_on_error=1`.
- **Unknown:** this observation does not identify the source of either
  horde fault or establish that the change prevents a live crash.

### Tutorial trigger trace (2026-12-07, one PC, two games, LAN)

- **Hypothesis:** a protected host test-pack spawn triggers the previously
  observed "Fight or flight" popup, exposing its native display call and
  tutorial identifier while the guest remains unpaused.
- **Result:** `tutorial-trace-20261207T194605` gameplay **FAIL**, shutdown
  **KNOWN**. Both players joined and opened protected debug sessions.
  Baseline and post-spawn probes reported `paused=0` and global dilation
  `1.0000` on both games. The host screenshot showed the spawned enemies
  without a popup; `close-tutorial` reported zero of zero panels closed.
  No matching tutorial display invocation was logged. Both debug sessions
  restored their original damage and saving state.
- **Derived:** this spawn on this base save did not reproduce a visible
  tutorial; the trace cannot identify a popup or demonstrate pause,
  dismissal or mirroring. Missing events do not prove the tracing hook
  could observe every possible invocation. Do not repeat this trigger
  without a changed approach.
- **Cleanup and QA:** both games exited through verified native menus; the
  host matched the known lab shutdown SIGSEGV and guest clean teardown was
  unverified. Guest own-save and base hashes matched their baselines. Both
  stopped clones were archived intact. The scorer was subsequently changed
  to mark pause and resume checks SKIP when no visible dismissal occurs;
  the original failed verdict is unchanged. This is one-PC evidence only.
- **Next:** identify a reproducible tutorial using reflected tutorial
  manager data and a safe, protected diagnostic, then trace its display and
  dismissal before implementing shared behavior.
- **Archive:** `~/TheysGone-lab/archive/tutorial-trace-20261207T194605/`
  and the adjacent `tutorial-trace-20261207T194605-clones/`.

### Tutorial asset census (2026-12-07, one PC, LAN)

- **Hypothesis:** the base-save world has loaded multi-page tutorial assets
  that can inform a repeatable protected display experiment.
- **Result:** `tutorial-census-20261207T195711` gameplay **INCOMPLETE**,
  shutdown **KNOWN**. The read-only object census listed four live
  `BendTutorialMultiData` assets: `Tutorial_Melee_wpnbreak1`,
  `Tutorial_SaveGame`, `Tutorial_HordeBehavior` and `Tutorial_Sleeping`.
  Popup display and pause were SKIP.
- **Derived:** these are candidate loaded assets, not proof of any tutorial's
  text, display behavior, save effects or relation to "Fight or flight".
  Reflection exposes `DisplayTutorialMulti(DataAsset, HiddenTutorial,
  __WorldContext, Widget)`; a protected diagnostic can test one explicitly.
- **Cleanup and QA:** the host quit through its native menu, matching the
  known lab shutdown SIGSEGV. Base save hashes matched; the stopped clone
  was archived intact. This is one-PC evidence only.
- **Archive:** `~/TheysGone-lab/archive/tutorial-census-20261207T195711/`
  and the adjacent `tutorial-census-20261207T195711-clones/`.

### Native tutorial display control (2026-12-07, one PC, two games, LAN)

- **Hypothesis:** requesting the loaded `Tutorial_HordeBehavior` asset
  through the native UI on a protected host opens a visible popup and pauses
  only that host; dismissal resumes it.
- **Result:** `tutorial-display-20261207T200507` gameplay **FAIL**, shutdown
  **KNOWN**. Both players joined, entered protected debug sessions and were
  initially unpaused. The reflected `DisplayTutorialMulti` call returned a
  visible `UI_TutorialPanel_C`; the host screenshot showed "Horde strategy"
  and the guest screenshot showed no popup. Host `paused=1` and guest
  `paused=0`; after one panel was dismissed both reported `paused=0`.
  The host trace recorded `RequestClose`, `OnWidgetClosed` and `Destruct`.
  Natural triggering and shared display were SKIP.
- **Derived:** this diagnostic supplies a repeatable native popup for later
  synchronization experiments. It does not show how a naturally triggered
  popup is intercepted, whether the guest can display the same asset, or
  whether either dismissal order keeps both games paused.
- **Cleanup and QA:** both debug sessions restored damage and saving; both
  games exited through verified native menus. Host shutdown matched the
  known lab SIGSEGV; guest clean teardown was unverified. Guest own-save and
  base hashes matched. Both stopped clones were archived intact. The failed
  one-PC result is not two-PC evidence.
- **Next:** verify the same asset can be displayed on the guest and establish
  natural display interception and ownership-safe pause/dismissal handling.
- **Archive:** `~/TheysGone-lab/archive/tutorial-display-20261207T200507/`
  and the adjacent `tutorial-display-20261207T200507-clones/`.

### Paired native tutorial control (2026-12-07, one PC, two games, LAN)

- **Hypothesis:** both protected games can explicitly open the same native
  tutorial, but each resumes on its own dismissal.
- **Result:** `tutorial-pair-20261207T201426` gameplay **FAIL**, shutdown
  **KNOWN**. Both games displayed the horde tutorial and reported `paused=1`.
  With guest-first dismissal, the guest reported `paused=0` while the host
  stayed at `paused=1`; with host-first dismissal the reverse occurred.
  Both reported `paused=0` after the second dismissal in each order.
  Screenshots show the matching popup on each game. Automatic mirroring was
  SKIP: the diagnostic opened both independently.
- **Derived:** this asset and native display function work on both lab
  games, and a shared barrier must hold the first dismissing world paused.
  This does not establish natural triggering, asset transfer, synchronization
  under packet loss, or two-PC behavior.
- **Cleanup and QA:** both debug sessions restored damage and saving; both
  games exited through verified native menus. Host shutdown matched the
  known lab SIGSEGV; guest clean teardown was unverified. Guest own-save and
  base hashes matched. Both stopped clones were archived intact.
- **Archive:** `~/TheysGone-lab/archive/tutorial-pair-20261207T201426/`
  and the adjacent `tutorial-pair-20261207T201426-clones/`.

### Tutorial synchronization and pause barrier (2026-12-07, one PC, two games, LAN)

- **Hypothesis:** opening the protected host's loaded horde-behavior tutorial
  once synchronizes the native panel to the guest and keeps both worlds paused
  until each player dismisses their local panel, in either order.
- **Result:** `tutorial-pair-20261207T204256` passed gameplay; the host opened
  one panel and the guest logged `peer opened`, `local opened` and `mirrored`.
  Both screenshots showed the panel, and both pause probes reported
  `paused=1`. Guest-first and host-first dismissal each kept both games paused
  after the first dismissal and resumed both after the second. The same
  scenario passed again with the version-2 tutorial datagram as
  `tutorial-pair-20261207T205546`. A launch attempt
  `tutorial-pair-20261207T205306` did not start a game because the prior
  stopped clones still occupied the `host` and `guest` names; they were moved
  intact to their run-specific archive before the v2 run.
- **Derived:** one-PC LAN synchronization and the dismissal barrier work for
  this loaded multi-page tutorial through the protected diagnostic. This does
  not establish interception of natural mission triggers, simple-tutorial
  display, packet-loss or reconnect behavior, Steam transport, or two-PC play.
- **Cleanup and QA:** each completed run restored both protected debug
  sessions and exited through native menus. Host shutdown matched the known
  lab SIGSEGV; guest clean teardown remained unverified. Guest own-save and
  isolated base-copy hashes matched. Both runs' clones were retained intact.
- **Archive:** `~/TheysGone-lab/archive/tutorial-pair-20261207T204256/`,
  `~/TheysGone-lab/archive/tutorial-pair-20261207T204256-clones/`,
  `~/TheysGone-lab/archive/tutorial-pair-20261207T205546/`, and
  `~/TheysGone-lab/archive/tutorial-pair-20261207T205546-clones/`.

### Simple tutorial pause failure (2026-12-07, one PC, two games, LAN)

- **Run:** `tutorial-simple-pair-20261207T210821`, gameplay **FAIL**,
  shutdown **UNVERIFIED**. The protected host displayed the simple
  `Tutorial_Melee` hint; the guest mirrored it. Both games began unpaused
  and then reported `paused=1` while the hint was open.
- **Observed:** guest-first dismissal left both games paused, and the host's
  second dismissal also left both paused. The close commands each reported
  one panel closed, but neither log recorded `tutorial sync: local closed`.
  The second attempt to display the same simple tutorial returned no visible
  widget. Screenshots showed a one-line "SURVIVAL HINT" rather than the
  multi-page modal. This suggests `TutorialWidget.IsVisible` is not a
  reliable dismissal signal for this simple hint; the test does not establish
  whether simple hints should use a shared pause barrier.
- **Cleanup and QA:** the runner could not return either game to the title.
  Both processes remained running on black world screens, so preflight was
  blocked and the clones were retained. Shutdown, guest-save and base-save
  checks remain unverified. A later normal window-close request did not stop
  the host. No new scenario should run until both games exit through a
  supported menu flow or are otherwise safely recovered.
- **Change under test:** simple hints are now treated as non-modal for pause
  control, while multi-page tutorials retain the shared barrier. The
  `OnTutorialClosedPressed` event is treated as definitive local dismissal
  rather than requiring `IsVisible` to already be false. The revised
  one-PC scenario checks mirroring and that both worlds remain unpaused; this
  behavior awaits a live retest.
- **Scope and next:** this is one-PC evidence only. Natural tutorial
  triggers, packet-loss/reconnect, Steam transport and two-PC behavior remain
  unverified. First recover and archive both retained clones; then run the
  revised simple-hint hypothesis once and update the status from its evidence.
- **Archive:** `~/TheysGone-lab/archive/tutorial-simple-pair-20261207T210821/`.

### Simple tutorial hint pause retest (2026-12-07, one PC, two games, LAN)

- **Run:** `tutorial-simple-pair-20261207T214525`, gameplay **PASS**,
  shutdown **KNOWN**. The revised hypothesis was that a simple hint mirrors
  to the guest without pausing either world.
- **Observed:** the host displayed the simple hint and the guest mirrored it.
  Both games reported `paused=0, global=1.0000` before and while it was
  visible; screenshots were captured on both. The run did not test dismissing
  the hint itself.
- **Cleanup and QA:** the lab input helpers now supply the active Xwayland
  authorization path from the systemd user environment. Both menu-quit
  requests stopped their games. The host then had the known lab SIGSEGV on
  `IPC:CSteamEngin`; the guest's clean exit remains unverified because no
  exit-supervision evidence was available. The guest own-save guard and
  isolated base-copy save hashes both passed. The post-run lab preflight was
  idle, and both stopped clones were archived intact.
- **Scope and next:** this is one-PC LAN evidence only. Natural tutorial
  triggers, hint dismissal semantics, packet-loss/reconnect, Steam transport
  and two-PC behavior remain unverified.
- **Archive:** `~/TheysGone-lab/archive/tutorial-simple-pair-20261207T214525/`
  and the adjacent
  `~/TheysGone-lab/archive/tutorial-simple-pair-20261207T214525-clones/`.

### Tutorial synchronization over one-PC Steam (2026-12-07)

- **Runs:** `steam-tutorial-simple-pair-20261207T215550` and
  `steam-tutorial-pair-20261207T220343`; both gameplay **PASS**, shutdown
  **KNOWN**. These paired tests use two isolated Steam accounts on one PC.
- **Observed:** the simple hint mirrored to the guest and both worlds remained
  unpaused. The multi-page tutorial mirrored to the guest, paused both worlds,
  kept both paused after the first dismissal in either order, then resumed
  both after the second dismissal. Both games reported Steam membership in
  the same session.
- **Cleanup and QA:** protected debug state was restored and both games were
  asked to quit through their menus. The host had the known lab shutdown
  SIGSEGV in both runs; the simple-hint guest had the same known crash, while
  clean exit for the multi-page guest remained unverified. Guest own-save and
  isolated base-copy hash checks passed in both runs. The post-run lab was
  idle and both stopped pairs were archived intact.
- **Scope and next:** this verifies Steam transport between two accounts on
  one PC, not separate-PC networking. Natural tutorial triggers, hint
  dismissal semantics, packet-loss/reconnect and two-PC behavior remain
  unverified.
- **Archives:** `~/TheysGone-lab/archive/steam-tutorial-simple-pair-20261207T215550/`,
  its adjacent `steam-tutorial-simple-pair-20261207T215550-clones/`,
  `~/TheysGone-lab/archive/steam-tutorial-pair-20261207T220343/`, and its
  adjacent `steam-tutorial-pair-20261207T220343-clones/`.

### Passenger seat fixture probe (2026-12-07, one PC, two games, LAN)

- **Runs:** `passenger-pair-20261207T222155` gameplay **FAIL**,
  shutdown **UNVERIFIED**; `passenger-pair-20261207T223208` failed during
  setup before gameplay; `passenger-pair-20261207T224257` gameplay
  **INCOMPLETE**, shutdown **KNOWN**; `passenger-pair-20261207T225150`
  gameplay **FAIL**, shutdown **KNOWN**.
- **Observed:** In the first run, join, shared story and avatar checks passed,
  but host E produced `input=True, peer_flags=0x0`; no passenger offer or
  boarding occurred. The default save was still in the opening Boozer sequence.
  The second attempt took 0 seconds: clone creation refused to overwrite the
  retained `host` directory, so no game launched. In the third run, the
  isolated day-823 save reached free roam. `vehicle-probe` logged a
  `BP_bike04Drifter_C` actor 1 m away with a bike chassis, but no `(local bike)`
  marker. Its `GetDriverOrIncomingDriver` call failed, so `driver none` did not
  establish that the bike was unoccupied. The scenario stopped before sending
  E or starting the guest; it tested no passenger behavior. In the fourth run,
  host and guest joined, rendered each other and matched story progress. The
  host's pawn and GameMode lookup both resolved its `BP_bike04Drifter_C_0` as
  the local bike, 1 m away, but the host remained on foot after E. The guest
  snapshot reported peer flags `0x73e5`: `Alive` and `AcceptPassengers` were
  set, while `InVehicle` was clear; the guest log independently recorded
  `passenger: partner offers the passenger seat`. The scenario's
  `peer_flags=0x0` detail was its fallback after the composite wait timed out,
  not the observed packet flags. The pre-mount screenshot showed no obvious E
  prompt. Host status reported no story mission, while the screenshot showed
  `Drive to location` and `Don't get caught`; whether that objective affected
  mounting is unknown.
- **Cleanup and QA:** The first run's guest saves and isolated base-copy save
  hashes were unchanged; the third run's isolated base-copy save hashes were
  unchanged; the fourth run's guest and base-copy save hashes were unchanged.
  The first run's host and guest quit requests were sent, but both exits were
  UNVERIFIED. The third and fourth hosts quit through the menu and stopped;
  both OS records showed the known `IPC:CSteamEngin` SIGSEGV. The fourth guest
  stopped after its menu quit, but clean exit evidence was unavailable. The
  retained clones were archived intact, and post-run preflight was IDLE.
- **Derived and unknown:** The default opening save is unsuitable for a
  passenger test. In the fourth run the configured bike was local and the seat
  offer was advertised, but the host never entered the bike. The
  `peer_flags=0x0` result field must not be read as the actual received flags.
  The host's unoccupied-seat state remains unknown because that run used the
  build that called `GetDriverOrIncomingDriver` on the bike actor instead of
  its `BendVehicleSeatsComponent`. The objective shown on screen may matter,
  but its relationship to the failed E interaction is untested. The next build
  reads the driver from the seats component and uses a test-only
  `TryEnterVehicle` call on the verified available driver seat; that native
  entry probe remains untested: run `230733` failed before gameplay.
- **Scope and next:** One-PC LAN setup evidence only; E was pressed but native
  host entry was not verified. Passenger boarding, prompt, dismount, attack
  suppression, weapon placement and label rendering were not tested. Two-PC
  passenger behavior remains at its earlier custom-attachment state with
  known defects; native seating is unverified.
- **Archives:** `~/TheysGone-lab/archive/passenger-pair-20261207T222155/` and
  its adjacent `passenger-pair-20261207T222155-clones/`;
  `~/TheysGone-lab/archive/passenger-pair-20261207T223208/`;
  `~/TheysGone-lab/archive/passenger-pair-20261207T224257/` and its adjacent
  `passenger-pair-20261207T224257-clones/`; `~/TheysGone-lab/archive/passenger-pair-20261207T225150/`
  and `~/TheysGone-lab/archive/passenger-pair-20261207T225150-clones/`.

### Passenger native-entry setup blocked by startup (2026-12-07, one PC)

- **Run:** `passenger-pair-20261207T230733`; gameplay **FAIL**, shutdown
  **UNVERIFIED**. The host clone received ASI SHA-256
  `793a84f320ad16ee945b3fdd1d7242eeac24787b0fd527917104c69d464b80e0`.
- **Observed:** The isolated host reached mod initialization and Steam
  networking readiness, but never logged a local controller. The screen stayed
  black for the 600-second `enter host` timeout and after one Escape input.
  The debug snapshot received no acknowledgement. The scenario failed before
  starting the guest, so native driver entry and passenger behavior were not
  exercised.
- **Cleanup and QA:** The lab refused to stop the host because its game process
  was still running. No process was killed; the host clone remains at
  `~/TheysGone-lab/host`. Clean shutdown and save-integrity checks are
  **UNVERIFIED**. Run logs are in
  `~/TheysGone-lab/archive/passenger-pair-20261207T230733/`.
- **Derived and next:** This is a lab startup blocker, not evidence for or
  against native vehicle entry. Do not repeat the same scenario until startup
  is diagnosed or a new test hypothesis is recorded. First restore a safe,
  responsive lab state; then verify the native driver-entry probe before
  attempting guest seating.

### Lab state and two-PC baseline setup (2026-12-13)

- **Lab:** `labctl preflight` reported IDLE. The black-screen host clone from
  `passenger-pair-20261207T230733` was no longer running, so no process was
  stopped.
- **Two-PC hypothesis:** over Steam with protocol v16, a CO-OP menu join and
  host-save transfer complete with no Steam send failures, and both PCs'
  files restore hash-identical.
- **Observed:** `twopc prep` backed up both PCs (host 57 save files, guest
  85) and installed ASI SHA-256
  `793a84f320ad16ee945b3fdd1d7242eeac24787b0fd527917104c69d464b80e0`.
  `launch` reported that Days Gone did not start on the host (a Steam Deck)
  within 60 s. A screenshot showed another game in the foreground, so the run
  was stopped before any input was sent. `twopc restore` restored both PCs;
  every save, ASI and INI hash matched the backup.
- **Result:** not run; no gameplay evidence. Item 2 remains untested on two
  PCs. Rerun only when both PCs are confirmed idle.

### Two-PC Steam baseline of the core loop (2026-12-13, two PCs, Steam)

- **Setup:** host on a Steam Deck, guest on a Linux/Proton PC, with two
  separate Steam accounts. Protocol v16, ASI SHA-256
  `793a84f320ad16ee945b3fdd1d7242eeac24787b0fd527917104c69d464b80e0`,
  no INI (`DebugTools` off). `twopc prep` label `20261213b-steam`.
- **Hypothesis:** over Steam, a CO-OP menu join and host-save transfer
  finish with no send failures, both avatars appear, time and weather
  follow the host, and both PCs' files restore hash-identical. A send
  failure or a missing avatar would put two-PC networking ahead of the
  native-replication spike.
- **Observed, per step:**
  - Join through the title CO-OP menu (JOIN GAME → the host's friends
    lobby): **PASS**.
  - Host-save transfer: **PASS**. Snapshot of 7,437,970 bytes received in
    51.4 s (pull window 63 chunks), installed, and the host-progress hash
    verified; **0** send-failure lines on either PC (before the pacing fix:
    about 36 s with about 1,300 failures).
  - Avatars: **PASS**. Each screen showed the partner next to the local
    player. The guest logged `visible=1` with streamed animation and bike,
    about 120 pose packets/s (about 91 kB/s), and 0 rejected packets.
  - Time and weather: **PASS**. The guest logged `world sync: time
    11.811 -> 13.402` to the host's clock.
  - Performance: guest tick mean about 1.4 ms (peak about 6 ms), 30 sends/s
    each way, buffer about 115 ms.
  - Menu quit on both PCs: **PASS** (both processes exited). `twopc restore`:
    **PASS**; every save, ASI and INI hash matched the backup on both PCs, so
    the guest save sandbox left the guest's own 85 save files untouched.
- **Untested:** flashlight, debug enemies (they need `DebugTools=1`), leave
  and rejoin, story catch-up after a host save, reloading the guest's own
  save in a later session, and sleep.
- **Minor:** the host showed the stock title logo because `twopc prep`
  installs only the ASI, not the branding pak.

### Native connected-loading suppression (2026-12-13, one PC, two games over Steam)

- **Hypothesis:** suppressing the joining controller's connected
  `ABendAmbientGenerator` loading-screen request clears the native join's
  loading screen without breaking the live world.
- **Setup:** isolated lab clones, different Steam users, build 19221447,
  scenario `native-loading-suppress`, ASI SHA-256
  `07615dbd027750ff1f4eff8ba8d92c93251ca1961435637e0ad5064fc0c1c0da`.
  Run archive: `native-loading-suppress-20261213T203637`.
- **Observed, while connected:**
  - The native Steam listener/connect and guest level merge passed.
  - Each game logged exactly one connected loading request and suppressed
    it (`calls=1, suppressed=1`).
  - Both joined screenshots showed the in-world gameplay view at two
    samples. The guest proxy check passed, and host input moved the host
    14.6 m.
  - The host's trace-off removed the suppression hook before the later
    fault. No loading screen was visible in the joined captures.
- **Lifecycle failure:** after guest native disconnect, its snapshot reported
  `world.valid=false`, `cinematic=true`, `black=true`; it remained on a black
  loading screen and cleanup could not reach the title. The host later
  faulted with an access violation at `DaysGone.exe+0x59bb0e`; the logged
  stack includes plugin frames, but this does not establish cause. The run
  therefore scores gameplay **FAIL**, shutdown **UNVERIFIED**. The guest
  received a normal Alt-F4 window-close request; the host had already
  faulted. Both processes were verified stopped, lab helpers stopped only
  afterward, and preflight returned IDLE. No process was killed; both
  isolated clones were retained intact in the run archive.
- **Save safety:** host and guest saves were unchanged during the native
  session. The scenario skipped post-exit save checks because its cleanup
  could not verify the game exits; do not treat post-exit save integrity or
  clean shutdown as established.
- **Conclusion:** **PASS** for suppressing the connected loading request
  and displaying gameplay during this one-PC join; **FAIL** for safe native
  leave/teardown. This is not a two-PC result or evidence of campaign
  readiness. Do not advance to native two-PC validation until the lifecycle
  failure is understood. Do not repeat the screen test without a new,
  bounded hypothesis that could change the plan.

### Native teardown fault analysis (2026-12-13, offline, build 19221447)

- **Artifacts:** the retained host and guest executables both match SHA-256
  `17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3`;
  the retained host ASI matches the logged build hash.
- **Host fault:** the faulting instruction at `exe+0x59bb0e` is
  `mov rax, [rbx]`, a null-address read immediately before an indirect call
  through the object's vtable. Its containing function includes BendGame
  subobject construction paths. The available register log omits `rbx`, and
  the stack scanner's plugin frames do not identify a reliable caller, so
  this does not prove which object or teardown path supplied the null.
- **Relevant lifecycle evidence:** during the join the host reported a
  connected remote `BendDefaultPlayerController_C_1`; the join trace also
  recorded its `AmbientSpawnGenerator_C_1` BeginPlay. The remote controller
  was removed from the host's `PlayerControllerList` during disconnect. The
  existing `NetPossessTick` searches for a generator retaining that
  controller only while `g_possessedPawns` is nonempty; this run never used
  `net-possess`, so that cleanup path was inactive. This is a plausible
  host-fault cause, not a confirmed one.
- **Guest chronology:** `net-disconnect` logged that it shut down the
  `SteamNetDriver` and kept the existing world. The next snapshot, before
  the generic cleanup's `main-menu` request, had `pawn=false`, `black=true`
  and `world.valid=false`. Therefore the guest's black screen is caused by
  disconnect/travel handling, not by the later menu-cleanup request.
- **Bounded test:** `native-disconnect-cleanup` tested the proposed reaper
  and independently checked guest-world state and 50 s of host survival;
  results are recorded below. Native two-PC validation remains blocked until
  guest leave/title return and host survival are safe.

### Native disconnect cleanup (2026-12-13, one PC, two games over Steam)

- **Hypothesis:** reap the ambient generator linked to any departed remote
  controller, including when no `net-possess` pawn was created; independently
  verify the guest world after disconnect and host survival.
- **Setup:** isolated lab clones, different Steam users, build 19221447,
  scenario `native-disconnect-cleanup`, ASI SHA-256
  `93d1588c4e8f0e750e2680e0539e9b38b494e4bde5e25d5c18a8182a2438afd4`.
  Run archive: `native-disconnect-cleanup-20261213T211034`.
- **Observed:**
  - Native join and level merge passed. Each game suppressed one connected
    ambient loading request. The guest saw the host's Deacon proxy.
  - After disconnect, the host reaped one departed controller's ambient
    generator (`generators=1 reaped=1`). The guest's post-disconnect snapshot
    passed with `world.valid=True black=False`. The host remained in gameplay
    for 50 s.
  - These checks support the host cleanup hypothesis but do not prove that
    reaping caused host survival. The guest-world assertion was a bounded
    snapshot, not evidence that the world remained valid through title return.
- **Cleanup failure:** during scenario cleanup, the debug `main-menu` request
  invoked `BendGameMode.GoToMainMenu`. The guest log then recorded `local
  pawn: none`; the game did not reach a verified title menu and its screen
  remained black. A normal Alt+F4 window-close request was sent afterward.
  Both lab instances were later confirmed stopped and lab preflight was IDLE,
  but clean process exit was not verified. The guest clone remains retained;
  post-exit guest-save hashes were not checked. The host's own post-exit save
  check passed.
- **Result:** the scenario verdict is gameplay **FAIL**, shutdown
  **UNVERIFIED**. Host survival after the tested cleanup and the guest's
  immediate post-disconnect world check passed; safe guest leave/title return,
  clean shutdown, and guest post-exit save integrity remain unresolved. This
  is a one-PC result, not a two-PC or campaign-readiness result. Do not repeat
  the scenario without a new, bounded hypothesis.

### Evidence review and roadmap rewrite (2026-12-13, offline, no live run)

- **Scope:** read the roadmap, the handoff and this log, and the code
  around the open faults. No game was started.
- **Observed in code:**
  - `SharedEnemy` and `ParkedPawn` apply the corrected pool rule only with
    `[Research] PawnEnemies=1`; without it a living pawn with no controller
    is still skipped. Normal play therefore still has the rule that the
    2026-11-07 entry names as the most likely cause of the 2026-11-06
    two-PC gap.
  - `HookedProcessEvent` forwards calls from any thread other than the
    first caller's straight to the engine, so `BlockGuestMissionStart` and
    `ObserveSaveEvent` (the two horde-display fault sites) run on one
    thread only. Neither calls the engine between `find` and `emplace`.
- **Derived:** a data race or re-entrancy on those two caches is unlikely;
  the invalid nodes point to memory corruption from elsewhere. Not tested.
  Candidates listed in roadmap item 3 are hypotheses only.
- **Unknown:** the corruption source; whether it needs the crowd display,
  a connected guest, or only the debug-session teardown amid a horde.
- **Changes to the plan:** the roadmap now measures progress by levels L0
  to L4, lists the open crashes as C1 to C5, puts the two-PC baseline and
  natural enemies first, and treats native replication as a budgeted spike
  (three runs, one gate) instead of the long-term architecture. That last
  point reverses the direction recorded earlier the same day; the owner
  confirmed it.

### Two-PC Steam baseline, second session with debug tools (2026-12-13, two PCs, Steam)

- **Build:** working tree on `6068e74`, ASI SHA-256
  `93d1588c4e8f0e750e2680e0539e9b38b494e4bde5e25d5c18a8182a2438afd4`,
  protocol v16, game build 19221447.
- **Setup:** host on a Steam Deck (game mode), guest on a Linux/Proton
  desktop PC, two Steam accounts. `twopc prep` label `20261213c-steam`,
  then an INI with only `DebugTools=1` on both. Driven over ssh by a
  scripted agent with uinput keys, screenshots, debug commands and logs.
- **Hypothesis:** the lab-proven features also work on two PCs: flashlight
  mirroring, debug enemies with guest hits, modal tutorial pause, guest
  leave and rejoin, and the guest's own save afterwards. A FAIL would move
  that feature ahead of the natural-enemy work.
- **Result, per step:**
  - Menu join, host-save transfer, both avatars, equal story hash: **PASS**.
    7,441,311 bytes in 47.7 s (second join 46.1 s), 0 `send failed` lines on
    either PC. The guest loaded the host save from its title menu without
    further input.
  - Flashlight host to guest: **PASS** by state (host `flashlight.on` 1 then
    0; guest `avatar.light` 1 then 0 with `partner flashlight` log lines).
    No screenshot of the lit beam.
  - Flashlight guest to host: **NOT TESTED**. Gameplay keys injected on the
    guest (`f`, `w`) had no effect on its pawn, while `esc` opened its pause
    menu. Cause unknown: input injection on that desktop or the plugin.
  - Debug enemies: **PASS**. Host `spawn-pack`; the guest had 8 replicas
    within about 8 s. Two guest `hit-enemy` calls reached the host
    (`partner shot hit ... for 25.0: health 160.0 -> 141.2`, then
    `-> 122.5`; the health drop was 18.8 per hit).
  - Enemy death on the guest: **NOT CONFIRMED**. After the host's
    `kill-owned-enemy` the host listed 1 dead, the guest snapshot still
    counted 8 replicas and logged no death; the screenshot was unclear.
  - Modal tutorial pause: **PASS**. The host's horde tutorial mirrored to
    the guest and both reported `paused=1`. After the host alone dismissed
    it both stayed paused and the guest still showed it; after the guest
    dismissed it both reported `paused=0`. Opened and closed with debug
    commands, not a natural mission trigger.
  - Leave: **PASS**. Guest `leave-session` sent the goodbye and returned to
    its title; the host stayed in gameplay with `connected:false`.
  - Rejoin through the menu: **PASS**. A full transfer ran again; about
    61 s from the join key to the loaded world; equal story hash, sandbox
    active.
  - Guest's own save in a later game start: **PASS**. No session, sandbox
    in passthrough, no load failure. Its story hash equals the host's, so
    this run cannot show a hash difference; position and gear differed.
  - Menu quit on both and `twopc restore`: **PASS** (57 and 85 save files,
    ASI and INI match the backup).
- **Not run:** shared sleep, story catch-up after a host save, crash
  recovery (killing a game on a real install is not allowed).
- **Observed, other:**
  - The guest snapshot reported `titleMenu:true` during joined gameplay
    (false on its own save). The field only says the title widget object is
    still live; no gameplay code reads it.
  - Host tick: 34 updates/s, mean 6.5 ms, peak 125 ms; pose 106 packets/s
    sent, 81 kB/s, 0 rejected. Guest enemy stream: 480 applies/s, 0
    rejected.
  - A mis-timed key loaded the guest's own save once between leave and
    rejoin; it was not saved, and the restore hashes matched.
  - The host showed the stock title logo: `prep` does not install the
    branding pak.
- **Derived:** join, transfer, flashlight in one direction, debug enemies
  with guest hits, the tutorial barrier, leave and rejoin work on two PCs at
  the `two-PC` QA level. The guest-input problem blocks any key-driven guest
  check on that PC until it is explained.
- **Unknown:** why guest gameplay keys had no effect; whether a dead pose
  replica is shown or removed on the guest; sleep; catch-up.
- **Cleanup:** both PCs restored and verified; post-test logs and saves are
  in each PC's `~/TheysGone-backup-20261213c-steam/after/`.

### Horde-display host fault: cause found and fixed (2026-12-13, one PC, two games, LAN, and offline)

- **Hypothesis 1:** a build that puts every plugin allocation on its own
  guard page (`COOP_GUARD_ALLOC=1 bash build.sh`) makes the bad write or
  stale read fault at its source instead of in a later lookup. If the fault
  stays in the plugin's hash maps, the plugin's own heap use is wrong; if it
  moves, something else touches freed plugin memory.
- **Run 1** `horde-display-20261213T225948`, guard build ASI SHA-256
  `ebcbdb9aaff371192a7b9ce8cf6b1b30ed9a17cde052550caefe20123f068d48`,
  `[Research] CrowdDisplay=1`: gameplay **FAIL**, shutdown UNVERIFIED. All
  horde checks passed (125 host crowd components, 120 matched positions,
  7.5 cm). 0.8 s after the host's debug session ended the host faulted at
  `DaysGone.exe+0x5322ef` (read `0x35e260ff4`), with only game frames on the
  stack. The plugin's maps were not involved this time.
- **Offline analysis (build 19221447):**
  - `exe+0x5322ef` is `movzx edx, word ptr [rcx]` in a function
    (`exe+0x532290`) that walks a global registry (`[exe+0x4aa3228]`) of
    *pointers to crowd handles* and reads and rewrites each one. Its only
    caller is the crowd member swap-remove (`exe+0x4f7690`), reached from
    the game's own crowd update (`exe+0x4f4c30`, source string
    `...\Crowd\CharacterStateAndLocomotion\physSwarmTestPlatform.cpp`).
  - A crowd handle is 16 bits: the low 15 bits are the member index
    (`0x7fff` invalid) and bit 15 means "my address is registered".
    `exe+0x4f6990` registers a handle's address; `exe+0x4fd120` is the
    handle's destructor and unregisters it.
  - The reflected native `GetCrowdMemberHandle` (`exe+0x138e470`) registers
    the address of its `ReturnValue`, which lives in the caller's parameter
    frame. The plugin's `Call` freed that frame without running the
    destructor, so every call left a registry entry pointing at freed
    plugin memory: up to 256 per snapshot, twice a second, plus each
    `wake-horde members` probe.
  - The faulting address is a 16-byte block at the end of a guard page plus
    4, exactly where `ReturnValue` sits in that frame.
- **Derived:** nothing walked the registry while the host was invulnerable.
  Once members died, each removal read and rewrote those stale addresses.
  In the two 2026-12-07 runs the freed blocks had been reused, which
  explains invalid nodes in two unrelated plugin maps. The earlier `horde`
  scenarios left far fewer stale entries (one probe pass each); whether
  they corrupted memory silently is unknown.
- **Fix:** `ue::CrowdMemberHandle` reads the handle and then calls the
  game's destructor on the frame slot (`exe+0x4fd120`, prologue-checked;
  without a match the native is not called at all). All three call sites
  use it. The fault log now also prints `rbx`, `rsi`, `rdi`, `rbp`, `rsp`.
- **Run 2** `horde-display-20261213T231332`, guard build with the fix: no
  verdict. The guest stalled about 7 s in its first-gameplay discovery
  dump (the guard allocator is slow), the host timed it out and the session
  ended before the horde. A guard-build artifact, not a plugin result.
- **Hypothesis 2:** with the fix on the normal build the host survives the
  end of its debug session amid the horde; before the fix it faulted within
  1 s in 3 of 3 runs.
- **Run 3** `horde-display-20261213T232909`, normal build ASI SHA-256
  `1ffd910508230eb32740de5bae7767a1e5caeddbffde1a6fdda0e5c0470c5419`:
  gameplay **INCOMPLETE** (24 PASS, 0 FAIL, 2 visual/combat SKIP), shutdown
  KNOWN. 120 host members, 120 matched guest positions within 7.7 cm, guest
  update peak 11.9 ms, host sampling peak 6.0 ms. No fault line in the host
  log; the host ran 75 s after its debug session ended, took 279 logged
  stand-in hits and swings, and quit through its menu (the known lab
  shutdown SIGSEGV followed). Guest saves and the base copy unchanged.
- **Unknown:** one passing run does not prove the absence of other stale
  registrations. `IsCrowdMemberAlive` and `GetCrowdMemberTransform` copy
  their handle argument into locals; whether every copy is released was not
  fully traced. Horde animation, combat and damage safety remain untested.
- **Cleanup:** retained clones of all three runs were moved, intact, to
  `~/TheysGone-lab/archive/retained-horde-display-{host,guest}-<run>/`; so
  were the two clones left by `native-disconnect-cleanup-20261213T211034`,
  which had blocked the first start. Preflight was IDLE between runs.

### Host fault at exe+0x2b954fe: offline analysis and readiness guard (2026-12-13, offline, build 19221447)

- **Occurrences:** exactly two in the lab archive, `coop-20261201T111300`
  and `coop-20261201T185857`, both `read 0x1c0`, both 1.1 to 1.2 s after
  the last of about 14 enemy-replica mesh rebuilds. Neither log has
  register values (the fault line did not print them then) or a dump.
- **Observed in the disassembly:**
  - The fault is `mov eax, [rcx]` in a loop that copies 64-byte bone
    matrices into a per-chunk skinning buffer (function
    `exe+0x2b94c50`, a vtable slot called from the skinned component's
    render-data update at `exe+0x27f69ce`). `rcx = base + boneIndex * 64`;
    `0x1c0` is bone index 7 on a null base. There is no null check.
  - The base is the data pointer of a matrix array at `+0x10` of the
    freshly built dynamic-data object. `exe+0x2b74350` sizes that array
    only from the component's own `SkeletalMesh` (component `+0x688`): the
    count at mesh `+0x2d8`. With a count of 0 the array stays null and
    nothing returns early.
  - Mesh `+0x2d0/+0x2d8` is filled by one function, `exe+0x2afc420`, which
    takes the reference-skeleton bone count at mesh `+0x208` and inverts
    one matrix per bone. Its only caller is a `USkeletalMesh` virtual
    (`exe+0x2b0b380`) that first calls its parent and does LOD work.
- **Derived:** that array is the mesh's inverse reference matrices and the
  virtual is `PostLoad` (strong, not proven: the slot was not identified by
  name). The fault therefore needs a component whose mesh had no inverse
  reference matrices yet, which fits a mesh used before `PostLoad`
  finished. Both occurrences predate the 2026-12-04 asset-load guard
  (`a3ca447`), and no `coop` run has been made since, so there is no
  recurrence data either way. The engine clears `RF_NeedPostLoad` before
  it calls `PostLoad`, so that flag alone cannot prove the body finished.
- **Change:** `ue::IsFullyLoaded` now also requires, for a `SkeletalMesh`,
  a non-zero inverse-matrix count equal to the bone count, and logs
  `assets: ... has load flags clear but N inverse reference matrices` the
  first time a mesh fails only that test. That line is the discriminator:
  if it ever appears, the hypothesis is confirmed and the guard prevented
  the use.
- **Unknown:** which mesh it was; whether the array was empty because
  `PostLoad` had not run or was cleared later; why 1.1 s passed; the thread.
  The guest fault after a partial companion replica (GPU skin cache) may
  share this cause; that is not shown.
- **Not yet run:** the changed check has only been compiled and unit
  tested. If the two offsets were wrong, no mesh would ever count as
  loaded, so the first lab `coop` run must show avatars and replicas
  before this build goes to two PCs.

### Two-PC Steam session: guest keys and natural-pool enemies in both pipelines (2026-12-13, two PCs, Steam)

- **Build:** working tree on `6068e74`, ASI SHA-256
  `1ffd910508230eb32740de5bae7767a1e5caeddbffde1a6fdda0e5c0470c5419`
  (includes the crowd-handle release), protocol v16, game build 19221447.
- **Setup:** as the second session; `twopc prep` label `20261213d-steam`.
  Launch 1 with only `DebugTools=1`; launch 2 adds `[Research]
  PawnEnemies=1` on both PCs. One prep, one restore.
- **Hypotheses:**
  1. Injected gameplay keys work on the guest PC's own save. If they do,
     the joined-guest path is at fault, not the injection.
  2. Enemies the host takes from the game's own spawn pool
     (`spawn-horde 'arcade SwarmerPawn 10'`, then `escalate`) are shown on
     the guest in the default pipeline and as stand-ins with
     `PawnEnemies=1`, and no hit arrives from an enemy that is not shown. A
     FAIL in stand-in mode keeps the key from becoming the default.
- **Result, per step:**
  - Guest keys on its own save: **PASS**. `f` switched `flashlight.on` 0 to
    1; holding `w` 1.5 s moved the pawn about 510 units.
  - Guest keys while joined: **FAIL**. The same taps changed neither the
    flashlight nor the position; pause-menu keys (`esc`, arrows, `enter`)
    worked. `menu pause: native-menu=0 local=0 peer=0 managed=0`,
    `paused=0`; the title and main-menu widgets were still live but
    collapsed and not in the viewport. Guest-to-host flashlight: not run.
  - Pool enemies, default pipeline: **PASS with a visual defect**. Host
    streamed 10 then 13 Swarmers; the guest had 13 replicas with bodies
    next to the players, and received 20+ forwarded hits of 12 while they
    were visible. Several replica heads rendered with the engine's grey
    checkerboard material.
  - Pool enemies, `PawnEnemies=1`: **FAIL (visual)**. 13 stand-ins spawned
    (10 Swarmers, 3 ambient wolves at 57 m), `failed=0`, 6 forwarded hits.
    The guest screenshot shows only grey head-and-shoulder busts with no
    body, standing still. The host logged `swarmer_head_adam streams 159 of
    497 bones` for each: the pawn's main mesh is its head.
  - Enemy death on the guest: **inconclusive**. The host killed one owned
    enemy (`before=200 after=-400`, `(1 dead)`); the guest kept 13 replicas
    and logged no death. Twelve pool enemies left over from the previous
    step were still streamed, so the dead one could not be singled out.
  - Menu quit on both, twice, and `twopc restore`: **PASS** (57 and 85 save
    files, ASI and INI match the backup). No `fault:` line in any log.
- **Observed, other:**
  - `cleanup` does not remove `spawn-horde` enemies; they are not "owned".
  - Enemy traffic on the host: 431 kB/s with 13 pose-streamed enemies,
    about 17 kB/s with 13 stand-ins.
  - Guest stand-in spawn peaks: lookup 6.9 ms, spawn 8.9 ms, feed 34.7 ms
    in the first interval; frame peak 1.5 to 1.8 ms afterwards.
  - The guest was never moved and its health did not drop
    (`121.9 -> 121.9`), so hits were only seen on a standing, protected
    guest.
  - The host's "Fight or Flight" tutorial opened at the end of both
    launches and needed a held `e`.
  - When the guest quit to desktop, the host reloaded its own save and
    returned to its start position, in both launches. After a
    `leave-session` in the second session the host had stayed in place.
- **Derived:**
  - The guest-key failure is on the joined path, not the injection or that
    PC. A person played the guest on two PCs on 2026-11-06 (input device
    not recorded), so it may be limited to injected keys or to keyboard
    focus after a menu join.
  - A stand-in sets only the first streamed mesh on its pawn
    (`standin::Spawn`, `paths[0]`). For a pool Swarmer that is the head;
    its body parts are separate meshes, which the pose replica attaches
    and the stand-in does not. The lab's stand-in runs used debug-spawned
    enemies; whether those have one mesh was not checked.
  - Missing head materials affect both pipelines on this guest PC.
- **Unknown:** why joined keys fail; why head materials are missing on the
  guest; why stand-ins did not move although the host reported 139 motion
  packets a second; whether the host reload after a guest quit is intended.
- **Cleanup:** both PCs restored and verified; post-test files are in each
  PC's `~/TheysGone-backup-20261213d-steam/after/`.

### Mesh readiness guard: regression run (2026-12-14, one PC, two games, LAN)

- **Build:** working tree on `6068e74`, ASI SHA-256 prefix
  `00e9cfe04192e7ba`, protocol v16. `IsFullyLoaded` additionally requires a
  skeletal mesh's inverse reference matrices to match its bone count.
- **Hypothesis:** the stricter check does not hold back any mesh that is
  really loaded. Avatars or enemy replicas missing would mean the offsets
  are wrong.
- **Result:** `coop-20261214T001204`: gameplay **PASS**, shutdown
  UNVERIFIED (C5). Both avatars rendered, the guest showed 8 of 8 enemy
  replicas, and the reload and teleport steps passed. No `fault:` line in
  either log. The `inverse reference matrices` marker never appeared, so no
  mesh was seen with cleared load flags and missing matrices.
- **Derived:** the guard is safe to ship in test builds. It says nothing
  yet about C1: the state it guards against did not occur in this run.

### Enemy looks and materials: lab runs with pool-spawned Swarmers (2026-12-14, one PC, two games, LAN)

- **Change under test** (ASI SHA-256 prefix `87992926d77e34e7`; enemy event
  datagram version 2):
  - The owner sends materials for every pose-streamed enemy, not only
    companions (three times at 2 s, then every 15 s).
  - New enemy event `Look`: the owner sends the look asset of the pawn's
    mesh (`SkeletalMeshComponent.Look`); the receiver calls `SetLook` on
    the stand-in's mesh. A pawn spawned from its class alone has only its
    main mesh, which for a Swarmer is the head.
- **Scenario:** new `pool-enemies`: host `spawn-horde 'arcade SwarmerPawn
  10'` and `escalate`, checks from logs, screenshots for a human verdict,
  and a W-key walk on both games.
- **Hypothesis:** the guest applies the owner's materials (default) or
  look (`PawnEnemies=1`) to every pool Swarmer, with no fault. The
  screenshots show whole, textured enemies.
- **Runs:** eight, each after a change to the scenario or build:
  `pool-enemies-20261214T002255`, `T003452`, `T004326`, `T005243`,
  `T010135`, `T011113`, `T012004`, `T013045`.
- **Observed:**
  - Default pipeline (4 runs): `enemy replica materials applied` for 10 to
    13 replicas, 4 meshes each. No `fault:` line.
  - `PawnEnemies=1` (4 runs): `look ... swarmer_adam_buttonedshirt set` for
    10 of 10 Swarmer stand-ins in each. Two wolf stand-ins have no look.
    No `fault:` line.
  - Guest W key after a menu join: moved about 520 cm in 7 of 8 runs, 75 cm
    in one. Host: 446 to 520 cm in all 8.
  - Without `escalate` the pool Swarmers left the stream 4 s after
    spawning (`streaming 10` then `streaming 0`).
  - **Screenshots: no verdict.** In five runs no enemy was in view. In two
    a debug helper that placed the guest by a replica dropped it through a
    slope; the helper was removed. One of those frames shows a stand-in
    with a body and clothes, falling with the guest.
- **Derived:** both fixes run without faults and reach every Swarmer. That
  they look right is not shown. The lab's camera cannot be aimed at the
  enemies with the present tools, so the visual check goes to two PCs,
  where the same spot had them in view.
- **Derived:** the lab guest moves with its own keys after a menu join, so
  the two-PC key failure is not a general property of the join path.
- **Unknown:** the one 75 cm walk.

### Two-PC Steam session: enemy looks and materials (2026-12-14, two PCs, Steam)

- **Build:** ASI SHA-256 prefix `87992926d77e34e7`, protocol v16, enemy
  event datagram version 2. `twopc prep` label `20261214e-steam`; setup as
  the earlier sessions. Launch 1 `DebugTools=1`; launch 2 adds
  `[Research] PawnEnemies=1`.
- **Hypotheses:** H1 pool Swarmers on the guest have textured heads in the
  default pipeline. H2 stand-ins have whole clothed bodies and move. H3 one
  mouse click in the guest's window makes its gameplay keys work.
- **Result:**
  - H1: **PARTIAL**. 22 `enemy replica materials applied` lines; 12
    replicas. The first guest screenshot (about 15 s after the spawn) shows
    only textured heads; the second (about 30 s) shows about six textured
    enemies and one grey checkerboard head.
  - H2: **PASS**. 13 stand-ins, 13 `look ... set` lines. Three guest
    screenshots (about 15, 30 and 45 s) show whole Swarmers in shirts and
    jeans, running down the slope and changing pose between frames. No
    busts, no checkerboard.
  - H3: **NOT RUN**. The two-PC tools have no mouse click. Without one the
    keys again did nothing while joined.
  - Menu quit on both, twice, and `twopc restore`: **PASS** (57 and 85 save
    files, ASI and INI match the backup). No `fault:` line in any log.
- **Observed, other:** every stand-in got the same look,
  `swarmer_adam_buttonedshirt`, while the host's own Swarmers in the
  default run wore different clothes. The guest's `motions` counter reads
  0.0/s because it counts sent packets; the host sent about 142 a second.
- **Derived:** pawn stand-ins now render and move correctly for pool
  Swarmers on two PCs. The default pipeline's materials reach most replicas;
  a replica rebuilt on the guest loses its list and waited up to 15 s for
  the repeat. The repeat is now 5 s (built, not run).
- **Unknown:** whether the host's Swarmers really share one look asset with
  variation applied on top, or the `Look` property is not the one in use;
  guest hits were not counted in this session.
- **Cleanup:** both PCs restored and verified by `status both`.

### Two-PC Steam session: guest keys after a click, grey heads, crash tests (2026-12-14, two PCs, Steam)

- **Build:** ASI SHA-256 prefix `a6a6f861c1f6dd02` (material repeat 5 s),
  protocol v16. `twopc prep` label `20261214f-steam`, `DebugTools=1`, one
  launch, default enemy pipeline.
- **Hypotheses:** H1 a mouse click in the guest's window makes injected
  gameplay keys work while joined. H2 with the 5 s material repeat no grey
  head remains 30 s after the spawn. H3 after the guest is killed the host
  plays on and the guest can rejoin. H4 after the host is killed the guest
  leaves the session without a stuck screen.
- **Result:**
  - H1: **FAIL**. The guest's position was identical in three snapshots:
    before, after `w:1500`, and after `click sleep:500 w:1500`. The click
    did nothing visible. Pointer focus is not the cause.
  - H2: **FAIL**. Grey heads in every guest screenshot (about 15, 35 and
    50 s after the spawn, two to three each; one more at about 90 s). 53
    `enemy replica materials applied` lines, of which 7 say 1 mesh, 4 say
    2, 7 say 3 and 35 say 4. So the repeat interval is not the cause.
  - Enemy death on the guest: **not observed**. About 15 `hit-enemy`
    commands lowered health on the host (`66.2 -> 47.5`); none died.
  - H3, H4: **NOT RUN**. The new `twopc kill` printed "killed" while the
    game kept running on both PCs: it and the `running` check matched only
    the Linux-path launch wrappers, not the game's own process. After it,
    `status` said "not running" for a live game. Both games were then quit
    through the menu before the restore.
  - Menu quit and `twopc restore`: **PASS** (57 and 85 save files, ASI and
    INI match the backup). No `fault:` line in either log.
- **Observed, other:** after the wrappers on the guest were killed the host
  logged 3109 `steam: send failed (result 25)` lines, lost its local pawn
  and got a new one 7 s later (a save reload), with no peer-lost line. One
  guest screenshot shows a plaid shirt mesh stretched across most of the
  screen next to the replicas. With `debug end` god mode went off and the
  guest's health fell from 86 to 14 under 12 Swarmers.
- **Correction to the previous entry:** in that session 10 stand-ins got
  `swarmer_adam_buttonedshirt` (the 10 debug-spawned ones) and three others
  got three different looks; "every stand-in" was wrong.
- **Derived:** "materials applied" is logged when nothing is still loading,
  even if a mesh has no list from the owner or a slot has no asset path, so
  it does not show that a head was textured.
- **Unknown:** why some heads stay grey; why joined keys fail on this
  guest PC; what the game's own process command line looks like under
  Proton (assumed: a Windows path with backslashes); whether the host's
  reload was caused by the half-killed guest.
- **Changes after the run (build `2895c7d5d0159b7c`, not run):** the
  process pattern accepts both path separators and `status` prints the
  matched process names; the guest logs each replica mesh left on default
  materials and the owner logs each slot it cannot name; a hit on the
  partner stand-in logs the attacker from `LastHitBy`; a look that changes
  after the stand-in spawned is applied.
- **Cleanup:** both PCs restored and verified by `status both`.

### Grey enemy heads: cause found in the lab (2026-12-14, one PC, two games, LAN)

- **Scope:** four `pool-enemies` runs, default pipeline, each with one new
  log and one hypothesis: `20261214T095637` (build `2895c7d5d0159b7c`),
  `T100755` (`6f24761aa3c0e96a`), `T101712` (`30470825b1890bc6`), `T102735`
  (`0e810f61137a3aae`). All four: gameplay PASS, no `fault:` line. A fifth
  start (`T102714`) failed before any game ran: the retained clones had
  not been archived.
- **Run 1, hypothesis: a grey mesh has no material list or an unnamed
  slot.** Observed: the guest named only
  `swarmer_up_buttoned_shirt ... (listed, 1 unnamed slots)`, four times; no
  head. Derived: shirt material paths such as
  `.../mi_swarmer_buttonup_ls_horizontalstripes_03.<same>` pass the 119
  characters a slot holds and were dropped.
- **Run 2, hypothesis: head materials carry runtime texture or vector
  parameters.** Refuted: every slot of every streamed Swarmer mesh is a
  `MaterialInstanceDynamic` with an asset parent, 0 vectors, 0 textures and
  7 to 9 scalars. Ten debug-spawned Swarmers share one look and one head
  mesh but wear seven different shirt materials, so clothing variety comes
  from materials, not looks.
- **Run 3, hypothesis: the scalars matter.** Observed names:
  `Tint LUT Index Offset`, `LUT Index Offset`, `ColorIndexChoice`,
  `Mask Switcher (Color Overlay)`, four
  `Fabric N  Randomize Pattern/Color Choice (1,2,3,4)` and `HC_ON`, with
  values that differ per enemy (LUT offsets from -600 to 858). `DMMT`
  carried two scalars per slot with names under 16 characters and no
  spaces, so only `HC_ON` travelled.
- **Derived:** the guest built each instance with the asset's default
  colour values. That this is what renders a head grey is **not yet seen**;
  the lab camera has no enemy in view.
- **Fix (build `0e810f61137a3aae`):** material paths travel compact
  (`DMMT` version 2) and a new `DMSC` datagram carries the full scalar set
  of a mesh's slots. Run 4 with it: 14 `materials applied` lines, no
  rejected datagram reported, no fault.
- **Debug walk:** run 4 also sent `net-walk` to the joined guest: it moved
  from (-30169 -206628) to (-30468 -207542), about 960 cm in 3 s; the
  scenario check passed with 1038 cm between its two snapshots.
- **Fifth run, `T110717`:** the scenario teleported the guest to the host
  before the screenshots (PASS, no fault). Both guest shots still show no
  enemy and no host avatar. The lab gives no visual verdict on enemies in
  two attempts (camera move, teleport); that check stays on two PCs.
- **Hits on the partner stand-in:** none occurred in these runs, so the
  `LastHitBy` attribution is still untested.
- **Unknown:** whether stand-ins (`PawnEnemies=1`) need the same materials;
  two `no list from the owner` lines in run 4 (shirt, dismember mesh) that
  may be lists that had not arrived yet.

### Two-PC Steam session, roles swapped: crash recovery, debug walk, guest keys (2026-12-14, two PCs, Steam)

- **Build:** ASI SHA-256 prefix `0e810f61137a3aae`, protocol v16, `DMMT`
  version 2 and the new `DMSC`. `twopc prep` label `20261214g-steam`,
  `DebugTools=1`. The desktop PC hosted and the Steam Deck joined, the
  reverse of every earlier session. Each crash test needed a relaunch, so
  only the last launch's log was saved; earlier numbers were read live.
- **Hypotheses:** G0 the process pattern now matches the game itself. G1
  injected gameplay keys work on the Deck as a joined guest. G2 `net-walk`
  moves a joined guest. G3 no grey head with full scalar sets. G4 after
  the guest is killed the host plays on and the guest can rejoin. G5 after
  the host is killed the guest leaves by itself and the pair can reconnect.
- **Result:**
  - G0: **PASS**. `status` listed `DaysGone.exe` among the matched
    processes on both PCs.
  - G1: **FAIL**. `w:1500` on the joined Deck: position identical before
    and after. So injected gameplay keys fail for a joined guest on both
    PCs; it is not specific to the desktop.
  - G2: **PASS**. Guest log `net-walk: 108 steps ... (-30007 -206127) ->
    (-30309 -207054)`, about 975 cm; snapshots 1105 cm apart. On the host's
    screen the guest's avatar moved from just ahead of the host to farther
    up the slope.
  - G3: **NOT CONFIRMED**. No enemy was in view in any of nine shots; only
    one to four enemies were streamed at this host's save position.
  - G4 guest crash: **PASS**. After `twopc kill guest` (log frozen, not
    running): host `avatar: pose stream stale` after 1 s, `session event:
    <partner> disconnected` after 5 s, partner marker hidden, partner
    stand-in removed. No `send failed`, no `local pawn: none`: the host
    kept playing and did not reload. The guest relaunched, rejoined through
    the menu and loaded the host's progress; both snapshots connected.
  - G5 host crash: **PASS**. Guest log 3 s after the kill: `steam: the
    host left lobby ...; the session has ended`, `session: guest session
    ended (host ended, ...)`, then 10 s later `session: returning to the
    main menu (BendGameMode.GoToMainMenu)`. Screenshots at 20 s and 60 s:
    title screen. The host relaunched, Continue loaded its save, the guest
    rejoined; both snapshots connected.
  - Menu quit and `twopc restore`: **PASS** (85 and 57 save files, ASI and
    INI match the backup). No `fault:` line in the saved logs.
- **Observed, other:** the guest log had `keeps default materials (no list
  from the owner)` lines for head, body, shirt, trouser and dismember
  meshes and one `(listed, 1 unnamed slots)` for `swarmer_female_body_full`.
  Twice the operator pressed Enter on the wrong title-menu row and the
  guest loaded its own save and hosted briefly; it then quit to the title
  and joined. The Deck's saves matched their backup at restore.
- **Derived:** the host reload seen in session F came from the half-killed
  guest (wrappers dead, game alive), not from a guest that is really gone.
- **Unknown:** why injected keys fail for a joined guest over Steam when
  the lab guest (LAN, the lab's own key injection) walks; whether the `no
  list` lines are final states or lists that had not arrived yet; grey
  heads on two PCs with this build.
- **Cleanup:** both PCs restored and verified by `status both`.

### Two-PC Steam session: grey heads persist; Steam refuses the pose stream (2026-12-14, two PCs, Steam)

- **Build:** ASI SHA-256 prefix `0e810f61137a3aae`. `twopc prep` label
  `20261214h-steam`, `DebugTools=1`, default enemy pipeline, the Deck
  hosting. The owner was at both PCs during the run and moved each player
  by hand.
- **Hypotheses:** H1 with full scalar sets no enemy head is grey on the
  guest. H2 a killed enemy is seen dead on the guest. H3 each hit on the
  partner stand-in names its attacker. H4 the joined guest reports
  movement input as ignored.
- **Result:**
  - H1: **FAIL**. Guest shots: five grey heads of about seven enemies at
    18 s, three of six at 31 s, none of five at 56 s, then two to three
    pale smooth heads in four later shots. Host shots: all textured, shirts
    varied. Guest log: 79 `materials applied` lines and 86 `keeps default
    materials (no list from the owner)` lines (shirt 41, dismember mesh 27,
    jeans 14, head 4), from 6 s after the spawn until the end.
  - H2: **NOT CONFIRMED**. Forty `hit-enemy` commands killed two Swarmers
    on the host (`160 -> -8.8` twice). No body, frozen replica or death
    line was identified on the guest.
  - H3: **NOT RUN as planned**. No `partner stand-in took` line at all. 33
    `SwarmerPawn_C_N swung at the partner from N cm; forwarded 12` lines:
    the swing path, which names the attacker, carried all the damage. The
    host then died or reloaded 14 s after god mode went off.
  - H4: **refuted**. `net-walk step` lines read `IsMoveInputIgnored=false`;
    the debug walk moved the guest 1050 cm; `w:1500` right after moved it
    0 cm.
  - Owner, by hand during this session: W on the joined guest's real
    keyboard moved the guest, and the stick moved the host on the Deck.
  - Menu quit and `twopc restore`: **PASS** (57 and 85 save files). No
    `fault:` line.
- **Derived from the host logs of this and earlier sessions:** the host
  logged 6411 `steam: send failed (result 25)` lines, 53,007 refused sends
  in four minutes, all after the spawn. `perf: enemies streamed=12 ...
  sent=442-488 pkt/s 281-390 kB/s`. Every earlier default-pipeline launch
  with pool enemies shows the same (17,127, 37,482 and 62,093 refused
  sends); both `PawnEnemies=1` launches show none, at `18 kB/s` for 13
  enemies. So over Steam the pose stream for a dozen enemies passes what
  Steam accepts, and datagrams, material lists among them, are dropped.
  The 3109 `send failed` lines of session F had this cause, not the kill.
- **Conclusion:** injected keys failing is a limit of the key tool, not of
  the mod. Grey heads on pose replicas are mainly lost datagrams; more
  material work on pose replicas does not fix that. Pawn stand-ins do not
  have the load.
- **Other:** a "Fight or flight" tutorial popup froze the host until
  `close-tutorial`; the `(N dead)` counter went from 2 back to 1.
- **Unknown:** how a death looks on the guest in either pipeline; the
  exact Steam limit (result 25 is "limit exceeded").
- **Changes after the run (build `6a47dbbb56c2fa67`, not run):** material
  lists and scalar sets also go to acknowledged stand-ins (three times at
  2 s, then every 15 s) and are applied to the stand-in's own mesh
  components after its look is set.
- **Cleanup:** both PCs restored and verified by `status both`.

### Stand-ins with the owner's materials: lab regression (2026-12-14, one PC, two games, LAN)

- **Run:** `pool-enemies --config Research.PawnEnemies=1`,
  `20261214T113108`, build `6a47dbbb56c2fa67`.
- **Hypothesis:** each Swarmer stand-in takes the owner's material lists
  and scalar sets after its look is set, with no fault.
- **Result:** gameplay **PASS**, shutdown KNOWN (the lab's Steam-thread
  exit crash). 12 stand-ins, 12 looks set, 12 `enemy stand-in materials
  applied` lines, no `fault:` line. The guest walked 523 cm with W and
  1044 cm by `net-walk`; `teleport` to the host passed.
- **Not shown:** how the stand-ins look. The lab camera has no enemy in
  view; that check is on two PCs.

### Two-PC Steam session: stand-ins dressed as the owner's enemies (2026-12-14, two PCs, Steam)

- **Build:** ASI SHA-256 prefix `6a47dbbb56c2fa67`. `twopc prep` label
  `20261214i-steam`; `DebugTools=1` and `[Research] PawnEnemies=1` on both
  PCs; the Deck hosting; one launch.
- **Hypotheses:** I1 every stand-in on the guest has a whole body, a
  textured head and clothing that varies as on the host, and the host logs
  no refused send. I2 a killed enemy is seen dead on the guest. I3 every
  hit on the guest comes from a named, streamed enemy.
- **Result:**
  - I1: **PASS**. Four guest shots (14, 27, 37 and 63 s after the spawn),
    three to five enemies in each: no grey head, no bodiless or
    checkerboard enemy; teal plaid, red plaid, dark and torn grey shirts;
    poses change between shots. Host shots show eight to ten enemies with
    the same kinds of shirts. Guest log: 10 `is a SwarmerPawn_C`, 10 `look
    ... set`, 43 `stand-in materials applied`. Host log: 0 `steam: send
    failed`; `perf: enemies streamed=13 ... 18.0 kB/s`.
  - I2: **NOT CONFIRMED**. Forty `hit-enemy` commands killed one Swarmer
    (`health 10.0 -> -8.8`, the host got its ear). The guest logged
    `stand-in 9 died; showing the owner's corpse` 28 ms later. No body on
    the ground could be identified in two guest shots; no stand-in stood
    frozen.
  - I3: **PASS**. With only the guest damageable for 24 s, its health fell
    from 121.875 to 73.875 (48). The host logged four `SwarmerPawn_C_N
    swung at the partner from N cm; forwarded 12` lines (4 x 12 = 48), each
    naming a streamed enemy, and no `partner stand-in took` line.
  - Menu quit and `twopc restore`: **PASS** (57 and 85 save files). No
    `fault:` line.
- **Observed, other:** 62 `keeps default materials (no list from the
  owner)` lines on the guest, 40 of them for `swarmer_body_standard`, a
  mesh the owner does not list; the shots show nothing untextured.
- **Derived:** in this pipeline every point of guest damage in the test
  had a visible, named attacker.
- **Unknown:** what a dead stand-in looks like on the guest; natural
  (not debug-spawned) swarms in this pipeline on two PCs.
- **Cleanup:** both PCs restored and verified by `status both`.

### Stand-ins as the default: `coop` regression (2026-12-14, one PC, two games, LAN)

- **Change:** `[Research] PawnEnemies` now defaults to 1; `=0` on either
  side falls back to pose replicas. No research key was set in these runs.
- **Run 1, `coop-20261214T115346`, build `ef9ac9eb1ba0a6fb`:** gameplay
  **FAIL** on one check, `both stay connected and alive at 800 m`. The
  guest's game reloaded its checkpoint 10.5 s after the guest arrived
  (`local pawn: none`, session time restored), which the scenario expects
  one walk later. The session held and every later check passed. No
  `fault:` line.
- **Hypothesis for the rerun:** the reload is the game's own play-area
  timing, not the new default; a second failure at the same check would
  mean a regression.
- **Run 2, `coop-20261214T120439`, build `e49aa288753a6aa9`** (the same
  code without the temporary per-slot material logging): gameplay
  **PASS**, shutdown KNOWN. Guest saw 8 of the host's 8 debug enemies; at
  800 m the host showed 14 of the guest's 14 enemies; the checkpoint
  reload came at the next walk. No `fault:` line.
- **Unknown:** what made the reload come early in run 1.

### Guest without god mode in a woken horde (2026-12-14, one PC, two games, LAN)

- **Question:** roadmap item 2, step 1. With stand-ins as the default, does
  every hit on a guest standing in a woken horde come from an enemy the
  guest shows?
- **Scenario:** new `horde-pawns`: later free-roam save, host in god mode
  wakes the Westfir horde (120 crowd members), the guest teleports to the
  host with god mode off until it has lost about 55 health. No research
  key.
- **Run 1, `horde-pawns-20261214T163854`, build `ed12007be60c6ab0`:**
  **FAIL.** The host streamed no horde enemy; the guest showed none. 95
  health-loss events on the partner stand-in (1.0 to 109.8, attacker not
  recorded), none forwarded; guest health 169 -> 169.
- **Finding:** every earlier `horde` run (old scan rule) streamed 5 to 8
  `HordeSwarmerPawn_C` with a `HordeSwarmerController_C`. The new default
  rule did not, so the default flip regressed them.
- **Run 2, `…T165145`, build `e6433499c3ad1b1a`** (scan diagnostic added):
  the host logged `parked pawn: HordeSwarmerPawn_C hidden controller
  HordeSwarmerController_C`, with neither pool flag set. Every ambient
  pool pawn logged `hidden … pooled`; the horde's own pool logged `hidden
  no controller`.
- **Change 1:** `ParkedPawn` no longer parks a pawn for being hidden when
  it has a controller; pool flags and a missing controller still park.
- **Run 3, `…T182430`, build `391e30c9232842cf`:** **FAIL.** Five horde
  pawns, a Screamer and a wolf became stand-ins on the guest. In the
  second after they entered the stream the host forwarded 24 health-loss
  events with no recorded attacker (15 to 20 each, about ten per second)
  and the guest died, twice. Three swings were forwarded by name.
- **Derived:** horde crowd members damage the partner stand-in directly
  and leave `LastHitBy` empty. The old guard let that damage through as
  soon as any streamed enemy targeted the stand-in. This is the shape of
  the 2026-11-06 two-PC failure and of the 2026-11-29 lab death.
- **Change 2:** health lost by the partner stand-in is forwarded only
  when the engine names a streamed enemy as the attacker, or when no
  attacker is recorded and a streamed non-freaker targets the stand-in.
  Freaker melee keeps arriving through the swing notify.
- **Run 4, `…T205908`, build `4dab5f5092af978d`:** hit check **PASS**: 7
  forwarded swings, 7 hits on the guest, all from stand-ins the guest
  already had, health 169 -> 85 (7 x 12), 37 crowd hits withheld. One
  check **FAIL**: at least 5 swings by streamed horde pawns were dropped as "not
  in the enemy stream".
- **Finding:** the swing gate required enemy info sent within 2 s, but
  an acknowledged stand-in gets info every 5 s.
- **Change 3:** the freshness window is the stand-in info interval plus
  2 s.
- **Run 5, `…T210904`, build `764cb9c81be1ce78`:** gameplay **PASS**,
  shutdown KNOWN. Five horde pawns shown as stand-ins; 8 forwarded
  swings, 8 hits on the guest, each from a stand-in it already had; no
  swing dropped; health 169 -> 73 (8 x 12); 15 crowd hits withheld.
- **Derived:** in the lab, a guest in a woken horde is now hurt only by
  horde pawns it shows. One passing run.
- **Not tested:** ranged damage from human enemies with the new
  forwarding rule (no lab scenario has an armed human shoot the guest's
  stand-in); two PCs; what the guest sees of the 120 crowd members
  (nothing: hordes are roadmap item 4).
- **Cleanup:** retained clones moved intact to
  `<archive>/retained-horde-pawns-{host,guest}-<run>`; saves unchanged in
  every run; no `fault:` line in any run.

### Two-PC Steam session: guest without god mode in a woken horde (2026-12-14, two PCs, Steam)

- **Hypothesis:** over Steam with default settings, the guest shows the
  woken horde's pawns as stand-ins, every hit on the guest is a named
  swing from one of them, and crowd hits stay withheld. A guest death, a
  hit without a shown attacker or no horde pawn in the stream would
  change the plan.
- **Setup:** session `20261214j-steam`, build `764cb9c81be1ce78`, Steam
  Deck host on its late free-roam save, desktop guest, INI `[Coop]
  DebugTools=1` only. Host in god mode woke the horde (60 members; the
  second generator call added none); the guest teleported in with god
  mode off and got it back at health 49.9.
- **Result: PASS.**
  - Host: one `streaming 7 local AI pawns`. Guest: 7 `stand-in N is a
    HordeSwarmerPawn_C`, 17 `stand-in materials applied`.
  - 30 host swings, all `forwarded 12` with an enemy id (six of the seven
    enemies); 30 `partner enemy hit you for 12.0` on the guest. None
    dropped, none without a controller.
  - Guest health 121.9 -> 37.9 in 12-point steps; the guest did not die.
  - 59 health-loss events on the partner stand-in (0.4 to 39.2, attacker
    not recorded): none forwarded.
  - 0 `steam: send failed` and no `fault:` line on either PC.
  - Guest screenshots (viewed): three to four horde Swarmers around the
    two avatars, whole and textured. Host screenshots: a crowd of 15 or
    more, most of which the guest does not see.
- **Deviations:** the host's world was paused behind the horde tutorial
  until held keys closed it; the first observation window therefore saw
  nothing and was repeated. The last `god-off` on the host returned
  `Send begin before using test tools`; the game was then quit and the
  saves restored.
- **Derived:** the lab result holds on two PCs: with default settings a
  guest in a woken horde is hurt only by enemies it shows.
- **Unknown:** what a dead stand-in looks like; the horde's crowd members
  remain invisible to the guest (roadmap item 4).
- **Cleanup:** menu quit; `restore` matched 57 and 85 save files, ASI and
  INI; `status both` shows the original ASI and no game running.

### Host objective and cutscene on the guest (2026-12-14, one PC, two games, LAN)

- **Owner decision:** the guest must see the host's mission objectives and
  cutscenes; the game's own UI is the accepted way to show them.
- **Scenario:** new `objective-text`: host on the later save, guest joined,
  host starts mission 56 (`PBC2`, *Don't Get Caught*) with
  `StartMissionFromID`.
- **Change:** new datagrams `DMOT` (the host's tracked objective as text,
  sent on change and every 5 s) and `DMCS` (the host's mission cinematic
  by name while it plays).
- **Ten runs** (`objective-text-20261214T221010` to `…T234634`). **Objectives:**
  - Run 1 **FAIL**: no text. A mission's objectives are `BendObjective`
    actors of the mission script (`GetAllObjectives`,
    `GetObjectiveNameText`), not job objectives.
  - Runs 2 and 3: host logged `tracked objective 'Don't Get Caught':
    Follow Skizzo`; the guest called the UI library's
    `AddObjectiveUnlocked` without error, but its screenshot showed
    nothing on the HUD.
  - Runs 4 to 6 **PASS**: the guest calls `DisplayNewObjective` on the
    HUD's `_Objectives` widget. Screenshot (viewed): "Follow Skizzo" with
    the "DON'T GET CAUGHT" tag top left, as on the host.
- **Cutscene, observed on the host:** `cin_PBC_hike_start` played for
  about 30 s. `GetCurrentCinematicLevel` names it, and
  `HandleOnMissionCinematicBegan`/`Ended(Message=<name>)` pass through
  ProcessEvent.
- **Cutscene on the guest, `[Research] GuestCutscenes=1`, three attempts,
  all without effect:**
  - `PreLoadCinematicLevelByID` then `PlayMissionCinematicByID(name,
    PBC2-MissionData)`: both calls returned, no cinematic became active.
  - Eight seconds later the guest had one Matinee actor in the world (a
    generic fade), none from the cinematic's level, so there was nothing
    to hand to `RequestCinematicToStart`.
  - Forcing the level in by name, as the mission weather level is: the
    guest's world has no streaming level named `cin_PBC_hike_start`.
- **Derived:** the mission registers its cinematic levels itself; a game
  that does not run the mission has none of them. Native playback on the
  guest is stopped here after three approaches.
- **Fallback:** a notice shown at the start was gone 12 s into the
  cutscene (screenshot). The guest's objective tracker is now given "The
  host is watching a cutscene", then the host's objective again (log
  lines in runs 8 and 9).
- **How long the tracker shows it (runs 8 and 9, screenshots):** the text
  is on screen during the tracker's new-objective animation. Twelve
  seconds later run 8 showed the guest's own stale objective ("DRIVE TO
  LOCATION") instead. Run 9 writes the host's text back every 3 s
  (`StorePersistantData`, `UpdateObjectiveData`): the stale text no
  longer appeared, but the tracker was empty at 12 s and 20 s.
- **Fixed in run 10** (`…T234634`): the tracker reported `banner=0
  objective=0 quest=1` once its animation ended; the mod then calls the
  game's `UpdateObjective` with `NotNew`. Screenshots: "The host is
  watching a cutscene / THEYS GONE" 12 s into the host's cutscene and
  "Follow Skizzo / DON'T GET CAUGHT" 20 s after the objective. The flags
  stay 0, so the call repeats every 3 s; no flicker seen in two stills.
- **Also observed:** the guest got Skizzo and his bike as companion
  replicas 36 m away; the mission start moved the host there.
- **Unknown:** objective text for open-world jobs (no tracked job on this save);
  hiding the tracker when the host's mission ends; a counter or timer
  objective; two PCs.
- **Next for cutscenes, if native playback is wanted:** find how the
  mission adds its cinematic levels to the world (a `LevelStreaming`
  object created from `CinematicLevelsToLoad`) and do the same on the
  guest. This is a research item, not a quick fix.
- **Cleanup:** retained clones archived intact; saves unchanged; no
  `fault:` line in any run.

## Armed humans near a guest without god mode (2026-12-15, one PC, two games, LAN)

QA level: lab, exploratory. Scenario `marauders`, build `0.6.0-dev` of
2026-12-14 23:56, late save, host in god mode, guest not.

- **Hypothesis:** six ambient Marauders shoot the guest's stand-in and the
  health loss is forwarded because a shown human fights it.
- **Run 1** (`marauders-20261214T235811`): the guest showed six
  `MarauderPawn_C` stand-ins. Five of six targeted the host beside it;
  no health-loss or swing line for the guest's stand-in. Check SKIP.
- **Run 2** (`marauders-20261215T000813`): the host stepped 70 m away
  after 18 s. Marauders targeting the stand-in rose from 0 to 6 of 6 over
  a minute, nearest 290 cm. Still no health-loss or swing line, guest
  health unchanged. Check SKIP. No fault, saves unchanged, both runs.
- **Observed:** armed humans are shown on the guest and do pick the
  stand-in as target. **Unknown:** whether they fired; whether a shot at
  the stand-in registers as health loss at all. The forwarding rule was
  therefore not exercised.
- **Run 3** (`marauders-20261215T083101`, `[Research] AttackTrace=1`,
  a new trace of fire, melee and damage events): zero trace lines while
  5 of 9 streamed enemies targeted the stand-in at awareness 2, nearest
  355 cm. Either the spawned Marauders never attacked, or the trace
  misses events raised inside the mod's own tick; not separated.
- **Stopped after three runs.** Ambient-spawned Marauders are a poor
  fixture. Next: an armed-human fight in a real camp or mission, with the
  trace first checked against a Swarmer swing it is known to see.

## Host objective and cutscene notice on the guest, two PCs (2026-12-15, Steam)

QA level: two PCs. Sessions K to K5, handheld host (day-736 save), desktop
guest, default settings plus `DebugTools=1`; host also `[Research]
MissionActions=1` to start mission 56 by debug command. Every session: 0
refused Steam sends, no fault line, menu quit, `restore` PASS (57 and 85
save files, ASI and INI match).

- **K** (`20261215k-steam`): stopped before the mission; the brief left
  out `MissionActions`. Join and transfer worked (47.8 s).
- **K2** (build `005968a42c9759a8`): screenshot shows the host's
  open-world objective on the guest ("Locate Sterile Bandages / HOST
  OBJECTIVE"; the host sends no title for it). **Fault found:** the host's
  objective changed 1.6 s into its cutscene and replaced the guest's
  cutscene notice for the rest of the 38 s cutscene.
- **K3** (`23a9e96d2a22df85`, a changed objective waits for the cutscene
  to end): "Follow Skizzo / DON'T GET CAUGHT" on screen 24 s after it
  arrived. Notice not on screen 7 s in: the tracker fell back to the
  previous text.
- **K4** (`5cc62c4c2d75e426`, new text stored in the tracker at once):
  notice on screen at 5 s, faded at 16 s, gone at 26 s. Cause: the 3 s
  hold stopped while an objective was waiting.
- **K5** (`e6c0c268e5fd1f31`, hold runs while waiting): notice on screen
  at 5, 16, 17 and 30 s of a 39 s cutscene (30 s shot viewed by the main
  agent); "Follow Skizzo / DON'T GET CAUGHT" stable 14 s after arriving.
- **Left over:** about 6 s after each change the text fades once and
  returns at the next hold (seen mid-fade at 6 s in K5). At the cutscene's
  end the guest briefly shows the host's stale text under the new mission
  name before the new objective, as the host itself reports it. The
  mission was started by debug command, not played; nothing past its
  first objective was tested.
- Lab regression after the K3 fix: `objective-text-20261215T091133` PASS,
  new text on screen 7 s after a change.
