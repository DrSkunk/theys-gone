# How it works

This document explains how the mod loads into Days Gone, how it finds and
drives the game engine, and how each synchronized feature works. To install
and play, see the [README](../README.md). To build and test, see
[DEVELOPMENT.md](DEVELOPMENT.md).

> The analysis, code and this document were produced largely with AI coding
> assistants, under human direction, and checked against the running game.
> Addresses and offsets apply **only** to the supported game build.

## Overview

Days Gone runs on Bend Studio's fork of Unreal Engine 4.11; a crash dump
reports `4.11.1-0+UE4`. Public UE 4.10 source served only as a layout
reference. The mod is a Windows DLL (`TheysGone.asi`) that runs inside the
game process.

```text
DaysGone.exe
  └─ version.dll (Ultimate ASI Loader proxy)
       └─ TheysGone.asi → DllMain / InitializeASI
            ├─ load optional TheysGone.ini next to the .asi (built-in defaults otherwise)
            ├─ check the executable (PE timestamp + image size)
            ├─ check the ProcessEvent prologue bytes
            └─ install an inline hook on UObject::ProcessEvent

every ProcessEvent call on the game thread
  └─ HookedProcessEvent
       ├─ Tick() (on the local HUD frame, at most 60 Hz, re-entrancy guarded)
       │    ├─ resolve engine globals and classes (once)
       │    ├─ find the local player pawn
       │    ├─ send state + poses, receive and validate packets
       │    ├─ update avatar, held item, bike, passenger, enemies
       │    └─ world time/weather, menu actions, teleport
       └─ original ProcessEvent
```

No game files are changed on disk. All engine work happens on the game thread
through the engine's own reflection system.

## 1. Target

| Item | Value |
|---|---|
| Game | Days Gone, Steam app 1259420 |
| Build | 19221447; PE timestamp `0x68754d46`, SizeOfImage `0x093f0000` |
| Executable SHA-256 | `17c2fca01d566914147a6d4924d038cb1f5a822c2829e4c45862e2bf837730b3` |
| Engine | Bend fork; runtime metadata reports `4.11.1-0+UE4` |

The plugin refuses to install if the timestamp, image size or hook-site bytes
differ. After a game update the mod disables itself rather than patching the
wrong code.

## 2. Reverse engineering

### 2.1 Static analysis

The executable was analysed offline. No debugger was attached to the game.

- **PE parsing:** [`tools/pe_image.py`](../tools/pe_image.py) validates the PE
  structure and checks the executable's SHA-256 and Steam build ID against
  [`config/steam-19221447.json`](../config/steam-19221447.json). The `.text`
  section is not encrypted, so it can be disassembled directly.
- **Disassembly:** [Capstone](https://www.capstone-engine.org/) decodes
  functions using the ranges in the PE exception directory (`.pdata`).
- **String anchors:** Unreal keeps reflection type names such as
  `ByteProperty` and `ObjectProperty` as literal strings.
  [`tools/engine_discovery.py`](../tools/engine_discovery.py) finds them and
  lists the code that references them through RIP-relative operands. This
  narrows the search to the core UObject and actor-spawning code. These are
  *candidates* only; the tool doesn't prove an address is safe to call.

### 2.2 Public Unreal Engine knowledge

UE4's source is available to licensees, and its core layouts (`UObject`,
`UStruct`, `UFunction`, `UProperty`, `FName`, `FUObjectArray`) and the logic of
`ProcessEvent` are widely documented. An SDK dump of an **older** build,
published by the community project
[DaysGoneUnrealModLoader](https://github.com/Mythical-Github/DaysGoneUnrealModLoader),
served as a reference for class names, UFunction names and parameter names.
Its addresses don't apply to this build, and no code or assets from it are
used.

### 2.3 Located in the binary

| Item | Location | Identification |
|---|---|---|
| `UObject::ProcessEvent` | RVA `0x1AC2A20` | Matches stock UE4 `ProcessEvent` (4.10 source as reference): tests `FunctionFlags` (+0x88) for `FUNC_Native` (0x400), reads the script size (+0x50), virtual calls at vtable +0x1E8/+0x1F0. Its 19-byte prologue is position-independent |
| `GUObjectArray` | RVA `0x4C12290` | `Objects*` +0x10, `Max` +0x18, `Num` +0x1C; 16-byte items with flags at +8 and serial at +0xC |
| `GNames` | found at runtime (§3.2) | |
| `FNameEntry` string | +0x12 | Stock UE4 (4.10 source) uses +0x10; Bend added a 16-bit field |
| `UProperty::Offset_Internal` | detected at runtime, +0x50 (§3.3) | |

Structure offsets used by the reflection layer ([`ue.hpp`](../src/coop/ue.hpp)):

| Structure | Field | Offset |
|---|---|---|
| `UObject` | vtable / ObjectFlags / InternalIndex / Class / Name / Outer | 0x00 / 0x08 / 0x0C / 0x10 / 0x18 / 0x20 |
| `UField` | Next | 0x28 |
| `UStruct` | SuperStruct / Children | 0x30 / 0x38 |
| `UFunction` | FunctionFlags / ParmsSize (u16) | 0x88 / 0x90 |
| `UProperty` | ArrayDim / ElementSize / Offset_Internal | 0x30 / 0x34 / 0x50 |
| `FNameEntry` | Index (bit 0 = wide) / HashNext / string | 0x00 / 0x08 / 0x12 |
| `TNameEntryArray` | 128 chunk pointers × 16384 entries; NumElements | 0x000; 0x400 |

### 2.4 Runtime discovery

Some facts only exist at runtime. With `Discovery=1` the plugin logs the local
pawn's class chain and components, writes loaded `AnimSequence`s to
`TheysGone-anims.txt` and lists classes related to world state, AI and
spawning. F6 dumps the current pawn again. The separate `MissionDiscovery=1`
option logs unique mission/save-related `ProcessEvent` signatures and reflected
parameter layouts without recording parameter values or changing behavior.
It showed that the main menu runs inside an already-loaded world and that
Continue loads a save in place; see the
[save lifecycle](DEVELOPMENT.md#save-and-load-lifecycle-verified-on-build-19221447).
This revealed, for example:

- the player is `BendDefaultPlayerPawn_C` with `BendDefaultPlayerController_C`;
- Deacon is **modular**: a head plus several skinned parts (jacket, jeans,
  hat, forearms, bag, …) that follow the main mesh's pose;
- the open world is managed by `BP_BendWorldManagerV3_C`, based on the native
  `BendWorldManager`;
- enemies derive from `BendAIPawn` (for example `SwarmerPawn_C`), and many of
  those objects are pooled, inactive actors.

### 2.5 Engine quirks

- Bend's `SetSkeletalMesh` has no `bReinitPose` parameter, unlike stock UE4.
- Copying a mesh without its materials gives a grey avatar. Materials have to
  be copied slot by slot.
- Loading a save swaps Deacon's meshes and plays a fade-in, and an avatar
  copied during that phase stays invisible. The plugin detects a mesh change
  or a jump of more than 50 m, waits 5 s, then rebuilds the avatar.
- `GetWorldWeather()` reports 0 even after a weather change. The
  `WorldWeather` byte property holds the real value.
- `ApplyDamage` can return 0 although health was reduced, so tests check
  health rather than the return value.
- `ProcessEvent` is also called from non-game threads, so the hook only does
  gameplay work on the thread that called it first.
- Under Proton, the ASI loader only loads with a `version=native,builtin` DLL
  override.

## 3. Engine access

### 3.1 The ProcessEvent hook

`ProcessEvent` runs every Blueprint event and reflected function call, many
times per frame on the game thread. `InstallHook` in
[`coop.cpp`](../src/coop/coop.cpp):

1. compares the 19 bytes at `base + 0x1AC2A20` with
   `40 55 56 57 41 54 41 55 41 56 41 57 48 81 EC F0 00 00 00`
   (`push rbp, rsi, rdi, r12–r15; sub rsp, 0xF0`) and stops if they differ;
2. builds an executable trampoline from those bytes followed by an absolute
   `jmp` back to `ProcessEvent + 19`;
3. overwrites the prologue with a `jmp` to `HookedProcessEvent`, padded with
   NOPs.

The hook remembers the first calling thread as the game thread. On that thread
it runs `Tick()` with a re-entrancy guard, because `Tick()` calls
`ProcessEvent` itself, and then always forwards to the original. Visual updates
follow the HUD's `ReceiveDrawHUD`. A timed fallback keeps networking alive
during loading screens.

### 3.2 Finding GNames

`InitNames` scans the executable's `.data` section and treats each 8-byte slot,
or the pointer stored in it, as a candidate name table. A candidate is accepted
when entry 0 is `None`, entry 1 is `ByteProperty` and the element count is
plausible. Each read is checked with `VirtualQuery` first.

### 3.3 Finding the property offset field

`GameplayStatics.GetPlayerPawn(WorldContextObject, PlayerIndex) → ReturnValue`
has parameters at offsets 0, 8 and 0x10. The plugin tries each candidate field
offset between 0x40 and 0x74 and keeps the one for which all three parameters
report those offsets. That is +0x50 on this build.

### 3.4 Reflection layer

[`ue.hpp`](../src/coop/ue.hpp) provides:

- `FindClass`, `FindObject` and `FindDefaultObject`, walking `GUObjectArray`,
  with validated weak caches;
- `FindChild`/`FindFunction`, walking `Children` and `Next` up the
  `SuperStruct` chain;
- `IsA`, and `IsLive`: an object must be readable, its array slot must point
  back to it, and it must not be PendingKill or Unreachable;
- `Call`, which sizes a parameter buffer from `ParmsSize`, writes each named
  parameter at its reflected offset with a size check, and invokes the
  original `ProcessEvent`. A missing function or parameter rejects the call
  and logs it; nothing is written.

```cpp
Call move(avatar, "K2_SetActorLocationAndRotation");
move.set("NewLocation", pos).set("NewRotation", FRotator{0, yaw, 0})
    .setBool("bSweep", false).setBool("bTeleport", true).invoke();
```

Most engine functions are called **by name** through reflection.
`ProcessEvent` and `GUObjectArray` have fixed addresses; optional streaming
and research hooks also use build-specific RVAs.

## 4. Networking

### 4.1 Peering

One non-blocking UDP socket ([`net.cpp`](../src/coop/net.cpp)). The native
CO-OP menu switches between idle, browsing, hosting and joining. In host mode
the first valid sender becomes the partner; in join mode the plugin sends to
the selected host. Closing/leaving clears the pinned endpoint; a host drops
a timed-out partner so another can join. `Transport=udp` in an optional
`TheysGone.ini` starts hosting/joining at startup instead of waiting for a
menu choice.
`TGGB` broadcast beacons advertise open LAN hosts. A peer silent for 5 s, or
one that sent a goodbye, counts as disconnected: its avatar, motorcycle and
enemy replicas are removed, and a LAN host frees the slot for the next player.
A new session ID (from `BCryptGenRandom`) counts as a reconnect.

Both transports implement the same small `Transport` interface: send a
datagram, receive the partner's datagrams, and poll. The rest of the plugin
does not know which one is active.

#### 4.1.1 Steam transport (experimental)

Choosing a Steam session in CO-OP activates [`steam.cpp`](../src/coop/steam.cpp)
instead of the UDP transport. Lobby creation, visibility changes,
invite-overlay activation, two-account joining from the menu and gameplay
have been tested in-game on separate machines. Accepting an invite, host-save
transfer over Steam and Internet/NAT traversal have not been verified. No
Steamworks SDK code is bundled or linked:

- The game already loads `steam_api64.dll` and initializes Steam. The plugin
  takes the loaded module with `GetModuleHandle` and resolves four exports:
  `SteamAPI_GetHSteamUser`, `SteamInternal_FindOrCreateUserInterface`,
  `SteamAPI_RegisterCallback` and `SteamAPI_RunCallbacks`. `DaysGone.exe`
  contains the same export names as strings, which shows the game's DLL
  provides them.
- Interfaces are requested by version string. The running Steam client serves
  them, so versions newer than the game's SDK are available, for example
  `SteamNetworkingMessages002`. If that is missing, it falls back to the
  legacy `SteamNetworking006` P2P API.
- Methods are called through vtable slots taken from the public SDK headers
  ([`steam_abi.hpp`](../src/coop/steam_abi.hpp)). MinGW and MSVC share the x64
  calling convention, with one exception: MSVC returns a `CSteamID` from a
  member function through a hidden pointer after `this`. Those calls pass that
  pointer explicitly. Struct layouts are checked with `static_assert`.
- **Discovery.** The host creates an invite-only, friends-only or public lobby limited to two members
  and sets lobby data `tgg` to the protocol version. A joiner leaves any lobby
  whose `tgg` doesn't match. A friend joins in one of three ways:
  - a Steam overlay invite, through the `GameLobbyJoinRequested_t` callback;
  - the `+connect_lobby <id>` launch argument Steam adds when the game wasn't
    running;
  - the menu, which lists friends playing the same app ID whose
    `FriendGameInfo_t` reports a lobby.
  Public search filters by the mod's `tgg` metadata and available member slots.
  Hosts can change visibility without leaving the game.
- **Results without threads.** `CreateLobby` and `JoinLobby` results are
  polled from the game thread with `ISteamUtils::GetAPICallResult`. Callbacks
  use hand-built `CCallbackBase` objects. They may fire on whichever thread
  the game runs callbacks on, so they only queue events under a mutex. Lobby
  membership is polled once a second.
- **Traffic.** Datagrams go to the other lobby member as unreliable,
  no-Nagle messages on channel 0. Received messages from anyone except the
  current partner are dropped and released. Session requests are accepted
  only from lobby members. Steam authenticates the sender and encrypts the
  traffic, and its relays avoid exposing IP addresses or forwarding ports.
- **Roles.** The lobby owner is the host for the save, story, world time and
  weather. In standard mode, the host also owns enemies. With `FreeRoam=1` on
  the host (the guest follows the host's choice), each game owns the enemies in its own distant region and shows
  the other's as replicas (section 5).
  If the original owner leaves, the session ends instead of adopting Steam's
  replacement owner. In LAN mode, the player who chose Host is the host.

### 4.2 State packet (protocol v16)

[`protocol.hpp`](../src/coop/protocol.hpp) defines a fixed 146-byte
little-endian packet, sent at 30 Hz:

| Field | Type | Notes |
|---|---|---|
| magic, version | u32, u16 | `"DGCO"`, 16 |
| flags | u16 | HasPawn, InVehicle, HasBike, Passenger, FriendlyFire, AcceptPassengers, Alive, SyncBikes, WorldState, SyncEnemies, Separated (host only: free roam split enemy ownership by region), MenuPause (sender's native pause/map/inventory menu is open), HostSave, ObjectiveSync, FreeRoam (host only: the session options; the guest follows them and ignores its own values), PawnEnemies (sender runs `[Research] PawnEnemies`; enemies use pawn stand-ins only when both set it) |
| seq, timeMs | u32 each | wrapping sequence; sender's frame clock |
| pos[3], yaw, pitch, vel[3] | f32 | finite, within ±1e8 |
| name | char[16] | |
| session, targetSession, consent, targetConsent | u32 each | connection and permission scope |
| attackId, attackAck, damage, attackKind | u32, u32, f32, u32 | friendly-fire delivery |
| bikePos[3], bikeRotation[3] | f32 | |
| jacket, trousers, capColor, cap | u8 each | |
| health | f32 | |
| actions, weaponType, shotSequence | u8, u8, u32 | aiming/crouch/reload, weapon category, shots |
| worldTimeOfDay, worldRelativeTime, worldWeather, worldTransitionRate | f32, f32, u8, u8 | host world state; a sleeping guest sends its own time of day here (extra Sleeping) |
| storyMission | u8 | `MissionID` of the story mission the sender's game runs, 0 for none |
| extra | u8 | Leaving (goodbye: set with no other flags, sent three times when the sender ends or leaves the session), Flashlight (the sender's flashlight is on), Sleeping (guest only: its bed is fast-forwarding its clock; never with WorldState), CrowdDisplay (both peers opted into the debug-only crowd display experiment) |

Decoding rejects a packet with the wrong size, magic, version or flags, or
with non-finite or out-of-range values. Each frame processes at most 64
packets. A state packet with the right magic but another version is logged
once, so a version mismatch is visible in the log.

### 4.3 Additional datagrams

The same socket carries more types, each identified by its own magic:

| Magic | Content | Rate |
|---|---|---|
| `DPOS` | Compressed skeleton pose: body, bike or enemy | body and bike 20 Hz (`PoseRate`); enemies 15 Hz |
| `DMGR` | Held item: mesh asset path, socket and offset | on change and every 0.5 s |
| `DMEN` | Enemy or companion appearance (v2): up to four mesh asset paths, friendly flag | every 1 s per enemy |
| `DRCW` | Research-only crowd display (v1): bounded, numbered snapshots of up to 256 handles, compressed transforms, mesh and animation paths; incomplete snapshots are discarded | 2 Hz when both peers opt in |
| `DMVH` | Other vehicle near the host (companion bike, mission truck): blueprint class, position, rotation | 15 Hz per vehicle |
| `DMMT` | Companion and enemy materials: one mesh's slot material assets (compact paths) and up to two short-named scalar overrides per slot | every 2 s per companion mesh; per enemy mesh three times at 2 s, then every 5 s |
| `DMSC` | The full runtime scalar set of one or more slots of a mesh, for sets `DMMT` cannot carry (Swarmer skin and clothing colours) | with `DMMT`, one per distinct set |
| `DGSV` | Save transfer: request, offer, chunk pull, 1 KB chunk | only while a guest downloads the host's save |
| `DMST` | Story signature: host's live and last-saved job and mission progress | every 1 s from the host |
| `DMOB` | Completed objective: job, objective and sequence | every 3 s when the host's objective sync is on (default) |
| `DMOT` | The host's tracked mission objective as text: mission name and objective | on change and every 5 s |
| `DMCS` | The host's mission cutscene: cinematic name while it plays, mission ID | on start and end, repeated every 2 s |
| `DMEH` | Hit on the other player's enemy: entity, damage, shot or melee | per hit, sent twice |
| `DMPX` | Enemy strike on the other player: damage | per hit, sent twice |
| `DUTY` | Tutorial panel kind, stable asset path, session and wrapping state sequence (version 2) | 2 Hz while connected |

The receiver resolves the tutorial path against its own loaded multi-page or
simple tutorial assets, then uses the game's native UI to mirror the panel.
Multi-page tutorials participate in the shared pause barrier; simple tutorial
hints are mirrored without pausing either world. The multi-page horde tutorial
passed both dismissal orders in the protected one-PC LAN lab. The simple hint's
mirror and non-pausing behavior still need a corrected live-lab run; natural
mission triggers, Steam transport and two-PC behavior remain unverified.

A pose datagram (version 2) carries up to 64 bones, so it never exceeds
1,132 bytes. Each bone has a 32-bit hash of its name (bones are matched by
name, not by index), a "smallest-three" compressed quaternion and, only when
needed, a 16-bit translation in 0.02 cm steps. A bone is 11 bytes without a
translation and 17 bytes with one.

Most animated bones only rotate, so the sender includes a translation only:

- in a keyframe, once per second per stream;
- for 250 ms after that bone's translation changed, so a single lost datagram
  heals.

The receiver remembers the last translation per bone. A bone whose translation
it has never received is skipped until the next keyframe, and the receiving mesh
keeps its current value for it.

The player body skips its face rig: every bone below `head` and any bone with a
face-related name (eye, jaw, lip, brow and similar). Hands and fingers are
still streamed. The partner therefore shows a neutral face. `PoseFace=1`
streams the full skeleton again.

These measures replace the earlier format, which sent all 529 body bones with
translations at 30 Hz (about 300 kB/s each way, measured). The current
format's cost is unmeasured; it is expected to be well under 100 kB/s per
direction for body and bike. Measuring it, with hordes, is part of the
roadmap's [horde item](COOP-ROADMAP.md#4-show-hordes-l1).

### 4.4 Motion smoothing

[`motion.hpp`](../src/coop/motion.hpp) keeps received samples on the
**sender's** timeline and plays them back with an adaptive delay of 80-250 ms.
It uses monotone cubic Hermite interpolation and shortest-path angles, and
extrapolates for at most 150 ms with velocity capped at 70 m/s. Teleports over
30 m and gaps over 2 s reset the timeline. Timestamps come from
[`frameclock.hpp`](../src/coop/frameclock.hpp), which advances with the engine's
per-frame real time instead of the time a draw call happens to run. That
removes several milliseconds of jitter per sample.

## 5. Features

### 5.1 Partner avatar and animation mirroring

The partner is a visual stand-in, not a second player pawn:

1. A `SkeletalMeshActor` is spawned with collision off. It gets the local
   player's body mesh and materials, plus one attached actor per modular part,
   slaved with `SetMasterPoseComponent`.
2. The body is a `PoseableMeshComponent`. The sender reads the
   **evaluated** bone transforms that the engine already computed for
   rendering. The receiver interpolates two poses on the motion timeline and
   writes them into the copy. Every state-machine clip, additive layer and IK
   result therefore appears as the partner sees it.
3. If no pose arrives for 0.5 s, the avatar falls back to speed-picked clips
   (idle, walk, run, sprint), configurable with the `Anim*` keys.
4. The avatar is hidden when the partner times out.

Because it reuses your own meshes, the partner looks like your Deacon, tinted
with the partner's chosen colors.

### 5.2 Held items

The sender reads `GetEquippedItemCurrentlyInHand`, the item's mesh asset, the
socket it is attached to and its offset from that socket. The receiver finds
the same asset with `FindObject`, which never loads from disk, and attaches it
to the avatar's socket. Fresh meshes in Days Gone fade in through per-instance
materials, so the receiver borrows the materials of a visible component that
shows the same asset. That lookup is cached per asset. If the asset isn't
loaded on the receiver, nothing is shown.

Writing bones directly skips Unreal's child-attachment update, so anything
attached to a socket on a posed mesh would freeze. `FollowSocket` places such
children in world space every frame.

### 5.3 Motorcycles and passengers

The player's bike is found through `Pawn.GetVehicle` while mounted, or through
`GameMode.GetVehicle(CurrentPlayerVehicle)`, because `CurrentPlayerVehicle`
is a class rather than an instance. The proxy clones the chassis and its
modular parts. Parts that share the chassis skeleton are slaved to it; the
rest follow their sockets (§5.2). The chassis skeleton is streamed as a pose,
so steering, suspension and wheels match the partner's bike. Bike physics are
not shared.

Passenger mode reads the socket of the first non-driver seat from the bike's
`SeatsComponent.SeatSetups` (`BendSeatSetup`). It aligns an independent posed
body's hips/pelvis bone with that socket and moves the hidden local character
with it, for the camera and health systems. On the driver's machine the
passenger body is anchored to the driver's own bike socket, to avoid a second
network delay. This is a visual attachment, not native vehicle-seat occupancy
through `TryEnterVehicle` / `TryExitVehicle`. The passenger boards through a
native interact prompt: a
`BP_BasicInteractBase_C` actor, the same class the game uses for its own
"hold to interact" prompts, kept at the partner's bike and labelled **Ride with
&lt;partner&gt;** (or **Get off**). Its completion event is caught in the
ProcessEvent hook. Boarding
captures movement mode, visibility, collision and the save-block flag, and
restores each of them on exit, dismount, permission removal or disconnect. A
manual exit is checked with ground and capsule traces.

Each game reads its running story mission once a second from
`BendGameMission.ActiveMissionData` (a `BendMissionData` asset such as
`OBR-MissionData`), requiring a live `ActiveMissionScript` as well, and
looks its code up in
[`mission_policy.hpp`](../src/coop/mission_policy.hpp). While the mission
puts a story character on the passenger seat, or Deacon on theirs, the driver
stops sending `kAcceptPassengers`, which hides the prompt and ends an active
ride through the existing permission-removal path. See
[STORY-COOP.md](STORY-COOP.md) for the mission categories.

### 5.4 Appearance

Garment material slots are found by following material `Parent` chains.
Recoloring the shaders' tint parameter had no visible effect. Instead, a
private `CanvasRenderTarget2D` redraws the base color texture multiplied by the
palette color, keeping normal maps intact. Each tinted material is a fresh
material instance, so colors never leak to the other player. Original
materials are kept alive through the object array's RootSet flag while the
plugin needs them, because a raw C++ pointer doesn't stop Unreal's garbage
collector.

### 5.5 Player settings, shortcuts and menu time

Player settings are a **PLAYER SETTINGS** page of the native title/pause CO-OP
menu (see [native CO-OP menus](DEVELOPMENT.md#native-co-op-menus-and-discovery)),
reached from the CO-OP root page or the lobby page. There is no separate
overlay and no Direct3D hook: the engine draws the rows with its own widgets.
Each row carries its value in the label (`JACKET: OCEAN`, `CAP: ON`, …) and
cycles to the next value when activated. Every change is written to
`TheysGone.ini` and bumps the consent counter sent to the partner. The
**FRIENDLY FIRE** row appears only in the pause menu during a session: the
first press arms it (*PRESS AGAIN TO ENABLE*), the second enables it, and one
press turns it off. Its state is never saved. The page status line shows the
friendly-fire state, save-transfer status and errors; gameplay messages such
as passenger or teleport refusals are also shown as a HUD notice.

Two shortcuts work without a menu: F9 or View/Back + X (XInput, through
`xinput1_3`, `xinput1_4` or `xinput9_1_0`) joins or leaves the partner's bike,
and `TeleportKey` (F7) teleports next to the partner. In a session the pause
menu's CO-OP page also offers TELEPORT TO PARTNER; it closes the menu and runs
once gameplay resumes. A teleport places the player 1.5 m beside the partner
on open floor; when the ground there has not loaded yet, the player waits 3 m
to the partner's side, up to 60 s, until a ground trace succeeds.

When the host fast travels (`RequestFastTravel` on the game mode) and lands
within 80 m of a fast-travel location, a guest that was within 400 m of the
host's departure point calls `RequestFastTravel` beside the host, so it
arrives with its bike (`FollowTravel=1`). It does not follow a host death or
respawn, and a pending follow expires after 60 s. Any other far host jump
only shows a notice to use the teleport key.

One-PC lab runs covered this page in the pause and title menus, F9 boarding
and the guest-side page; gamepad navigation is untested.

The native weapon/crafting wheel keeps its selection UI, but only its
`WeaponWheel_DID` slowdown request is removed while a partner is connected.
Focus and combat dilation requests remain intact. If the partner disconnects
with the wheel still open, its native request is recreated.

Native pause, map and inventory menus publish `kMenuPause` in each state
packet. While connected, a menu pauses its world only when the partner also
has such a menu open. Closing either player's menu resumes both worlds after
the next state update. Transport polling and state packets continue during a
shared pause. Disconnecting restores native single-player pause behavior.
Native multi-page tutorial panels use the separate `DUTY` datagram and remain
paused until both players dismiss their own panel. Simple tutorial hints are
mirrored without participating in pause control. Unrelated
scripted/cinematic pauses are not blanket-reset.

### 5.6 Friendly fire

Firearm attacks are detected with `OnWeaponFired_Event`, melee attacks by
sampling the pawn's `m_bIsInMeleeAttack` state and the weapon's collision
window. The range limit is 3.5 m for melee and 500 m for gunshots. Aim and a
world trace are checked against the partner as rendered on the shooter's
screen. Damage is the midpoint of the weapon's configured range, so skills,
criticals and falloff are not reproduced. The receiver applies it with the
game's own `ApplyDamage`.

Attacks are queued (at most 64), retransmitted until acknowledged,
deduplicated and expired after 3 s. Consent epochs invalidate pending attacks
when either player turns friendly fire off, dies, times out or reconnects.
This is consent and reliability handling, not authentication.

### 5.7 Time and weather

The host reads its time with `GetWorldTimeOfDay`/`GetWorldTimeFractional`
and its weather from the `WorldWeather` property, every 0.5 s, outside
cinematics, and sends them. A mission's own fog or rain comes from its
weather sublevel: the joining player, whose game does not run the mission,
loads that level with `GameplayStatics.PerformActionOnStreamingLevels` and
uses the mission's sky preset (`TempDefaultWeather`) instead of the host's
`WorldWeather`. The joining player:

- captures its own time and weather once;
- applies the host's time when the difference is more than 0.02 h, using
  `SetWorldTimeOfDay`;
- applies the host's weather with `SelectWorldWeather` when no weather
  transition is in progress;
- keeps following the host during the host's missions, which run only on the
  host, but pauses while either game plays a cinematic or the joining
  player's own game runs a mission script; during the host's cinematics it
  keeps its current sky instead of returning to its own time;
- restores its captured values on disconnect or a world change.

Sleep passes time for both players. A bed or bedroll fast-forwards the
sleeper's clock to the next dawn or dusk at about 1.2 game hours per second.
When the host sleeps, the joining player's clock follows through the normal
time sync. When the joining player sleeps (`BendPlayerController.IsSleeping`,
or its clock running more than 0.2 game hours per second ahead), it stops
applying the host's time for the sleep plus 2 s and sends its own clock with
the Sleeping flag. The host moves its clock forward to that time with
`SetWorldTimeOfDay` (`CanAdvanceDay` when it passes midnight), unless the
host's game runs a mission or cinematic; then both players get a notice and
the joining player returns to the host's time when it wakes. The pure rules
are in [`sleep.hpp`](../src/coop/sleep.hpp).

None of this writes save data.

### 5.8 Host-first save and story

The host's save is authoritative. The host decides `HostSave` and announces it
in its state packets (`kHostSave`); a guest's own value is ignored. The save
guard (§6) is installed at startup in passthrough mode. A guest activates the
sandbox only once the host's first packet says the host shares its save. If
it cannot start, the guest leaves the session so its real saves are never used
for co-op. If active, the joining player
downloads the host's newest saves (`DGSV`) and loads them, reloading in place with
`BendGameMission.ReloadBecauseOfJobFailure` when already in gameplay. After the
session, an automatic return first switches from the adopted host files to a
recovery sandbox with protected reads of the guest's own saves and resets the
transfer. The guard lasts until the player is on the title menu outside a
session; a later join downloads the host's save again. After a host goodbye,
an automatic LAN guest with an active sandbox leaves its configured session
so the guard can release; it must rejoin manually. This path is not yet
live-tested. Automatic LAN continues waiting through silence as before.

For story progress, each side hashes `BendJobManager`'s jobs and missions into
a signature. Open-world activities (infestation zones `IZ_*`, ambush zones
`*_AZ_*`, NERO sites `NERO_*`, hordes `Horde*` and encounter zones `BZ_*`)
count only once completed: the game activates them as a player comes near, so
their live state differs between two players in different places. The host
sends its live signature and the one at its last save (`DMST`). A joining player whose signature differs from the host's saved one
for 6 s downloads the new save and reloads. Missions are not mirrored live: the
joining player's game only catches up at the host's saves. While the host runs
a story mission (its state packets carry the mission's ID), the joining player
waits: a mission-start save would put its game in a mission state without the
mission running (a black start fade, failure zones that respawn the player at
the mission's staging point). It catches up at the host's first save after
the mission. A save loaded during a mission brings the mission with it: the
game starts the mission's script on load, without `BeginMission`. So a guest
that joins while the host is in a story mission does not get the newest save.
Each host builds a snapshot of its saves on a worker thread, 3 s after
entering gameplay and after each save outside a story mission
(`BendGameMission.ActiveMissionData` unset). During a story mission it keeps
serving that open-world snapshot and announces its progress as the saved
progress, so the guest verifies it and catches up after the mission. A host
that loaded straight into a mission save has no open-world snapshot and shares
the mission save; the mod then attempts to lift a stuck start fade after 5 s.

Story missions are the host's to start. A joining player playing the host's
save that walks or rides into a mission's start trigger (`BP_MissionTrigger_C`)
would start that mission in its own game alone, fork its story signature and
be moved away by the intro. The mod swallows the trigger's begin-overlap
events, and as a backstop `BP_MissionManager_C.BeginMission`, on the joining
player's game and shows "The host starts story missions". This matters on
arrival: the host's save places the joining player where the host stands,
often inside the trigger of the mission the host is about to start.

### 5.9 Shared enemies and combat

In standard mode, the host scans the object array in time-sliced batches for
hostile `BendAIPawn`s (freakers, animals, and AI whose controller `IsEnemy`
with the player) and friendly story companions. At most 16 pawns share the
stream, normally within 80 m of either player; retained fights can extend
beyond that radius. The joining player builds a posed,
non-colliding replica for each one. Its alive/health state disables further
hit requests at zero health; it does not immediately destroy the visual
corpse. A replica is removed after the host stops sending its pose/appearance
packets for 1.5 s.

The same stream carries the host's story companions (pawns with a
`BendBuddyController`, such as Boozer), flagged friendly in `DMEN`: the
joining player shows them but never hits them, and the host keeps them out of
aggro and ownership handoff. Missing meshes, such as a companion's when the
joining player's game does not run the mission, are requested from
`BendStreamingManager`, and the replica is rebuilt once they have loaded. An
asset counts as loaded only once the engine has serialized and post-loaded it
(neither `RF_NeedLoad` nor `RF_NeedPostLoad` is set): an async-loading mesh is
findable earlier, before `PostLoad` creates its render resources. The suspected
GPU skin-cache fault involves a missing vertex buffer. Replica meshes, materials,
stand-ins, gear and vehicle classes all wait for that. The host also
sends each companion mesh's slot materials (`DMMT`): the asset behind every
runtime instance, plus its scalar overrides. The joining player loads those
assets the same way and sets them, on a dynamic instance where overrides
apply, so companions keep their clothes and textures. Enemy replicas get
the same lists. A Swarmer's skin and clothing colours are runtime scalars
with long names, sent whole as `DMSC`.

Vehicles other than the host's own bike (up to six within 150 m, such as
Boozer's bike) travel as their blueprint class and transform (`DMVH`). The
joining player spawns the same class without physics or collision, so every
part comes with it, and moves it along the host's samples. While the host
rides such a vehicle, the joining player does not also show the host's own
bike there. Wheels and suspension do not animate.

The joining player's own hostile AI is switched off: ambient generators,
spawn areas and crowd generators are paused, and live hostile pawns are handed
back to their pools with the generator's own `DespawnUnit`. Destroying pooled
pawns directly did not work; the pool respawned them. Build-specific details,
ranges and damage estimates are in
[DEVELOPMENT.md](DEVELOPMENT.md#shared-enemies).

**Free roam (experimental, added in protocol v9).** With `FreeRoam=1` on
the host, announced to the guest through `kFreeRoam`, the host's guarded world-composition hook
keeps terrain streamed around a distant guest. Past 250 m, the guest resumes
its own local AI and sends up to 16 nearby enemy skeletons and appearance
descriptions to the host, which renders them as poseable replicas. Below
150 m, the host owns new enemies again.

Each enemy has exactly one owner, the game that simulates its AI and health.
Entity IDs are the owner's, so each side's replicas are always the other
side's enemies, and hits (`DMEH`) go to the owner in either direction: the
owner applies them with `ApplyDamage` after a range check against the
attacker's position.

Ownership changes gradually. Both games sample, every 0.5 s, which of their
enemies target the joining player (on the host, its stand-in). When the
players split or regroup, the side giving up the region keeps the enemies
that were fighting the joining player in the last 6 s and keeps streaming
them; everything else follows the new owner. A kept enemy is released when it
dies, ignores the joining player for 6 s, or after 180 s. The guest defers
despawning its crowd and ambient generators until its kept enemies are
released. The host's stand-in is rebuilt after the host teleports; while it is
absent, recent engagement is judged as of its last presence (up to 30 s) and
the 6 s calm clock waits.

Combat crosses over in both directions:

- **Joining player to host.** Shots are tested along the camera ray against
  each replica's body, melee by distance and facing, both with a world trace.
  The hit (`DMEH`) is applied on the host with `ApplyDamage` to the real enemy.
- **Host enemies to joining player.** Host AI only fights pawns. The host
  spawns an invisible, AI-less swarmer with the player's faction that follows
  the joining player's avatar, and makes nearby enemies aware of it (only
  those not already targeting it; repeating that stopped their attacks). Freaker
  hit tests only damage the real player, so the host watches each enemy's
  `MeleeArmed` animation notify: a swing at the stand-in within reach becomes
  a strike (`DMPX`) applied on the joining player's PC. The damage per enemy
  type is an estimate.
- **Guest-kept enemies to host (free roam, experimental).** While a
  guest-owned fight survives a regroup, the guest creates the same kind of
  hidden proxy at the host's avatar. Nearby guest-owned enemies can target
  it; their swings and damage are forwarded with `DMPX` and applied to the
  host. This path was added in protocol v9 and has not been proven in paired
  play.

This is a custom replication layer inside the ASI, not Unreal's built-in
multiplayer networking. A swing notification plus target/range checks is an
approximation, not a confirmed collision hit. Native damage to the stand-in
is also forwarded after its initial health has settled, but that route has
not established working ranged combat. Both combat packet types are sent
twice, without acknowledgements, and duplicate sequences are suppressed
within a 64-entry window.

The [development notes](DEVELOPMENT.md#reverse-engineering-findings-and-failed-approaches)
record the inspection method, failed approaches and packet checks; the
[co-op roadmap](COOP-ROADMAP.md) has the current test status. In particular, the debug guest-hit test does not verify real aimed shooting,
and the story-divergence test does not establish complete campaign co-op.

## 6. Safety measures

- Exact build and prologue checks before any patching.
- Engine work only on the game thread, inside the engine's own call path.
- `VirtualQuery` before reading unknown pointers; `IsLive` before using objects.
- Reflection calls verify function and parameter names, sizes and offsets.
- Strict packet validation; bounded per-frame work; rate-limited spawn retries.
- A `FATAL` log entry disables the mod's gameplay work and the game keeps
  running.
- Debug tools are off by default, local only, and limited to an allowlist of
  commands (see [DEVELOPMENT.md](DEVELOPMENT.md#debug-tools)).
- The guest save sandbox (the host's `HostSave=1`) redirects supported
  game-executable file operations when active. If the hook or activation
  fails, the guest leaves the session (*Join blocked*). It also attempts
  read-sharing locks on existing local saves; a pre-existing writable view
  blocked activation in a synthetic Wine test. Pending writes, other paths
  and native Windows behavior remain unverified; back up saves. Host saves are checked with
  SHA-256 and strict file-name rules before adoption; see
  [DEVELOPMENT.md](DEVELOPMENT.md#guest-save-sandbox-hostsave).

## 7. Limitations

- Each player runs their own copy of the world. The joining player plays on the
  host's save and is resynced at the host's saves, but live mission state,
  inventory and loot are not mirrored.
- Enemy melee damage is estimated per type; ranged damage remains
  unverified. In standard mode enemy AI only runs on the host. Experimental
  free roam has a guest-side proxy, added in protocol v9, so guest-kept
  enemies can target the host after regrouping; this path is unproven. Enemy
  identities are not carried over once an enemy is released to the new owner.
- No projectile or muzzle-flash replication. Friendly-fire damage is an
  approximation.
- Motorcycle physics, fuel, damage and upgrades are not shared.
- Two players only. LAN mode is for trusted networks only: its protocol is
  neither encrypted nor authenticated. Steam transport is encrypted and
  authenticated by Steam. Two-account play was verified between separate
  machines, but Internet/NAT traversal has not been independently verified.
- Only one game build is supported. Native Windows is untested.
