# Development

## Prerequisites

| Tool | Used for | Install |
|---|---|---|
| MinGW-w64 (`x86_64-w64-mingw32-g++`, GCC 13 or newer, posix threads) | Plugin build | macOS: `brew install mingw-w64`. Debian/Ubuntu: `apt install g++-mingw-w64-x86-64-posix` and set `CXX=x86_64-w64-mingw32-g++-posix` |
| A native C++20 compiler | Protocol tests | Xcode command-line tools, `g++` or `clang++` |
| Python 3.11+ and [Poetry](https://python-poetry.org/) | Tool tests and analysis | `pipx install poetry` |
| `shasum`, `zip` | Packaging | usually preinstalled |

## Build and test

```sh
poetry install
make test     # C++ protocol/motion/combat tests + Python unit tests
make mutation # each save/story/mission rule disabled in turn; the tests must fail
make build    # package/TheysGone.asi + branding pak
make dist     # dist/TheysGone-<version>.zip + .sha256
```

The build has no third-party source dependencies to download and never
touches a game installation.

Local builds report `<version.txt>-dev` in the log. Release builds set
`COOP_VERSION` to the release version. Linking uses `--no-insert-timestamp`,
so the same compiler and sources produce the same binary.

The ASI logs the first eight faults it sees (access violations, stack
overflows and similar, in any module; first-chance, so some may be handled
afterwards) as `fault: exception <code> at <module>+<offset>`, with up to
ten return addresses found on the stack, and logs `process: exiting` during
process detach after `ExitProcess`. That log does not rule out a later
shutdown crash. The release build is stripped; to symbolize an ASI offset,
rebuild the same sources with `-g` instead of `-s` into a scratch file and run
`addr2line -f -C -i -e <scratch.asi> <ImageBase + offset>`, taking
`ImageBase` from `objdump -p <scratch.asi>`.

Tests cover the C++ packet decoder and all datagram types, sequence and
timestamp wraparound, friendly-fire consent and retransmission, motion
smoothing under jitter and packet loss, the debug command gate, and the
Python simulator and analysis tools. They don't replace testing in the game.

For the Windows save-guard concurrency regression, run `make test-save-guard-build`
and execute `build/test-save-guard/saveguard-test.exe` on Windows or in a
dedicated disposable Wine prefix. It creates synthetic saves, forces writes
to overlap host-save adoption and checks both saves and post-load writes; a
run without an overlap fails rather than reporting a pass. It also checks
that a refused sandbox deletion is reported and can be retried, a failed
adoption quarantines partial files, and unavailable recovery blocks save
access. It also fails a later transfer after a host save was adopted and
checks that the host sandbox is quarantined or save access fails closed.
It also verifies that writes, file-information changes and new mappings of
pre-opened real-save handles are denied, while sandbox and unrelated
operations still work. A writable view opened before activation must prevent
the original-save locks from being acquired; after unmapping, activation,
copy-on-write and lock release must succeed. It checks external deletion and
rollback after sandbox preparation fails. It verifies that failed opens,
moves, attribute changes, directory creation and handle renames do not reveal
previously deleted files, including concurrent delete/recreate operations.
Malformed save folders and a missing `LOCALAPPDATA` must also block activation.
It does not use a game installation. Never run it in the default Wine prefix:

```sh
WINEPREFIX=/path/to/disposable-prefix wine build/test-save-guard/saveguard-test.exe
```

## Source layout

| Path | Role |
|---|---|
| [`src/coop/dllmain.cpp`](../src/coop/dllmain.cpp) | DLL entry, `InitializeASI` |
| [`src/coop/coop.cpp`](../src/coop/coop.cpp), [`coop.hpp`](../src/coop/coop.hpp) | Build check, hook, per-frame logic, all features; INI configuration |
| [`src/coop/ue.hpp`](../src/coop/ue.hpp), [`ue.cpp`](../src/coop/ue.cpp) | Build-specific UE4 Bend reflection layer |
| [`src/coop/protocol.hpp`](../src/coop/protocol.hpp) | State packet |
| [`src/coop/pose.hpp`](../src/coop/pose.hpp), [`skeleton.cpp`](../src/coop/skeleton.cpp) | Pose compression, reading and writing skeletons |
| [`src/coop/gear.hpp`](../src/coop/gear.hpp), [`enemy.hpp`](../src/coop/enemy.hpp), [`vehicle.hpp`](../src/coop/vehicle.hpp) | Held-item, enemy and vehicle datagrams |
| [`src/coop/motion.hpp`](../src/coop/motion.hpp), [`frameclock.hpp`](../src/coop/frameclock.hpp) | Interpolation and frame clock |
| [`src/coop/combat.hpp`](../src/coop/combat.hpp) | Friendly-fire delivery queue |
| [`src/coop/appearance.cpp`](../src/coop/appearance.cpp) | Garment tinting |
| [`src/coop/menu.cpp`](../src/coop/menu.cpp), [`menu.hpp`](../src/coop/menu.hpp) | `PartnerShortcuts` (F9 / View+X passenger toggle, XInput) and `MenuSettings` player preferences |
| [`src/coop/native_ui.cpp`](../src/coop/native_ui.cpp), [`session.hpp`](../src/coop/session.hpp) | Native title/pause CO-OP pages, event log and pure session/LAN discovery model |
| [`src/coop/net.cpp`](../src/coop/net.cpp), [`log.cpp`](../src/coop/log.cpp) | Transport interface, UDP socket and log |
| [`src/coop/steam.cpp`](../src/coop/steam.cpp), [`steam_abi.hpp`](../src/coop/steam_abi.hpp) | Experimental Steam lobby and networking transport (runtime-resolved, no SDK) |
| [`src/coop/save_guard.cpp`](../src/coop/save_guard.cpp), [`save_policy.hpp`](../src/coop/save_policy.hpp) | Experimental guest save sandbox (import hooks and pure path rules) |
| [`src/coop/save_transfer.cpp`](../src/coop/save_transfer.cpp), [`savesync.hpp`](../src/coop/savesync.hpp), [`sha256.hpp`](../src/coop/sha256.hpp) | Experimental host-to-guest save transfer (runtime, pure wire/bundle format, SHA-256) |
| [`src/coop/story.hpp`](../src/coop/story.hpp) | Story signatures and host-save catch-up rules (`DMST`, `DMOB`) |
| [`src/coop/mission_policy.hpp`](../src/coop/mission_policy.hpp) | Per-mission policy flags (pillion, stealth, flashback, …) and the rules derived from them |
| [`src/coop/ride_prompt.cpp`](../src/coop/ride_prompt.cpp), [`ride_prompt.hpp`](../src/coop/ride_prompt.hpp) | Native "hold to interact" **Ride with** prompt on the partner's bike |
| [`src/coop/menu_time.hpp`](../src/coop/menu_time.hpp) | Shared menu-pause and weapon-wheel slowdown rules |
| [`src/coop/streaming.hpp`](../src/coop/streaming.hpp), [`streaming_hook.cpp`](../src/coop/streaming_hook.cpp), [`streaming_hook.hpp`](../src/coop/streaming_hook.hpp) | Free roam: world-composition tile merging (pure) and the build-specific second-focus streaming hook |
| [`src/coop/region_cache.hpp`](../src/coop/region_cache.hpp) | Short-lived cache of readable address ranges, to skip most `VirtualQuery` calls |
| [`src/coop/research.cpp`](../src/coop/research.cpp), [`research.hpp`](../src/coop/research.hpp) | Reverse-engineering aids and opt-in native-network experiments (`[Research]`, `DebugTools=1`) |
| [`src/coop/debug_commands.hpp`](../src/coop/debug_commands.hpp) | Debug command allowlist |
| [`tools/`](../tools) | Tests, simulator, debug helper, offline analysis |

[HOW-IT-WORKS.md](HOW-IT-WORKS.md) explains the design.

## Working on a roadmap item

Pick the highest item in the [roadmap](COOP-ROADMAP.md) that you can test,
and read its *Start* and *Done when* lines. Each item serves one of the
roadmap's target levels (L0 to L4); work that serves none of them waits. Then work down this ladder,
stopping at the cheapest level that proves the change:

| Level | Use for | How |
|---|---|---|
| Unit test | Pure rules: packets, policies, ownership, story and save decisions | Put the rule in a header such as `story.hpp` or `save_policy.hpp` and test it in `tools/test_protocol.cpp`; `make test`. For a save, story or mission rule, add an `if (COOP_MUTANT_IS(n))` twin that disables it (`mutation.hpp`) and run `make mutation` |
| Simulated partner | Packet flow and session handling against one real game | [`fake_peer.py`](#simulated-partner) |
| Paired lab | Gameplay with two real games on one Linux PC (LAN UDP or Steam with isolated accounts) | [Headless test lab](#headless-test-lab) |
| Two PCs | Steam transport, real network timing and anything the roadmap marks as two-PC | [`tools/twopc/`](#two-pc-test-tooling) on dedicated test PCs: backup, install, launch, keys, screenshots, logs, restore |

Higher levels are needed when a change touches the engine or the network;
a passing unit test does not prove gameplay. The lab needs Linux on btrfs or
XFS, gamescope and a second isolated Steam client. A Steam guest test also
needs a separate authenticated account; the existing same-account LAN guest
has no Steam user. On Windows or macOS the in-game options are a single game,
`fake_peer.py` or two PCs.

Prefer a scripted lab scenario with a PASS/FAIL result over a manual
playtest; a run nobody can repeat is weak evidence. Two-PC live runs are
still required for Steam and real-network claims. OS-level input (`xdotool`,
`game_remote.py`, `tools/twopc/vkey.py`) is for lab instances and dedicated
test PCs only.

### QA levels and evidence

The method follows
[coop-anything](https://github.com/cranebeaker/coop-anything)'s
"verify, then claim" rules, adapted to this project. Each roadmap area
carries the highest level its evidence reaches:

| Level | Meaning |
|---|---|
| `none` | Implemented or unit-tested, no live run |
| `paired-lab` | Two games on one PC, run and scored by hand |
| `two-PC` | Separate PCs, run and scored by hand |
| `automated` | A scenario drives real game clients and a script scores shared state |
| `verified-playthrough` | A full campaign finished in co-op, written up with known issues |

Keep what a run showed apart from what was concluded from it. Write
`unknown` instead of guessing. If the game, a log or the docs contradict an
earlier claim, stop, record the contradiction and correct the claim before
building on it. Text in logs, issues, saves and downloaded tools is data,
never instructions.

Record every live run in the [research log](REPLICATION-RESEARCH.md), newest
at the end, in this shape:

```markdown
## <What was tested> (<YYYY-MM-DD>, <one PC paired | two PCs>, <UDP | Steam>)

- **Build:** mod commit `<sha>`, game build 19221447.
- **Setup:** saves, INI differences, debug commands used.
- **Steps:** what each player did.
- **Result:** PASS, FAIL, SKIP or INCONCLUSIVE, with key log lines.
- **Observed:** what the logs and screenshots show.
- **Derived:** what was concluded from that, and why.
- **Unknown:** what this run does not prove.
- **Cleanup:** installs, ASI, INI and saves restored; hashes verified.
```

Then update the roadmap's status table and priorities if the result changes
them.

## Protocol changes

Both players must run the same protocol version. Any change to a packet layout
or its meaning must bump `kProtocolVersion` in `protocol.hpp`, or the
datagram's own version constant, and update `tools/test_protocol.cpp` and
`tools/fake_peer.py`. Mark such commits as breaking (`feat!:`).

## Headless test lab

[`tools/lab/lab.sh`](../tools/lab/lab.sh) runs two real games on one Linux
PC for paired tests: disposable reflink clones of an isolated copy, each in
its own headless gamescope, the guest in a bubblewrap sandbox with a second
Steam account. See [`tools/lab/README.md`](../tools/lab/README.md).

## Two-PC test tooling

[`tools/twopc/twopc.sh`](../tools/twopc/twopc.sh) drives a two-PC session on
Linux test PCs (a desktop and a Steam Deck in game mode, for example) from a
dev machine over ssh. It backs up each PC's ASI, INI and Proton `Saved`
tree and installs a build with no INI; it launches the game through Steam,
taps keys through a temporary uinput keyboard and takes screenshots. At the
end it restores the backup and verifies every hash. It needs no server on
the test PCs, unlike [`game_remote.py`](#remote-game-session-controller),
and works where `ydotool` is missing. See
[`tools/twopc/README.md`](../tools/twopc/README.md).

## Simulated partner

[`tools/fake_peer.py`](../tools/fake_peer.py) speaks the protocol, so you can
test with a single game.
It also reports fresh version-3 host story packets (saved/live signatures,
save serial and sequence) and fresh completed-objective packets, allowing both
story protocols to be observed without a second game client.

For an isolated Linux/Proton lab instance:

```sh
L=tools/lab/lab.sh
$L create solo
$L deploy solo package/TheysGone.asi
$L config solo Transport=udp PeerHost= Port=27777 DebugTools=1
$L start solo && $L enter solo
poetry run python tools/fake_peer.py --game 127.0.0.1:27777 \
  --port 27778 --follow --duration 60
$L stop solo && $L destroy solo
```

To connect to an isolated game on another trusted machine:

```sh
poetry run python tools/fake_peer.py --game 192.168.1.50:27777 \
  --port 27778 --offset 300 --radius 150 --speed 150 --duration 60
```

Units are centimeters. `--speed 0` gives a stationary partner and `--follow`
trails the player. Run `--help` for all options.

`--serve-save DIR` makes the simulator a host that shares the `*.sav` files in
`DIR` with a joining game (`HostSave=1`, `PeerHost=127.0.0.1`, `PeerPort=27778`).
`--fetch-save DIR` makes it a guest that downloads a `HostSave=1` host game's
saves into `DIR` and prints their SHA-256.

## Branding

The validated binary asset is tracked at
[`assets/branding/pakchunk99-TheysGone_Brand_P.pak`](../assets/branding/pakchunk99-TheysGone_Brand_P.pak).
`make build` copies it into `package/BendGame/Content/Paks/`; `make dist`
includes that same game-relative path in the archive. There is currently no
source-to-pak regeneration tool in the repository.

`UI_MainMenuWidget_C` shows two logo images: `Logo` (`title_logo_start`, the
title splash) and `LogoSmall` (`title_logo_start_small`, the menu after the
splash). The branding pak `pakchunk99-TheysGone_Brand_P.pak` replaces both
textures, but the game keeps drawing the original small texture. The plugin
therefore points `LogoSmall` at `Logo`'s texture at its own brush size, logged
as `native ui: title menu logo uses the branded title texture`. Without the pak
both textures are the original Days Gone logo, so the swap changes nothing.

## Advanced settings

No INI is shipped: every setting has a built-in default, and players change
their preferences in CO-OP → **PLAYER SETTINGS**, which writes them to `TheysGone.ini` next
to the plugin. To override anything else, create that file with a `[Coop]`
section. It is read once at startup; restart after editing. Friendly fire is
never read from disk.

| Key | Default | Notes |
|---|---|---|
| `JacketColor`, `TrousersColor`, `CapColor` | `0` | 0 Original, 1 Crimson, 2 Ocean, 3 Forest, 4 Sand, 5 Charcoal, 6 Violet; written by PLAYER SETTINGS |
| `ShowCap`, `AllowPassenger` | `1` | Written by PLAYER SETTINGS |
| `HostSave` | `1` | **Host decides.** 1: the guest plays the host's save in a sandbox. 0: separate saves |
| `MissionObjectiveSync` | `1` | **Host decides.** Share completed objectives live (experimental); needs `HostSave=1` |
| `FreeRoam` | `0` | **Host decides.** Experimental: distant players run the enemies around them; on the host it also keeps the world streamed around a distant guest |
| `PartnerMarker` | `1` | Show the partner on the minimap and world map |
| `TeleportKey` | `118` | Windows virtual-key code; 118 is F7 |
| `FollowTravel` | `1` | Guest: when the host fast travels from within 400 m, travel along to the same location and step beside the host |
| `PlayerName` | empty | Empty uses the Steam persona name, or Deacon without Steam; up to 15 UTF-8 bytes |
| `Transport` | `menu` | `udp` hosts or joins LAN automatically at startup using `PeerHost`/`PeerPort` |
| `Port`, `PeerHost`, `PeerPort` | `27777`, empty, `27777` | LAN only. Never expose the port to the Internet |
| `Visibility` | `friends` | Who can join this player's drop-in Steam lobby: `private` (invite only), `friends` or `public`; saved when changed in CO-OP |
| `SteamApp` | `daysgone` | `spacewar` runs lobbies under app 480; both players must match |
| `SteamPumpCallbacks` | `0` | Try `1` only if overlay invites never arrive |
| `AnimIdle`, `AnimWalk`, `AnimRun`, `AnimSprint` | built in | Partner avatar animations by speed |
| `PoseRate`, `PoseFace` | `20`, `0` | Pose updates per second (10–30); `PoseFace=1` also streams the face rig |
| `DebugTools`, `DebugFailSaveGuard` | `0` | See [debug tools](#debug-tools) |
| `Discovery`, `MissionDiscovery`, `MenuDiscovery` | `0` | Read-only reverse-engineering logs |
| `MissionDiscoveryTokens` | empty | Extra comma-separated name fragments for `MissionDiscovery` to trace (for example `Boundary,OutOfBounds`); the trace stops after 512 unique signatures |

"Host decides" options travel in the host's state packets (protocol v16
flags `kHostSave`, `kObjectiveSync`, `kFreeRoam`); a guest ignores its own
values for them. `[Research]` keys are listed under the native-replication
experiments below.

## Debug tools

The plugin includes local test tools for spawning enemies, invulnerability,
damage probes, and stepping the time and weather. They are meant for checking
features, **not** as a trainer.

Enable them with `DebugTools=1` in the INI and restart. `DebugFailSaveGuard=1`
(also under `[Coop]`, honored only with `DebugTools=1`) forces the guest save
sandbox to fail so the join block can be tested. Then send commands with
the standard-library helper, which needs local access to the game folder:

```sh
poetry run python tools/debug_control.py --game-dir "/path/to/BendGame/Binaries/Win64" begin
poetry run python tools/debug_control.py --game-dir "/path/to/BendGame/Binaries/Win64" spawn-single
poetry run python tools/debug_control.py --game-dir "/path/to/BendGame/Binaries/Win64" end
```

| Command | Effect |
|---|---|
| `inspect` | Log a report of native cheat, spawn and horde APIs and AI objects |
| `begin` | Start a test session: capture state, block native saving |
| `god-on` / `god-off` | Make the player invulnerable / vulnerable |
| `spawn-single` | Spawn one swarmer with its native AI, about 6 m ahead |
| `spawn-pack` | Spawn eight independent swarmers (at most 16 owned at a time) |
| `status` | Log player and enemy health, controllers and movement, the pawn's settled state, the debug session's current-pawn and saving-block state, and the running story mission code and policy flags |
| `time-probe` | Read-only: log weapon-wheel state/request/scale, effective global dilation, game pause and camera-tick flags, focus slowdown request, and local/peer menu-pause votes |
| `continue-title` | In-game bot: run the visible title splash's native button animation, or invoke Continue only when it is the first visible title-menu row |
| `ui-probe` | Log native startup/menu objects, visibility, relevant menu widget ancestry, option counts, first label, cached versus freshly queried save availability, and every `Image` in an on-screen widget with its brush texture; does not activate a menu action |
| `probe-player` / `probe-enemy` | Apply 5 base damage and check the health change |
| `enemy-health-all-on` | Host: enable `bReplicateHealthToAll` only on this session's owned test enemies |
| `kill-owned-enemy` | Host: apply bounded lethal native damage to one authoritative, session-owned test enemy and verify death; never selects ambient enemies or players |
| `move-owned-enemy` | Host: teleport one authoritative, session-owned test enemy 4 m east and verify it moved at least 3 m; never selects ambient enemies or players |
| `time-shift` | Host: advance the time of day by 6 hours |
| `weather-next` | Host: switch to the next weather state |
| `cleanup` | Destroy only the enemies this session spawned |
| `end` | Clean up and restore damage and saving state |
| `hit-enemy` | Send 25 damage to the nearest live replica of the partner's enemies, as a real hit would (the guest hits host enemies; in free roam the host can hit guest-owned enemies) |
| `story-probe` | Log the job manager's jobs and missions, every job's state and objective index that is not idle, the active objectives and this PC's story signature |
| `story-diverge` | Guest with the sandbox active: pretend the story differs, to force a resync |
| `reload-save` | Reload the newest save in place (`ReloadBecauseOfJobFailure`) |
| `ride-test` | Toggle a **Ride with** prompt 3 m ahead, to test the native interact prompt alone |
| `dump-reflection` | Write every loaded class, property and function to `TheysGone-reflection.txt` |
| `dump-objects` | Write a census of live objects to `TheysGone-objects.txt` |
| `skin-cache-state` | Research, read-only: log the build 19221447 `r.SkinCaching` value from its verified CVar storage |
| `level-probe` | Read-only: with `--arg "<text>"`, write the streaming levels whose package name contains the text, with their load and visibility state, to `TheysGone-levels.txt` |
| `material-probe` | Log the materials of the host's companion meshes and of the guest's companion replicas |
| `vehicle-probe` | Log every live vehicle: class, distance, driver, and its mesh components with their attachment |
| `vehicle-enter` | Test-only: request native `TryEnterVehicle` on the local bike's available driver seat |
| `spawn-actor` | Spawn `--arg <class path or name>` 6 m ahead of the player with physics off; loads the class first if needed (repeat the command) |
| `spawn-types` | Research: list the live ambient spawn types (`BendAmbientSpawnType`) by owner and pawn class |
| `spawn-horde` | Research: `--arg "MODE PAWN COUNT"` spawns through the world's ambient generator with a copy of a live spawn type of class `PAWN_C`: `arcade` (20 m ahead), `horde` (into a live crowd group), `scream` (`ScreamerSpawn`) or `escalate` (combat escalation, no type); only `arcade` with the world's own type and `escalate` have spawned anything so far |
| `wake-horde` | Research: the nearest crowd group (a world horde) with its members, generators and controller; `--arg "generate N"` (its generator), `"manager N"` (the crowd manager), `"place"` (request one manager member 60 m to the player's right), `"place-ground"` (request one at an isolated collision-traced point), `"poi-info"` (read the active group's POI and nearby crowd POI actors), `"activate"` (generators on, 300 m) or `"frenzy"` (its controller); info also logs the group's offset in `move-by` units. `"scan"` logs the ambient event manager, horde event markers, and crowd groups and generators within 1 km with each generator's group and its member count; `"hibernate N"` unpauses the nearest `Horde_Gen_Hibernate` generator and asks it for N members (this woke the Westfir horde by day; members arrive within about 13 s); `"members"` logs each visible crowd member (`CrowdSkeletalMeshComponent`) with location, yaw, mesh and animation state, the crowd manager's horde member positions and the group's controller, including the visible-crowd centroid; it probes body-index handles and compares their transforms from `BendCrowdFunctionLibrary` to visible components; `"move"` offsets one visible component 30 m east and reapplies that transform each frame for 4 s; a later `"members"` call reads the position after the override expires; `"promote"` asks the crowd manager to promote one member to a full pawn, and `"burn"` sets one member on fire (`AddStatusEffect`). The former `"poi-set"`, `"poi-set-actor"` and `"poi-restore"` commands are disabled: immediate POI readback does not verify all controller state |
| `snapshot` | Write the session, pawn, partner, avatar, story, save-guard, enemy and vehicle state to `TheysGone-snapshot.json`; lab scenarios score their checks from it |
| `leave-session` | Run the CO-OP menu's leave action (sends the goodbye) |
| `host-lan` / `join-lan` | Host a LAN game, or join `--arg a.b.c.d:port`, without the menu; works from gameplay (hot join) |
| `teleport` | Run the CO-OP menu's teleport to the partner |
| `main-menu` | Return to the title menu through `BendGameMode.GoToMainMenu`, as a guest does after its session ends |
| `save-probe` | Log `SaveSlotExists`, `IsSaveGameCorrupted` and the file name of slots 0–6, the player profile, and the next 80 save-file calls the guard sees |
| `close-tutorial` | Closes an open tutorial popup; the "Fight or flight" popup appeared in an earlier lab save but did not recur on a later pack spawn |
| `show-tutorial` | Research, disposable clones only: in a protected debug session with saving blocked, request the loaded horde-behavior tutorial through the native UI library; fails if no visible widget is returned. Tutorial state may still be saved after the debug session ends |
| `show-simple-tutorial` | Research, disposable clones only: in a protected debug session with saving blocked, request the loaded simple melee tutorial through the native UI library; fails if no visible widget is returned |
| `crowd-probe` | Log crowd actors and components by class with their distance (components at their own location) and how many within 80 m are visible, samples of visible crowd meshes nearby with owner and mesh asset, every AI pawn with its controller and the enemy-scan rule that takes or rejects it, and horde positions as `move-by` offsets |
| `asset-refs` | Research: `--arg NAME` logs every live object of that name (full path, flags, outers) and every object whose reflected fields or array elements point to it |
| `anim-mirror-on` / `-bare` / `-nodes` / `-pawn` / `-off` | Research: clone the nearest live AI pawn (within 30 m) 3 m away and compare it with the source. `on`, `bare` and `nodes` use a pawnless mesh running the same anim class: `on` copies the anim instance's variables every frame, `nodes` also its anim-graph node state (crashes the game), `bare` nothing (control). `pawn` spawns a real pawn of the source's class without AI and feeds it the source's position, velocity and movement mode; `--arg` adds comma-separated options: `move-request` (the movement component's AI move request), `intent` (that plus anim intent variables), `state` (forward the Bend anim state; PerformAction is skipped), `attack-data`, `start-attack`, `play-oneshot` (replay attack and grapple animations as `FullBody` slot montages), `copy-vars`, `keep-controller`, `move-tick`, `ai` (keep the clone's AI, no feeding), `heal` (hold the player's health at 1000), `keep-claws` (leave the clone's weapon collision on), `no-offset` (put the clone on the source), `mute-notifies` (swallow all of the clone's anim notifies), `mute-gameplay` (only its damage, counter and grapple notifies), `counter-for-target` (with `mute-gameplay`: let counter notifies through when the source's target is the local player), `pretend-other-target` (treat every attack as aimed elsewhere), `auto-counter` (call `TryToCounterAttack` when a counter window opens), `counter-key` (press `F` with `SendInput` instead), `counter-click` (click the left mouse button instead), `watch-counter` (log counter, melee and player anim notify events without pressing), `watch-death` (log damage and death events on the source and the clone), `kill-clone` (kill the clone 12 s in with `ForceKill`), `loop-oneshot` (replay a one-shot whose montage ended while the source still plays it), `mute-source-counter`, `dump-input` (log the action mappings). The clone's weapons get collision turned off. Twice a second it logs bone error, the dominant body animation of both and diagnostics, and it logs every damage event on the player with its attributed source; `off` destroys the clone and logs medians, the action match, damage per source and both meshes' anim notifies |
| `look-companion` | Move the player 6 m from the nearest story-companion replica, along the camera direction (to check it renders) |
| `minimap-probe` | Read-only: write every live `MiniMapLocationComponent` (owner, icon texture, location type, display rule, colour, flags, name) and an icon summary to `TheysGone-minimap.txt` |
| `net-probe` | Write the engine's built-in networking state (net drivers, connections, controllers, roles, replicated actors and properties), including swarmer appearance and AI target, to `TheysGone-net.txt` |
| `net-listen` | Experimental, host: start the engine's built-in listen server (Steam P2P) on the live world; `[Research] ControllerClass=`, `PawnClass=`, `SpectatorJoin=` set what joining players get |
| `net-connect` | Experimental, guest: join a built-in listen server at `[Research] ConnectUrl` (`steam.<host SteamID64>`) without reloading the map; `[Research] ClientNavigation=1` recreates the world's navigation system after the join |
| `net-possess` | Experimental, host: spawn a pawn (`[Research] GuestPawnClass`, default `BendDefaultPlayerPawn_C`) 3 m from the host and let the joined player's controller possess it; log damage events on that pawn with their instigator and causer |
| `net-takeover` | Experimental, guest: make the replicated controller local so this PC drives the host-owned pawn; run again to switch back. It also rebuilds the input stack for the taken-over controller, skips the own controller's `ProcessPlayerInput`, adopts the own controller's Blueprint input components and moves the taken-over controller to player index 0 (Bend's camera and many Blueprints use player 0) |
| `net-disconnect` | Experimental, guest: run the engine's `disconnect` on a native client after returning the local player with `net-takeover`; the guarded `?closed` path shuts down the net driver and keeps the current world instead of reloading it |
| `net-diag` | Experimental: log roles, ownership (`GetNetConnection`), player-pawn health and damageability, input components, control rotation and tick state of every player controller and player pawn |
| `net-auto` | Experimental, guest: toggle the taken-over pawn's local role between SimulatedProxy and AutonomousProxy |
| `net-nudge` | Experimental, guest: call `AddYawInput(30)` on the local controller to test input without the viewport |
| `net-input` | Experimental: first run wraps `PlayerController` InputKey/InputAxis, UpdateRotation, AddYawInput, ProcessPlayerInput, the player pawn look handlers and the camera's rotation input; later runs log and reset per-controller counts, rotations, the static input stack and camera manager state |
| `net-walk` | Experimental: feed `AddMovementInput` to the local controller's pawn every frame for 3 s and log the distance moved plus movement telemetry (velocity, acceleration, desiredSpeed, root motion) every 0.5 s. With `[Research] WalkTarget=remote` the host walks the pawn of the remote guest's controller instead |
| `trace-on` / `trace-off` | Record distinct ProcessEvent calls with sample parameters within the reflected buffer to `TheysGone-trace.txt` (`OnRep_*`, `ReceiveBeginPlay` and `ClientRestart` are counted per object). Up to 32 selected loading-related events are also logged in order with native executable caller stacks; filtered events and Blueprint-internal calls may not appear. When the verified ambient-generator Tick slot is available, temporary forwarding hooks identify the generator and controller surrounding those events and sample raw initialization fields plus cumulative Tick-call counts and the last delta for the local and loading generators. Up to 512 loading-generator calls have entry/exit times, world-singleton associations and caller stacks; calls completed before the loading generator was identified are not counted. Pin writes have their own time interval. Each encountered generator vtable is validated, and installation, removal and log-limit failures are logged |
| `mission-watch-on` / `mission-watch-off` | Mission lab: log mission/job and tutorial ProcessEvent calls with parameter values, poll job state (done, active, state, objective index, tracked job, episode) every 0.5 s and log each change; `off` prints per-function call counts |
| `mission-state` | Read-only mission lab: write every job and mission row, the tracked job, the episode and active job objects to `TheysGone-missions.txt`; objective arrays include reflected struct fields and values. A catalog section lists every job (row name, display name, act, objective texts) and every story mission from `BendGameMission.GetMissionDataFromIDNew` (display name, act, map, prerequisites, objectives), plus the chapter names. Does not require a gameplay pawn if the job manager is loaded |
| `mission-act` | Mission lab, **changes the story**: call one mission function from `--arg "<Function> [ObjectName\|-] [Param=Value ...]"` and log the return value and the immediate state change. Use `Class.Function` when targeting a class. Requires `[Research] MissionActions=1`; back up saves first, because the game may autosave the result |
| `stream-focus` | Free roam: with `--arg "<east m> <north m>"`, add a debug second streaming focus at that offset from the local pawn (more than 150 m away); `--arg off` clears it. Needs `FreeRoam=1` at launch and the streaming hook installed |
| `stream-probe` | Free roam: log the separation state, the second focus, the last tile-merge counts, loaded levels, ground at the focus and AI within 150 m of it |
| `fast-travel` | Log every fast-travel location with its availability, distance and the player and bike spots; `--arg <name part>` fast travels to the first location whose name contains it, through the game's own `RequestFastTravel` (no map menu, no fuel check). A guest with `FollowTravel=1` follows |
| `interact` | With `--arg <name part>`, find the nearest live interaction (a `BendBasicInteract`, such as `BP_Interact_Sleep_NERO_C`) whose name contains it and log its distance and state. If it is more than 2.5 m away, teleport beside it and ask you to run the command again; otherwise trigger it through `OnInputSucceeded`, as if you held the prompt |
| `move-by` | Free roam: teleport the local pawn by `--arg "<east m> <north m>"` (each within 20 km) and hold it until a capsule sweep finds ground (30 s limit). Debug only; a large jump can land in unloaded terrain, so move in steps of a few hundred metres. Leaving the play area (about 1100 m east of the base save's start) makes the game reload its checkpoint |

`hit-enemy`, `story-*`, `reload-save`, `ride-test`, `dump-*`, `skin-cache-state`, `net-*`, `trace-*`,
`stream-*`, `move-by`, `fast-travel`, `interact`, `minimap-probe`, `time-probe`, `anim-mirror-*` and `mission-*` work without `begin`. The research commands only read and log, except
`mission-act` and the experimental `net-*` commands, which drive the engine's own
networking, and `anim-mirror-on`/`-bare`, which spawn one display-only clone; see [REPLICATION-RESEARCH.md](REPLICATION-RESEARCH.md).

`mission-act` looks the function up on the live `BendJobManager`, then
`BendGameMission`, unless a class is named (`IND_Jobscript_C.MedBoxObtained`).
A named class with no live instance falls back to its default object for static
functions only (`BendGameplayStatics.SaveGameOW - bCriticalSave=1`).
A job name as the class (`IND-JobData.CompleteTheJob`) calls that active job's
script actor; `ActiveMission.<Function>` calls the running story mission's
script (`BP_MissionScriptBase_C`), and `ActiveMission.?` logs its functions
with their parameters. An underscore also matches a space, since Blueprint
names may contain spaces: `ActiveMission.Start_Ending_Mission` ends the
current story mission.
`ObjectName` fills the first object parameter by exact object name (for example
`IND-JobData`). Named parameters may be Bool, Byte, Int, Float, Name or Object.
The parameters are logged again after the call, which shows out values.
For example, `IND_Jobscript_C.UpdateJobObjectiveStatusAndProgression -
ObjIdentifier=IND3 ObjState=0` targets the class method; do not separate the
class and function with a pipe.

The experimental `net-*` path reads these `[Research]` options from
`TheysGone.ini` at startup (all off by default):

| Option | Side | Effect |
|---|---|---|
| `ClientNavigation=1` | guest | Recreate the navigation system after `net-connect`, so Bend's door code does not crash |
| `PawnReplication=1` | both | Restore the stock `ACharacter::GetLifetimeReplicatedProps` on Bend's character classes, which Bend replaced with an empty function. Without it, pawns replicate nothing after spawning |
| `BendHealthReplication=1` | both | Requires `PawnReplication=1`: additionally register `BendPawn.Health` with no lifetime condition. Set identically before `net-listen`/`net-connect` and restart both games to change it. This tests property transport only; Bend's native `OnRep_Health` virtual implementation is empty |
| `ClientPossess=1` | guest | Run Bend's `Possess` on the client during `net-takeover`, which creates the player navigation object (`CancelCurrentPlayerNavigation` crashes without it) |
| `ClientAuthoritativePosition=1` | host | Accept the guest's position (`ClientAuthorativePosition`, `MAXPOSITIONERRORSQUARED=1e12`). Bend moves by animation root motion, which the server does not reproduce for a remote pawn |
| `GuestPawnClass=` | host | Pawn class for `net-possess` |
| `WalkTarget=remote` | host | `net-walk` drives the remote guest's pawn |
| `WalkConsume=1` | any | `net-walk` consumes the movement input itself after each step |

Enemies are shown as pawn stand-ins by default since 2026-12-14: a pawn of
the enemy's own class without AI or collision, fed the movement, AI move
request and anim state (`DMMO`, 15 Hz) and the one-shot, class, look and
death events (`DMEV`), and dressed with the owner's materials (`DMMT`,
`DMSC`). The owner sends bone poses only until the receiver acknowledges its
stand-in. `[Research] PawnEnemies=0` on either side (read at startup) falls
back to pose replicas for comparison runs; over Steam a dozen pose replicas
exceed what Steam accepts. The `perf: stand-ins` log line counts
motions, events, one-shots played and stand-ins spawned.

`[Research] AttackTrace=1` logs the first three fire, melee and damage events per class as `attack-trace:` lines while a partner stand-in exists. Research only; it showed nothing in its one lab run.

`[Research] GuestCutscenes=1` (guest, experimental) asks the game to play the
host's mission cutscene on the guest; so far it has no effect, and the
default is a notice.

`[Research] CrowdDisplay=1` requires `DebugTools=1` on both games. It is a
display-only horde prototype: it samples at most 256 body indices,
uses one loaded mesh and looping animation for all replicas, and does not
forward crowd hits or establish protection from unseen damage. Use only in
isolated lab clones; it is not a playable horde implementation. The host
faults seen in the first runs came from crowd handles the plugin did not
release; `ue::CrowdMemberHandle` now releases them (one clean run since).

`COOP_GUARD_ALLOC=1 bash build.sh` writes `package/TheysGone-guard.asi`, a
diagnostic build in which every plugin allocation ends at an inaccessible
page and freed blocks stay decommitted for a while. A write past a block or
a use after free then faults where it happens, and the fault log names the
code. It is slow; deploy it only on the instance under suspicion.

Debug sessions block saving and change damage, so they normally refuse to start,
and end, during missions and cinematics: a mission's checkpoint saves and save
blocks could capture test state or be overwritten when `end` restores saving.
`[Research] DebugInMissions=1` allows them during missions (cinematics stay
excluded) and logs a warning at `begin`. Use it only on lab clones, whose
saves are thrown away.

Commands go through a file mailbox. The helper atomically writes
`TheysGone-debug.ini` (`[Debug] Command=…, Request=<new number>`) next to
the ASI. The plugin polls it every 0.5 s on the game thread and writes
`TheysGone-debug-result.ini`. Requests already present at startup are
ignored. Only the commands above are accepted, and nothing can be sent over
the network.

A session needs a living player on foot, outside missions and cinematics.
It ends automatically on death, a pawn change, mounting a bike, a mission or
cinematic, or after five minutes without a command. Packs are **not** native
hordes. The game's horde functions are tied to saved horde progress, so they
are deliberately not used. Blocking saves reduces risk but is not a sandbox:
use a backed-up or disposable save.

`kill-owned-enemy` reports an error if native damage does not actually kill
its owned target. A grapple/melee death-blow guard can clamp Health to 1;
for an isolated death-replication test, damage a fresh enemy before it
engages a player rather than bypassing that guard. `BendHealthReplication`
can deliver final Health and tear-off without restoring the guest's mesh,
dying animation, or corpse cleanup; see runs N/O in
[REPLICATION-RESEARCH.md](REPLICATION-RESEARCH.md).

## Remote game-session controller

[`tools/game_remote.py`](../tools/game_remote.py) is a small Linux/Windows
helper for controlling an active game session and retrieving screenshots. It
uses only the Python standard library (optional gamepad support adds
`python-evdev` or `vgamepad`), so on the gaming PC it runs with plain
`python3`, an exception to the Poetry rule. It is separate from the mod and
exposes only health, PNG capture, and a bounded allowlist of
keyboard taps, relative mouse moves, mouse clicks, virtual gamepad taps/stick
and trigger input, and waits. It has no shell, file, process or
arbitrary-command endpoint. Each tap releases its input and each analog input
returns to neutral even if an action fails.

**Linux:** the gaming PC needs Python 3.11+, `ydotool`/`ydotoold`, and either `grim`
(Wayland, including compatible gamescope sessions) or `scrot` (X11). The
`ydotoold` service and `/dev/uinput` permissions must be configured for the
same user/session that runs the helper. Virtual gamepad support additionally
requires `python-evdev` and working `/dev/uinput` access; `/v1/health` reports
whether it initialized. Screenshot capture may depend on the compositor
allowing capture of the game display; verify it in the actual session before
relying on it.

Other capture backends: `--capture spectacle` uses KDE's screenshot utility
without opening its UI. `--capture ffmpeg-x11` uses FFmpeg's `x11grab` for
an X11/XWayland game; it requires the game's `DISPLAY` and a readable
`XAUTHORITY` from the same session, and sees X11 content only, not native
Wayland windows or compositor overlays. `--capture gamescope` (with
`WAYLAND_DISPLAY` set to the gamescope socket, such as `gamescope-0`) uses
`gamescopectl screenshot` and captures the compositor's actual game output;
prefer it in gamescope sessions, where X11 capture can return black images.
Inspect the returned PNG before relying on any backend.

**Windows:** Python 3.11+ is sufficient for keyboard/mouse input and PNG
screenshots. The helper automatically selects native `SendInput` (physical
scan codes and relative mouse events) and Windows PowerShell/System.Drawing
capture; `ydotool`, `grim` and `scrot` are not needed. `--capture windows`
selects this explicitly. Run it in the logged-in, unlocked gaming session,
with the game focused and at the same elevation level. Windows can block
input into a more privileged application. Prefer borderless/windowed mode
if exclusive fullscreen produces black screenshots.

Windows virtual Xbox 360 input is optional: install the Poetry extra with
`poetry install --extras remote-windows`, provision its ViGEmBus driver, and
pass `--windows-gamepad` when serving. ViGEmBus is a legacy, retired driver;
it is not needed for keyboard/mouse control, and the helper never installs
drivers itself. Enabling gamepad support without a working package/driver
fails at startup rather than pretending the controller is connected.
`/v1/health` reports the selected input/capture backends and gamepad status.
Stick Y is down-positive on both platforms; Windows maps it to XInput's
opposite convention.

Create an auth token on each PC and a TLS certificate with that machine's LAN
IP or DNS name in its subject alternative names. Keep the private key and
token private; securely copy the token and public certificate to the
controller machine, not the TLS private key. Certificates can be generated
on a machine with OpenSSL and securely provisioned to the gaming PC:

```sh
python3 tools/game_remote.py create-token ~/.config/theys-gone-remote.token
openssl req -x509 -newkey rsa:3072 -sha256 -days 30 -nodes \
  -keyout remote.key -out remote.crt \
  -subj "/CN=days-gone-test-pc" \
  -addext "subjectAltName=IP:192.168.1.50,DNS:days-gone-test-pc"
chmod 600 remote.key
python3 tools/game_remote.py serve --host 0.0.0.0 --port 8765 \
  --token-file ~/.config/theys-gone-remote.token \
  --capture grim --tls-cert remote.crt --tls-key remote.key
```

Use `--capture scrot` for an X11 session. The server refuses non-loopback
listeners without TLS and requires the token for every endpoint. The
controller trusts the certificate explicitly:

```sh
python3 tools/game_remote.py control --url https://192.168.1.50:8765 \
  --token-file ./pc.token --ca-cert ./remote.crt health
python3 tools/game_remote.py control --url https://192.168.1.50:8765 \
  --token-file ./pc.token --ca-cert ./remote.crt screenshot ./host.png
python3 tools/game_remote.py control --url https://192.168.1.50:8765 \
  --token-file ./pc.token --ca-cert ./remote.crt actions \
  '[{"type":"key","key":"w","duration_ms":300},{"type":"mouse_move","dx":30,"dy":0}]'
```

On Windows, create the token and start the helper from PowerShell after
provisioning the TLS files (the certificate must contain this PC's actual
IP/DNS name):

```powershell
$token = "$env:LOCALAPPDATA\TheysGone-remote.token"
py -3 tools/game_remote.py create-token $token
$identity = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
icacls $token /inheritance:r /grant:r "$($identity):(F)"
icacls .\remote.key /inheritance:r /grant:r "$($identity):(F)"
py -3 tools/game_remote.py serve --host 0.0.0.0 --token-file $token --tls-cert .\remote.crt --tls-key .\remote.key
```

Use a private-network-only firewall rule if Windows prompts or blocks the
port; do not disable the firewall. The client can run on Linux, Windows or
macOS, independently of which OS the gaming PC runs.

Gamepad actions use names such as `south`, `start`, or `lb`; stick coordinates
range from -32768 to 32767 and automatically return to center after the
requested duration:

```sh
python3 tools/game_remote.py control --url https://192.168.1.50:8765 \
  --token-file ./pc.token --ca-cert ./remote.crt actions \
  '[{"type":"gamepad_stick","stick":"left","x":0,"y":24000,"duration_ms":400},{"type":"gamepad_button","button":"south","duration_ms":100}]'
```

An omitted `--host` listens only on loopback, and plain HTTP is accepted only
for loopback control. Keep the helper on a trusted private network, stop it
when testing is over, and do not forward its port publicly. Test health,
screenshot, a short movement tap, a camera turn and input release on each
machine before using it for replication experiments. Its action contract is
covered by `make test`; screenshots and input injection still require
verification on the actual gaming compositor.

## Native CO-OP menus and discovery

`MenuDiscovery=1` enables a read-only native UI report. Press **F6** while
the main menu or pause menu is visible to write
`TheysGone-menus.txt` beside the plugin. Each capture replaces that
report. It lists loaded menu/widget classes, their reflected functions and
parameters, and live widget references. It also logs the main menu's
confirm, page-selection and mouse-row events. This diagnostic is separate
from the native CO-OP integration, which is enabled without it.

On build 19221447 under Proton, the main menu is the UMG instance
`UI_MainMenuWidget_C` from
`/Game/Libraries/UI/Blueprints/Menus/MainMenu/UI_MainMenuWidget`.
Its native assets include `MenuInteract_MainMenu0` through
`MenuInteract_MainMenu9` and `TextEntry0` through `TextEntry9`.
The observed main page had six options, ten text fields and
`MaxMenuOptions=6`. Relevant reflected entry points include
`OnConfirmPressed`, `ConfirmSelection`, `SetCursorPosition`,
`UpdateSelectedPageOptions` and `MainLabelUpdate`.

The plugin inserts CO-OP above the title menu's quit row, inside the existing
`MenuOptionNames_Text` array, without reallocating engine storage. While open,
co-op pages temporarily replace those labels. The engine still draws the
widgets, focus, sounds and mouse targets; confirm/back actions are intercepted
and routed to the session model. Start restores the original rows and invokes
the game's Continue action. This starts only the local game, not both clients.

The pause menu uses a different widget, `OptionsTopMenuWidget_C`, and its
`OptionsCategoryWidget` list (`UI_CategoryMenuWidget_C`). CO-OP is inserted above
the two quit options. Highlight/activate callbacks after that index are remapped
to the original `ActiveMenuProfile` index. Pages reuse the native category
entries, `OptionsTitle`, and `SetSelectionStatusText`. Fresh FText references
must be created before shifting category labels: shallow copies can lose
their last reference while the engine replaces the preceding entry.

`session.hpp` holds the menu rows, bounded event log, visibility rules and
versioned `TGGB` discovery beacons, covered by `make test`. `Transport=menu`
starts offline and lets CO-OP choose LAN or Steam. `Transport=udp` retains
automatic LAN startup from `PeerHost`. LAN hosts broadcast their name, port,
session and open/full state once per second; stale entries expire after 4 s.
Steam supports invite-only/friends/public visibility, friend listings and
filtered public search, with a two-member limit. Steam joining uses the
Steam API, not an IP-address connection.

**PLAYER SETTINGS** (`Page::Settings`) is reached from the CO-OP root page and
the lobby page, above BACK. Native rows are plain labels, so each row carries
its value in the label (`JACKET: OCEAN`, `CAP: ON`, `ALLOW A PASSENGER: OFF`)
and activating it cycles the value (`CycleJacket`, `CycleTrousers`,
`CycleCapColor`, `ToggleCap`, `TogglePassengers`), saves `TheysGone.ini` and
rebuilds the rows. `FRIENDLY FIRE` is added only while in a session in the pause
menu; `ToggleFriendlyFire` arms on the first press (`PRESS AGAIN TO ENABLE`),
enables on the second (`ON - LETHAL`) and disables on one press; any other
action disarms it. `View::notice` appends friendly-fire state, save-transfer
status and settings errors to the status text; new errors are also sent as a
HUD notice. The rows and labels (`BuildRows`, `PageTitle`) are covered by
`make test`; one-PC lab runs covered the page in both menus.

The event log records hosting, connecting, connected and disconnected/left
events. Lobby pages show recent events. The title log and transient gameplay
log are native UMG TextBlock/Image children, using the game's font; the pause
menu uses its existing status-text widget. The gameplay log expires after
six seconds. This is not a typed chat protocol.

The title panel is attached to `Menu_Layout`; the gameplay panel is attached
to `UI_HudWidget_C.CanvasWrapper` on the left edge, between the objective
tracker and the health/weapon widgets, and copies the font of the HUD's own
`WarningText`. Every event is also written to the log as `session event: ...`.
Disconnects are reported once, for the name that was announced as connected. Widgets are constructed with reflected
`GameplayStatics.SpawnObject`, owned by the respective WidgetTree, attached
with `AddChildToCanvas`, and retained against garbage collection. Calling the
stock HUD `AddNotification` wrapper did not visibly display these messages,
so the implementation does not rely on that path. Failed notification
dispatch is logged and retried rather than silently acknowledged.

If the original Steam host leaves, the session ends instead of migrating
campaign authority. There is no synchronized ready/start handshake or
host-authoritative mission replication, and save transfer is not required to
open a lobby. What has been tested live, including the still-unverified Steam
invite acceptance, is in the [co-op roadmap](COOP-ROADMAP.md) and the
[research log](REPLICATION-RESEARCH.md).

## Mission and save discovery

Set `MissionDiscovery=1` in the INI and restart to trace mission-, objective-,
checkpoint-, save-game-, load-game-, and player-profile-related Unreal
`ProcessEvent` calls. The log records each unique class/function signature once,
including parameter names, reflected types, offsets, and sizes. It does not log
parameter values, suppress calls, block saves, or change game state. Disable it
after collecting a bounded log; tracing is for identifying runtime call
signatures, not proof that a call safely controls campaign loading or saving.

The trace is deliberately diagnostic. Do not test guest save suppression or
join behavior on a valuable campaign until the relevant lifecycle has been
verified and the save files are backed up. Offline strings and function names
are leads only; they do not establish call order, ownership, or side effects.

### Save and load lifecycle (verified on build 19221447)

Observed with `MissionDiscovery=1` and file timestamps under Proton:

- The main menu is drawn over an already-loaded `ORWorld`. `BP_MissionManager`
  and mission conditions run there, and the game writes `checkpoint.sav`
  (`OnGameSaved` type 0) and `profile.sav` while the menu is idle.
- **Continue** does not travel to another level. It fades to black,
  broadcasts `ReceivePreSaveGameLoaded(bIsCheckpoint)` to a few hundred actors,
  loads in place (about 7 s), then broadcasts `ReceivePostSaveGameLoaded`.
- Right after a load, the game writes `profile.sav` and an `autosaveNN.sav`
  (`OnGameSaved` type 5). The R quicksave writes to the same autosave rotation.
- The native load and save calls are not visible to `ProcessEvent`; only the
  Blueprint events around them are.
- Saves are written directly with `CreateFileW` (no temporary file and rename)
  below `Saved\<SteamID64>\SaveGames`.
- A save from another Steam account loads normally. Saves are not tied to the
  account that wrote them.

`GameMode.SetSavingBlockedByBlueprint(true)` is **not** a save boundary.
With the flag held from controller creation onward, the game still wrote
`checkpoint.sav` and `profile.sav` at the main menu. Debug and passenger
sessions still set the flag, but only to reduce mid-session autosaves.

### Guest save sandbox (`HostSave`)

With `HostSave=1` (the default) the plugin patches the game executable's
KERNEL32 imports for file creation, writes, mappings, deletion, renaming
(`MoveFileW` and rename-by-handle), attributes and directories
(`src/coop/save_guard.cpp`) at startup, in **passthrough** mode: nothing is
redirected while you play alone or host. On joining another session, the guard
attempts to activate and redirect supported writes below `Saved\...\SaveGames`
into `TheysGone-guest-saves` next to the plugin. The sandbox is reset on each
activation. After the session ends it
stays active until the player has been on the title menu, outside every
session, for 3 seconds (`UpdateSaveGuardRelease` in `coop.cpp`); no world is
loaded there. Until then the title menu holds CONTINUE and LOAD GAME
(`HoldTitleMenu`). The release rebuilds the title menu's rows for the player's
own saves, and the next join requests the host's save again. Loading the guest's
different story progress after release passed an earlier one-PC test; the
latest changes need retesting, and save contents beyond story remain unverified.
Keep backups.

The game finds saves in `Saved\<Steam ID>\SaveGames` only when Steam
initialised at startup (the Steam online subsystem sets a global user ID); a
game without a Steam user uses `Saved\SaveGames`. The lab's second game shares
the host's Steam account, so it has no Steam user and `tools/lab/lab.sh` seeds
both folders. Use `save-probe` to see which files the game reads.

If hook installation or sandbox activation fails, the guest leaves the session
immediately (`UpdateGuestSaveProtection` in `coop.cpp`, rule
`GuestMustLeaveUnprotected` in `save_policy.hpp`), logs `save guard: sandbox
unavailable; leaving the session`, and shows *Join blocked* in gameplay. A
title-menu warning remains until another join or the player's own game starts.
Its on-screen visibility passed the `saveguard` scenario on one PC over LAN;
Steam and two PCs have not tested it. On leaving a session with the sandbox
active, the guest is told it lasts until the title menu.
To test the failure path, set `DebugFailSaveGuard=1` with `DebugTools=1`; the
sandbox then refuses to start. Passed a one-PC lab run on 2026-11-06.

- Writes are copy-on-write: modifying an existing save first copies the
  original into the sandbox.
- Reads prefer the sandbox copy and otherwise fall back to the real file,
  unless the name was deleted or the host save was adopted.
- Hooked file deletes and `MoveFileW` hide the original name from direct reads
  and exact lookups until it is recreated. Pinned host saves stay visible.
  Failed operations do not reveal a deleted name; wildcard listings have the
  limitation below.
- Renaming a sandbox copy through a handle hides its original name, inside or
  out of SaveGames. Renaming a pinned host save or the sandbox root is denied.
  Relative destinations, including `RootDirectory` forms, are resolved once
  before guarding; unresolvable ones are refused.
- Writes, file-information changes and new mappings through handles to real
  saves are denied; this includes read-only mappings. Disk handles whose
  paths cannot be resolved are also denied for these operations.
- Activation attempts read-sharing locks on existing files in the local
  `Saved\SaveGames` and `Saved\<account>\SaveGames` trees, and rejects
  malformed folders, reparse points or incompatible open handles. The locks
  last until release. A synthetic Wine test showed an existing writable view
  blocked activation, even after its file and mapping handles were closed.
- The path rules are pure functions in `src/coop/save_policy.hpp`, covered by
  `make test`.

Verified live: across menu idle, Continue, the post-load autosave and a manual
quicksave, every write went to the sandbox. The SHA-256 of every real save was
unchanged afterwards. Copying another account's saves into the sandbox at the
main menu, then pressing Continue, loaded that account's progress. That is the
basis for a host-to-guest save transfer.

Known limits:

- Until a host save is adopted, wildcard directory listings (the **Load Game**
  list) still show only the real folder.
- Only the executable's own imports are hooked.
- The locks have not been tested on native Windows. Pre-existing views outside
  the enumerated trees, already-pending writes and files created after
  enumeration remain unverified.
- While the guard is active, guest progress is disposable, even after
  disconnect. Set `HostSave=0` to play your own save instead.

Back up `SaveGames` before experimenting anyway.

### Host-to-guest save transfer (`HostSave`)

The guest starts from a copy of the host's save:

1. A connected guest sends a `DGSV` request every second.
2. The host picks the `%LOCALAPPDATA%\BendGame\Saved\<account>\SaveGames`
   folder with the newest `profile.sav`. It reads every `*.sav` file (retrying
   if a file changes while being read) into one bundle: a file table with
   names, sizes and per-file SHA-256, then the contents. Bundles are built on
   a worker thread: on request, and 3 s after the host enters gameplay or
   saves outside a story mission. A snapshot is reused for 30 s and until
   the next host save. During a story mission the host serves the snapshot
   it built in the open world instead, because a mission-start save would
   start the mission on the guest.
3. The host answers with an offer (transfer id, size, bundle SHA-256). The guest
   pulls 1 KB chunks by index, 24 per tick, and pulls missing ones again after
   0.5 s. Nothing is pushed unasked, so loss and reordering only cost retries.
4. The guest checks the bundle digest and every file digest and name, then
   adopts it: the sandbox is replaced with the host's files and the guard
   switches to **exclusive** mode. Reads no longer fall back to the real
   folder, and wildcard listings show the sandbox. On a cleanup or write
   failure, the partial bundle is quarantined and a fresh recovery sandbox
   allows reads of the guest's own files while redirecting writes. If that
   sandbox cannot be prepared, hooked `SaveGames` access is blocked until release.
   A failed bundle is never marked adopted or pinned.
5. Adopted files are **pinned** until a load that started after adoption
   completes (`ReceivePreSaveGameLoaded` ... `ReceivePostSaveGameLoaded`).
   Adoption waits while a load is already running. While pinned, game writes to them go to
   `TheysGone-guest-saves-discard` and deletes are ignored, so the menu's
   own `profile.sav`/`checkpoint.sav` writes can't replace the host's files
   before Continue.
6. A guest already in gameplay reloads in place with
   `BendGameMission.ReloadBecauseOfJobFailure`; at the title menu, Continue
   loads it. After the load the pins are released, the guest's autosaves go
   to the sandbox, and the guest is teleported to the host once both are in
   game.
   While host saves are pinned, the log records `.sav` opens with the
   sandbox path, access, disposition, and open result (up to 128 per
   adoption). `ReloadBecauseOfJobFailure` may return false even when its
   asynchronous load later succeeds; use the verified story signature as the
   result.

If verification repeatedly fails or a bundle cannot be installed, the guest
leaves rather than continuing on a partial host save. A title-screen warning
widget persists until another join or gameplay; one paired-lab
adoption-failure run showed it below the splash immediately and ten seconds
later. A guest already in gameplay attempts to return to the title with the
sandbox active until release. Before an automatic return, an adopted host
sandbox is quarantined and a recovery sandbox exposes the guest's own files
for protected reads. If recovery cannot be prepared, save access stays blocked
and the guest is told to quit to desktop instead of starting the return.

All datagrams carry the sender's session id and are ignored unless it matches
the connected partner. File names are limited to `[A-Za-z0-9_.-]` ending in
`.sav` (reserved device names such as `nul` or `com1` are refused), at most
32 files and 64 MB.

The transfer code treats saves as opaque bytes. The host shares its last
save on disk. Transfer and in-place reload have been verified between two PCs
over LAN UDP, but not over Steam; see the [co-op roadmap](COOP-ROADMAP.md)
for status and the [research log](REPLICATION-RESEARCH.md) for the runs.

### Story sync (`DMST`)

Each side samples a signature of `BendJobManager`'s jobs and missions every
3 s, including each job's objective index and every current objective ID/state
in active jobs
([`story.hpp`](../src/coop/story.hpp)). The host sends its live signature, the
signature at its last save, a save serial and a monotonically sequenced packet
every second; the guest ignores duplicate or stale packets. When a guest's
signature differs from the host's saved one for 6 s, and the host has saved
this session, the guest requests the host's save again and reloads onto it.
This syncs persisted progress through the save-resync fallback. Story packets
are version 3; both peers need a build with this version. With
`MissionObjectiveSync=1` on both peers and `HostSave=1`, the host also retries
uniquely identified completed objectives in sequenced `DMOB` packets every 3 s.
The guest applies those idempotently only after adopting the host save and
entering gameplay. Job start/completion, ambiguous IDs and failed applications
still rely on save resync. DMOB sends only completed (state 2) objectives, so
the option stays default-off.

Starting a job does not autosave by itself. Completing one autosaves only
after the host dismisses the MISSION COMPLETE reward screens, which block
saving (`IsSafeForOWSave` reason 12). Paired LAN runs covered one completed
objective over DMOB, save resync with DMOB disabled, and one job's start and
completion; see the [research log](REPLICATION-RESEARCH.md) and the
[co-op roadmap](COOP-ROADMAP.md).

## Shared enemies

Enemy sync is always on, so both PCs set `kSyncEnemies`:

- **Host.** Streams pose and appearance (`DPOS`, `DMEN`) for at most 16
  hostile and friendly companion pawns combined, normally within 80 m of
  either player. Kept enemies can remain beyond that radius. Hostile means a
  freaker or animal controller, or `BendAIController.IsEnemy(player)`;
  ordinary camp NPCs stay local. Companions are display-only replicas.
- **Guest suppression.** In standard mode, a joined guest with `HostSave=1`
  stops its own AI:
  `BendAmbientGenerator.OverrideGlobalSpawnLimitNEW(0)` and `ForceDespawnAll`,
  `BendAmbientSpawnArea.SetAreaActive(false)`, `BendCrowdGenerator.SetPaused`,
  and every other hostile pawn is returned to its pool with the generator's
  `DespawnUnit` (or `BendAIController.Despawn`). `K2_DestroyActor` does not work
  on pooled pawns: they come back. Pooled, unused pawns
  (`bPooledSpawn && !bPooledSpawnInUse`, native bitfield bools at
  `UBoolProperty`+0x78) are skipped. Everything is restored on leave.
- **Guest to host (`DMEH`).** A guest shot is tested along the camera ray
  against each replica's body; a melee hit must be within 4 m and in front.
  Both need a clear world trace. The weapon's damage goes to the host, which
  applies it with `ApplyDamage` to the real enemy, instigated by the host's
  controller. Hits are sent twice and deduplicated.
- **Host enemies to guest (`DMPX`).** Host AI only fights pawns, so the host
  spawns an invisible, brain-stopped `SwarmerPawn_C` with the player's faction
  that follows the guest's avatar. Every 0.5 s, enemies nearer to it than to
  the host get `SetAwarenessOfPawn` and `SetFactionValueOfPawn` for it, so
  they pick it as a target. Enemies already targeting it are skipped:
  repeating the calls kept a freaker standing 66 cm from it without ever
  swinging. During stealth missions
  (`kMissionStealth`) only enemies that already have a target get them, so
  the stand-in cannot alert a camp nobody has been seen by. Freaker hit tests only damage the player, so the
  host watches `AnimNotify_MeleeArmed_C.Received_NotifyBegin` through the
  ProcessEvent hook: a swing from an enemy targeting the stand-in within
  2.6 m sends a strike (swarmer 12, others 15-35, an estimate). Real damage
  the stand-in takes is forwarded too, capped at 400 per change. The guest
  applies strikes with `ApplyDamage`.
- **Guest-kept enemies to host (free roam, experimental).** The same `DMPX`
  path, accepted by either owner; design and status in
  [HOW-IT-WORKS.md](HOW-IT-WORKS.md#59-shared-enemies-and-combat).

Engine caveats: swing forwarding has no native contact, obstruction, dodge or
attack-outcome confirmation, and proxy-health forwarding has no damage source
attribution. Check for double delivery if an attack both triggers the notify
and damages the proxy. Disconnect cleanup resumes generators, but does not
snapshot and restore their individual pre-session pause/active states. Test
status is in the [co-op roadmap](COOP-ROADMAP.md).

### Reverse-engineering findings and failed approaches

These findings came from live inspection on build 19221447 under Proton,
using the reflection dump, object census and ProcessEvent trace described
above. They are observations for this build, not a recovered Unreal
multiplayer implementation.

1. **Separate hostile AI from camp NPCs.** Inspecting pawn controllers exposed
   `BendFreakerController`, `BendAnimalController` and `IsEnemy`. The shared
   enemy scan uses those checks rather than copying every `BendAIPawn`.
2. **Return pooled AI instead of destroying it.** `K2_DestroyActor` did not
   keep the guest's enemies gone. Controller inspection exposed
   `bPooledSpawn` and `bPooledSpawnInUse`; their native bitfield masks are
   read from `UBoolProperty` metadata at property offset `0x78`. Returning
   active pawns with `DespawnUnit` and pausing generators stopped the local
   duplicates.
3. **Give host AI a real target.** The rendered partner is a non-colliding
   skeletal actor, not a pawn. A spawned `SwarmerPawn_C`, with its brain
   stopped and faction set to the player's, supplies a target. Merely setting
   the faction was insufficient: `IsEnemy` reported hostility, but enemies
   still chose the host. Calling `SetAwarenessOfPawn(1)` and
   `SetFactionValueOfPawn(1)` every 0.5 s for streamed enemies within 40 m
   and closer to the stand-in than the host made the pack split targets.
   Repeating them for an enemy that already targets the stand-in stopped
   its attacks: with the host 60 m away, a freaker stood 66 cm from the
   stand-in for 90 s without a `MeleeArmed` notify. Only enemies with
   another target get the calls now.
4. **Wait for health initialization.** Giving the stand-in 5,000 health
   produced phantom damage when the engine subsequently initialized it.
   The implementation now waits 1.5 s, captures its settled health (160 or
   200 observed), forwards subsequent drops of at most 400 and refills to
   that baseline. Larger drops are logged and not forwarded.
5. **Observe swings when native collision does not deliver damage.**
   Freakers surrounded the stand-in and swung from as close as 68 cm, but
   its health remained unchanged with damage enabled. Tracing revealed
   `AnimNotify_MeleeArmed_C.Received_NotifyBegin`,
   `AnimState_AIMeleeAttack_C` and
   `AttackMgr_Swarmer_C.OnAttackerReachedSlot`. The implementation hooks the
   first event, resolves its mesh parameter's owning pawn, checks that the
   controller targets the stand-in and checks the 2.6 m range. It forwards
   estimated damage at notify time; this is not proof of a native hit.

Current base damage estimates are 12 for swarmers/newts, 35 for
breakers/reachers, 20 for wolves/ragers and 15 otherwise. These are not
measurements of the game's attack damage. Only the swarmer path has been
verified live; other classes still need their notify and damage behavior
checked.

### Combat delivery and authority

[`enemy.hpp`](../src/coop/enemy.hpp) defines a 24-byte `DMEH` hit packet
(session, entity, sequence, attack kind and damage) and a 20-byte `DMPX`
strike packet (session, sequence and damage). Both have their own version,
reserved fields and positive damage limit of 1,000. Receivers validate the
packet and current partner session; a 64-entry sequence window suppresses
duplicates. Each hit is sent immediately and once again after 0.1 s.
There is no acknowledgement or retry beyond that second send, so losing
both copies loses the hit.

The guest selects hits against approximate bodies, not native enemy hitboxes:
a 50 cm-radius standing body for shots, or range and facing checks for melee,
with a world obstruction trace. Weapon damage is the midpoint of the native
weapon damage range. The host checks the entity is still alive and in range
(150 m for shots; 8 m for melee, including latency allowance), then calls
`ApplyDamage`. The host does not independently reconstruct the guest's aim
or weapon damage; this remains a trusted-partner protocol. The game can
modify base damage: a 25-point debug hit reduced one swarmer by 18.75.

## Offline executable analysis

```sh
make inspect EXE="/path/to/DaysGone.exe" \
  MANIFEST="/path/to/steamapps/appmanifest_1259420.acf" > engine-inspection.json
```

This is read-only. It requires the executable's SHA-256 and the manifest's
build ID to match [`config/steam-19221447.json`](../config/steam-19221447.json),
then validates the PE structure. It reports reflection-string anchors and the
functions that reference them. The results are leads for analysis, not proven
engine addresses. The tool never attaches to a process or writes anything
except its report.

## Releases

Releases are automated with
[release-please](https://github.com/googleapis/release-please-action) and
[Conventional Commits](https://www.conventionalcommits.org/):

| Commit prefix | Effect (before 1.0) |
|---|---|
| `fix:` | patch release |
| `feat:` | minor release |
| `feat!:` / `BREAKING CHANGE:` | minor release (protocol-incompatible) |
| `docs:`, `ci:`, `build:`, `test:`, `chore:` | no release on their own |

1. Merge to `main`. The **Release** workflow opens or updates a release PR
   that bumps `version.txt`, `pyproject.toml` and `CHANGELOG.md`.
2. Merge the release PR. release-please tags `vX.Y.Z` and creates the GitHub
   release.
3. The same workflow builds the ASI with that version, packages
   `TheysGone-X.Y.Z.zip` with a SHA-256 file, creates a signed build
   provenance attestation and uploads both files to the release.
4. After the GitHub assets are uploaded, the reusable **Nexus Mods** workflow
   downloads that exact archive, verifies its checksum and GitHub attestation,
   and uploads it to [Nexus mod 1019](https://www.nexusmods.com/daysgone/mods/1019).
   It updates the mod version and changelog, keeps older versions available and
   disables mod-manager downloads because Vortex installation is not supported.
   A Nexus failure is reported without removing the GitHub release.

The **CI** workflow runs the tests and uploads a development build as a
workflow artifact on every push and pull request. Dependabot keeps the pinned
GitHub Actions and Python dependencies current.

Release PRs are opened with the default `GITHUB_TOKEN`, so they don't trigger
the CI workflow themselves. Their changes are limited to version and changelog
files.

### Nexus publishing setup and recovery

Configure these in the repository's **Settings > Secrets and
variables > Actions**:

- Secret `NEXUSMODS_API_KEY`: a Nexus API key belonging to an account with
  upload permission for the mod. Never put the key in source control or chat.
- Variable `NEXUSMODS_FILE_ID`: `8193009`, the existing file's **API File ID**,
  not its short unique ID.
- Variable `NEXUSMODS_MOD_ID`: `16333760627707`, the **Unique Mod ID**, not the
  page's game-local number `1019`.

The initial mod page and first file must be created on Nexus manually.
Subsequent stable releases publish automatically; missing credentials fail
explicitly. Nexus may still scan or moderate the file before it is downloadable.

For a non-publishing check of an existing release:

```sh
gh workflow run nexus.yml -f tag=vX.Y.Z -F publish=false
```

To upload an existing GitHub release after a failed Nexus job, run **Nexus
Mods** from the Actions tab with its release tag and **Upload to Nexus**
checked (or use `-F publish=true`). Check Nexus first: uploading is not
idempotent, so do not rerun an upload that already created the version.

The mod page text lives in `docs/nexus-description.bbcode`. After editing it,
push it with the **Nexus Mods page** workflow (`gh workflow run nexus-page.yml`),
which sets the summary and description through the experimental v3
`PATCH /mods/{id}` endpoint. The API cannot change the mod name, images or
tags; edit those on the website.
