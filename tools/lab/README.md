# Headless test lab

[`lab.sh`](lab.sh) runs Days Gone instances on one Linux/Proton PC without
touching the desktop or a real install, so paired co-op tests can be scripted.

- **Disposable clones.** `create` makes a reflink clone of an isolated game
  copy and its Proton prefix. Set `THEYS_GONE_LAB_BASE` to the folder holding
  that copy (`game/` and `prefix/`), and optionally `THEYS_GONE_LAB` for
  where clones go; `lab.sh help` prints the paths in use. Clones share disk
  blocks with the base, so they are instant and cost only what the test
  writes. The base is never written; `destroy` throws a clone away. Needs
  btrfs or XFS: `cp --reflink=always` refuses rather than making a 60 GB
  copy.
- **Headless display.** `start` runs the instance in `gamescope --backend
  headless`. Each instance gets its own Xwayland display (`key` sends
  `xdotool` keys to it only) and gamescope socket (`shot` takes a screenshot
  with `gamescopectl`).
- **Second Steam client.** With `--steam-home DIR`, the instance and a
  second Steam client run together in a sandbox, so that client and the
  desktop's run side by side on different accounts. bubblewrap gives it a
  private `/tmp`, `/dev/shm` and IPC namespace. `pasta` (from `passt`) gives
  it its own network namespace with internet access. Games find their Steam
  client on TCP `127.0.0.1:57343`, which only the first client to start can
  bind. In a shared network namespace a sandboxed game therefore signs in as
  the desktop's account. Steam resolves names itself from `resolv.conf`, and
  the host's stub resolver (`127.0.0.53`) is unreachable from the namespace,
  so pasta forwards DNS to `10.89.0.1` and the sandbox sees a `resolv.conf`
  naming it. Without that the client stays logged off while games still
  report its cached user. In the namespace `127.0.0.1` is the sandbox's own
  loopback: pasta forwards the clone's own UDP `Port` from the host, and
  sandboxed LAN guests reach a host on the lab's loopback through the gateway
  `10.89.0.1` (pasta keeps the source port). `lab.sh` uses `pasta` from `PATH`, else
  `$THEYS_GONE_LAB/bin/pasta` (override with `THEYS_GONE_LAB_PASTA`). The
  `passt` package can be unpacked there without root. Its display is reached
  through the X socket file in the sandbox's `/tmp`. Sign the client in once
  with `steam-login DIR`; the window opens on the desktop. The first sandboxed
  `start` gives that client a reflink copy of the base game, the desktop's
  app manifest and a library entry. Without them SteamStub stops the game
  with "Application load error 6:0000065432". Without `--steam-home` an
  instance uses the desktop's Steam client.

## Creating the base copy

The base is an isolated copy of the game and its Proton prefix; the lab never
reads the real install after this step. Put it on the btrfs or XFS volume
where clones will be made.

1. Close the game. Copy the install folder (for example
   `steamapps/common/Days Gone`) to `$THEYS_GONE_LAB_BASE/game`.
2. Copy the prefix `steamapps/compatdata/1259420` to
   `$THEYS_GONE_LAB_BASE/prefix`, so that `prefix/pfx` exists. This copies the
   saves too; the real ones are not touched afterwards.
3. Check the copy is the supported build: the SHA-256 of
   `game/BendGame/Binaries/Win64/DaysGone.exe` must match
   [`config/steam-19221447.json`](../../config/steam-19221447.json).
4. Leave the mod out of the base; `deploy` installs it per clone.

## Requirements

gamescope 3.16 or newer, `gamescopectl`, `xdotool`, `bwrap`, systemd user
services, `pgrep`, `flock`, Steam with Proton Experimental and Steam Linux Runtime 4
(`THEYS_GONE_STEAM`, `THEYS_GONE_PROTON` and `THEYS_GONE_RUNTIME` override
their paths). Automated scenario cleanup and screenshot text checks also
require Tesseract with English `eng.traineddata` and ImageMagick (`magick` or
`convert`). The native presentation focus diagnostic also needs `xprop`.
If the system Tesseract data is unavailable, put
`eng.traineddata` in `~/TheysGone-lab-tools/tessdata/` on the lab PC.
Two instances at 1280×720 used about 4.6 GB of video memory.

`labctl.py sync` and `run` refuse to replace the lab tools while a scenario is
active; deployments and scenario starts are serialized with a lock.
Before starting a scenario, the runner also refuses if a Days Gone process is
visible or any lab service is active, including services for other lab roots.
An uncheckable process or service state blocks the run. `labctl.py preflight`
performs the same idle check after `sync`; it does not check GPU capacity or
Steam authentication, and another process may start after the check.

## Paired session

```sh
L=tools/lab/lab.sh
export THEYS_GONE_LAB_BASE=/path/to/isolated-copy
S=/path/to/second-steam-home            # any empty folder for the second account
$L steam-login "$S"                     # once: sign in to the second client
for n in host guest; do $L create $n; $L deploy $n package/TheysGone.asi; done
$L config host Transport=udp PeerHost= Port=27777 PeerPort=27777 DebugTools=1 Discovery=0 PlayerName=Host
$L config guest Transport=udp PeerHost=127.0.0.1 Port=27778 PeerPort=27777 DebugTools=1 Discovery=0 PlayerName=Guest
$L start host
$L start guest --steam-home "$S"
$L enter host && $L enter guest         # splash, Continue, wait for gameplay
$L debug host status                    # any tools/debug_control.py command
$L shot guest /tmp/guest.png
# Quit both games through their own menus before cleanup.
$L stop guest; $L stop host; $L destroy guest; $L destroy host
```

`enter` uses Down to dismiss the splash without confirming a menu row,
invokes Continue when it is available, then waits until the player has health.
With `HostSave=1` the guest then downloads the host's save and reloads into
it. Both `enter` and `debug` require `DebugTools=1` in the disposable instance.
`enter` fails early with `startup stall` when the plugin logged network
startup but no first tick (`perf:`) within `THEYS_GONE_LAB_STALL` seconds
(default 120; healthy startups tick about 5 s later). This is the known lab
hang with a black screen. The game is left running for a menu exit or an
authorized stop.
The `key`, `hold` and `focus` helpers use the active Xwayland authorization
path from the systemd user environment.

The game polls held keys, so use `hold` for game controls (`$L hold host e`
mounts the bike; `$L hold guest F9` toggles boarding and dismounting). If a menu misses
a tap, use a short hold (`$L hold guest Down 0.6`) and verify the selection
with `debug guest ui-probe` before confirming it.

`stop` refuses to signal a running game. Once the game has exited, it can
stop leftover gamescope or sandbox helpers; `destroy` also refuses a running
or uncheckable instance. Service names are shared across lab roots, so `stop`
also refuses a service belonging to a different clone. A pre-existing clone
is never removed automatically by a new scenario. `crash <name>` is the
deliberate exception for crash tests: it SIGKILLs that clone's own
`DaysGone.exe` and nothing else. The plugin truncates its log at startup,
so before a scenario restarts a game it archives the earlier log as
`<name>-run<N>.log`.
If the native quit flow and a normal window-close request do not exit the
game, retain the clone and do not kill the process. A closed display window
does not prove the game exited; verify process exit and idle preflight before
starting another scenario.
If cleanup sees the native `LOAD FAILED` dialog, it sends no confirmation
and retains the running clone. The game can stack repeated failure dialogs, so
inspect the clone before starting another test.
At the title, cleanup advances the `FIGHT OR FLIGHT` Continue prompt only
after OCR identifies that exact prompt and the snapshot confirms loading and
the black-screen state have ended; it sends the key once before rechecking the
title splash.

## Scenarios

`scenario.py` (on the lab PC) or `labctl.py` (from the development
machine, over SSH) runs scripted scenarios and scores them PASS/FAIL from
each game's `snapshot` JSON and screenshots. Most use two games; the
single-game fake-host scenarios are identified below. Each run archives logs,
snapshots, screenshots, save hash baselines and `results.json`. Cleanup leaves
the session, returns to the title, verifies the Quit to Desktop row and
confirmation, and quits through the game menu. Save hashes are checked after
the games exit. Quit confirmation requires both the dialog heading and its
unsaved-progress warning; if full-frame OCR misses the small warning, cleanup
retries the existing enlarged center crop without relaxing those checks.
If exit or cleanup cannot be verified, the run cannot pass and
the affected clone is retained for inspection. A quit check's PASS establishes
that Return was sent at the visible quit confirmation, the processes stopped
and the plugin logged process detach; it does not rule out a crash during
shutdown. The runner also queries `journalctl` for this run's game coredumps
in each lab service. An unexpected crash fails the run; the known lab shutdown
crash is scored separately. Either retains the clone.
Missing or inaccessible records do not prove a clean exit. The clean shutdown
check remains SKIP without independent native-exit proof, even if gameplay
passes. The runner retains those clones rather than destroying
them; after verifying the processes have stopped, move them intact into the
lab archive before a new scenario reuses their names. The journal check is
best-effort: a report can be delayed or unavailable, and a crash need not
produce a coredump.

For opt-in Windows exit-code diagnostics, build and supply the supervisor:

```sh
make lab-exit-supervisor-build
tools/lab/labctl.py run shutdown --exit-supervisor build/lab-exit-supervisor/exit-supervisor.exe
```

For direct `lab.sh` use, set `THEYS_GONE_LAB_EXIT_SUPERVISOR` to that binary's
absolute path on the lab PC. Normal launches are unchanged without the opt-in.
The supervisor launches the game with the existing environment and working
directory, waits without terminating it, and atomically publishes its Windows
exit code with a fresh per-launch token. The runner rejects stale, incomplete
or mismatched reports; a nonzero game exit or OS game crash fails the run.
`stop` waits for a supervised launch's final report before stopping helpers.
A zero Windows exit does **not** prove clean native teardown: an isolated
title-screen run recorded zero despite an OS-reported game SIGSEGV. Clean
shutdown therefore remains SKIP without independent native-exit proof, and
clones remain retained. Archive them intact before reusing a name. The
supervisor's synthetic Proton controls do not establish Steam transport or
gameplay compatibility.

Title-join scenarios first reach the title without joining, wait for their own
startup writes to settle, and record a save baseline before joining over LAN.
Other scenarios start the guest in its own game and baseline its settled saves
before joining. These scenarios do not test automatic joining at launch. Lab
instances default to `Visibility=private`, so an automatically created Steam
lobby is not friends-visible; explicit scenario or `--config` values can
override this.

```sh
tools/lab/labctl.py sync
tools/lab/labctl.py preflight           # check for existing games and helpers
make build
tools/lab/labctl.py run coop            # sync, upload package/TheysGone.asi, start
tools/lab/labctl.py status              # nonzero if SSH, service state or output is unavailable
tools/lab/labctl.py wait                # exits nonzero for FAIL or INCOMPLETE
tools/lab/labctl.py fetch               # retrieve the archive even after a failure
```

For the story-companion catch-up fault investigation, run
`tools/lab/labctl.py run catchup --config Research.CompanionResourceTrace=1`.
This opt-in logs guarded UObject ownership/liveness, the assigned mesh, and
the global async-loading state, and records the component's active vtable
and build-specific `SetSkeletalMesh` virtual target for offline disassembly.
The vtable identifies the native callbacks dispatched by that setter; neither
address measures render-resource readiness. It writes a fresh guest reflection
dump to the run archive as `guest-reflection.txt`. `gpu-ready=unknown` is
intentional: the verified reflection API does not expose per-mesh GPU
readiness. `asset-loaded` reports whether the mesh has finished the async
loader (`RF_NeedLoad`/`RF_NeedPostLoad` clear); replicas wait for it, and a
mesh caught mid-load is logged as `stage=loading`. The check
"guest companion meshes assigned only after PostLoad" fails if any component
record shows otherwise. Access violations also include x64 register context.
These diagnostics do not change replica behavior, and global async-loading
state is not per-mesh readiness.

The verdict scores gameplay and save safety. `results.json` and the final
line also report `shutdown` separately: `CLEAN`, `UNVERIFIED` (no proof of a
clean native exit), `KNOWN` (SIGSEGV on the `IPC:CSteamEngin` thread with no
nonzero Windows exit code, which also happens without the co-op ASI) or
`FAIL` (any other crash or a nonzero exit, which also fails the run). Crashed
or unverified clones are always retained. Only the `shutdown` scenario fails
on a `KNOWN` crash.

An ASI `fault: exception` line recorded before cleanup fails gameplay even if
the OS has no crash record. The handler sees first-chance exceptions, so the
line alone does not establish whether the game recovered or terminated. A
missing or unreadable gameplay log makes the run INCOMPLETE instead.

`run` checks again before launching its service. A directly invoked
`scenario.py run` records INCOMPLETE without starting a clone if the lab is not
idle. Quit existing games through their menus before stopping their helpers.
If a native join may still be pending or its disconnect cannot be verified,
the runner retains both running clones without intentionally restoring debug
save protection. That protection can expire and is not guaranteed to persist.

| Scenario | What it scores |
|---|---|
| `shutdown` | One isolated game reaches the native title and quits through its menu; no gameplay or co-op is exercised |
| `horde-display` | Opt-in display-only experiment (`--config Research.CrowdDisplay=1`): wakes 100+ host crowd members, checks asset stability and compares matching host snapshot and guest actor positions within 2 m. Captures screenshots; animation/visibility and crowd combat are SKIP. This does not measure current-host latency or prove two-PC behavior |
| `tutorial-trace` | On a protected joined pair, traces the host's tutorial display events during a test-pack spawn, samples both worlds' pause state, captures screenshots and dismisses the host popup. Guest mirroring and both-player dismissal remain SKIP |
| `tutorial-census` | On an isolated host, records the live object census to identify loaded multi-page tutorial assets; does not display a popup |
| `tutorial-display` | On a protected joined pair, requests the loaded horde-behavior tutorial through the native UI, records pause and dismissal, and captures screenshots; natural triggering and guest mirroring remain SKIP |
| `tutorial-pair` | Opens the native horde-behavior tutorial on the protected host only, verifies the guest mirrors it, and checks that both worlds stay paused through guest-first and host-first dismissal; natural mission triggers and Steam/two-PC behavior are not tested |
| `tutorial-simple-pair` | Opens the loaded simple melee hint on the protected host, verifies the guest mirrors it, and checks that neither world pauses; natural mission triggers and Steam/two-PC behavior are not tested |
| `steam-tutorial-pair`, `steam-tutorial-simple-pair` | The paired tutorial checks over Steam between the two isolated accounts on one PC; natural mission triggers and two-PC behavior are not tested |
| `pair` | The title CO-OP menu and normal status are visible, both games reach gameplay, and the guest joins the host's save |
| `passenger-pair` | Starts from the isolated day-823 save, checks for a nearby unoccupied bike and uses the test-only `vehicle-enter` command for native driver-seat setup before the guest boards with F9. OCR checks Ride with and Get off, then verifies dismount restoration. Attack blocking, weapon placement, label cropping and two-PC behavior are not tested |
| `steam-pair` | The host (desktop account) opens a public Steam lobby; the title-screen guest (`--steam-home` account) joins it by ID. Scores lobby membership and partners, avatars, story, flashlights, time, weather, debug enemies, leaving to the guest's own save and a Steam hot-rejoin |
| `native-readiness` | Two solo games use the native-replication research settings and check for distinct initialized Steam users. Does **not** start a listener, join the guest, or test replication; missing initialization reports SKIP/INCOMPLETE. Joined-session teardown remains unverified |
| `native-join` | The sandboxed guest joins the host's `SteamNetDriver` listen server, takes over a host-spawned pawn, walks, checks a new swarmer proxy's appearance, movement and death after the host spawns, teleports and kills an enemy, holds 10 minutes, then returns its player, disconnects and checks both games and saves (`profile.sav` changes are allowed and printed). Proximity does not prove proxy identity; on-screen visibility remains SKIP |
| `native-combat` | Uses the same isolated native join and cleanup, then requests 10 swarmers from the ambient generator, samples newly active AI targets and attributes damage events to the host-owned guest pawn. It compares host and guest health, checks a uniquely nearby proxy candidate's mesh and captures screenshots. A recognized loading tip fails the gameplay check; otherwise visual confirmation remains SKIP. Proximity does not prove identity and no hit is not a pass |
| `native-presentation` | Without spawning enemies, captures two host screenshots per stage (plus guest screenshots after joining and takeover), host world state and passive swarmer-pool probes while solo, with both games solo, listening, joined and after guest takeover. At the listener, joined and takeover stages it also records per-instance compositor/X input focus and UI-probe widget ownership and flags. It sends host W input before joining and after takeover only while saving is blocked, comparing the same local pawn; little or no movement is inconclusive because focus or obstruction may prevent it. Widget flags do not prove on-screen rendering. A recognized loading tip fails the visual check; otherwise gameplay visibility requires manual inspection and remains SKIP |
| `native-loading-trace` | Hypothesis: the guest join invokes loading UI behavior absent from the host's idle listener. Uses the same protected setup to record a host baseline and separate host/guest ProcessEvent traces during the join, then captures joined presentation and tests host S input away from the earlier W direction. Read-only timing probes compare each world's pause state at the listener and joined stages; pausing after an unpaused baseline fails, while an already-paused or unreadable baseline is SKIP. Summaries count calls by class and function; each log also records up to 32 selected loading-related event entries in order with native executable caller stacks. Temporary verified Tick hooks can associate an event with an ambient generator and controller, and sample raw initialization fields and cumulative calls for the local generator and the generator that triggered widget construction. Samples compare each target with the world singleton and local controller's generator, read its actor-tick status and record tick caller stacks. Up to 512 loading-generator calls record entry/exit times, caller stacks and world-singleton associations; the scorer compares their intervals with each observed singleton pin. Missing calls, pin, caller, association, final count or hook restoration produce SKIP. Counts cover only hooked calls, not calls completed before the loading generator was identified, continuous state or complete dispatch coverage. Filtered events and Blueprint-internal calls can be missing, and tracing can affect timing. No guest takeover or enemy spawn is attempted |
| `native-loading-suppress` | Research-only hypothesis test: with the controller-singleton pin unchanged, suppress only `BendGameplayStatics.ShowLoadingScreen(true)` requests made by a `BendAmbientGenerator` Tick whose controller has a live network connection. A prologue-verified hook at the build-19221447 RVA is installed only during `trace-on` when `[Research] SuppressConnectedLoading=1`; the native function runs normally for all other calls. Requires nonzero suppressed-call counts on both games and captures joined screenshots for manual confirmation that both loading screens cleared. No takeover or enemy spawn is attempted; this test does not establish save or story ownership |
| `native-disconnect-cleanup` | One bounded hypothesis test: after a suppressed native join, track any server-side connected remote controller and destroy its linked `AmbientSpawnGenerator` when that controller disconnects. Requires a recorded generator cleanup, a live guest world after disconnect, and 50 seconds of host survival. The guest world check is independent of host survival; no campaign or two-PC behavior is tested |
| `native-listener` | Host only: probes an idle `SteamNetDriver`, waits 60 seconds and probes again, then tests return to the title with `DropStreamingStatus=0` and `DropLevelVisibility=0`. No guest joins; this is a teardown diagnostic, not a viable guest configuration. A failed return retains the running clone |
| `native-listener-drops` | The same host-only diagnostic with both streaming-RPC drops enabled. Drops now require a live controller `NetConnection`; local host streaming must remain intact. Earlier global drops left the host black on return to the title; a failed return retains the running clone |
| `saveguard` | A forced sandbox failure blocks the join, shows a persistent title warning and leaves the guest's own saves unchanged |
| `guard-burst` | A loopback fake host queues a first state and enemy strike together; a separate-save control proves the strike works, then a forced sandbox failure must block it |
| `guard-filesystem` | A read-only sandbox directory must cause a real cleanup failure and block the shared-save join |
| `guard-adopt-filesystem` | A title join must report an adoption cleanup failure and a protected recovery sandbox, show a warning and recover the guest's own save |
| `guard-adopt-hotjoin` | The same failure during an in-game join must show a failure notice, disconnect, retain the guard until the title and recover the guest's own save |
| `guard-adopt-solo` | The hot-join failure test with one disposable game and a fake host serving a copy of that game's saves; checks restored story identity, not a paired-game test |
| `guard-join-solo` | A disposable game joins a fake host serving its own saves, then leaves and checks its original story; tests successful adoption, not a paired-game session |
| `guard-join-divergent` | A disposable game joins a fake host serving a profile and later save without a main-menu save, checks for later story progress, then leaves and recovers its own story |
| `save-recovery` | A guest with different story progress hot-joins, leaves, and reloads its exact prior story progress |
| `save-recovery-autolan` | An automatic LAN guest starts offline, joins a later host save, receives the host's goodbye, and recovers its own story |
| `dropinout` | Join from the title, leave, own save again, hot rejoin. Then `lab.sh crash` kills the guest: the host must notice, keep playing and drop the avatar, and the restarted guest rejoins. Then it kills the host: the guest returns to its own save, the restarted host keeps its story and the guest rejoins |
| `steam-dropinout`, `steam-coop`, `steam-catchup`, `steam-midjoin` | The same scenarios with the sandboxed guest joining the host's public Steam lobby instead of LAN; a restarted host opens a new lobby |
| `coop` | Flashlights, time, weather, enemies, 100–800 m apart, a guest checkpoint reload, teleports, story |
| `replica-rebuild` | On a disposable pair, the guest travels to the 800 m region and checkpoint-reloads; then it requests 14 ambient Marauder AI pawns while separated. The test requires at least 8 selected local Marauders, waits for partial human-NPC mesh rebuilds, and checks fresh host snapshots for 20 s. If the target replicas do not appear, it reports SKIP/INCOMPLETE rather than passing |
| `story` | A guest joins a host further ahead, inside the host's next mission trigger; the host starts that mission |
| `catchup` | The host completes a job in free roam and the guest reloads onto its new save beside it; the guest waits while the host plays PBC2 into PBC3 |
| `midjoin` | A guest joins while the host plays PBC2: it gets the host's open-world save, runs no mission copy and stays beside the host into PBC3 |
| `travel` | The host fast travels: a guest nearby travels along and lands beside it with its bike; a guest 450 m away stays and teleports instead |
| `standin` | The host (god mode) spawns a pack, the guest steps into it and the host backs off 60 m in 30 m steps; swings at the guest's stand-in must reach the guest after the host has left |
| `pool-enemies` | The host spawns ten Swarmers from the game's spawn pool. The guest must show at least eight, spawn them as stand-ins with the owner's looks and materials (default) or apply the owner's materials to pose replicas (`--config Research.PawnEnemies=0`), and neither game may fault. The lab camera has no enemy in view, so how they render is checked on two PCs |
| `objective-text` | The host starts story mission 56 with a guest joined: the guest's HUD objective tracker must show the host's objective text, and the guest must be told about the host's cutscene; with `--config Research.GuestCutscenes=1` the guest also tries to play it |
| `job-recon` | Read-only, host alone on the day-823 save: writes the jobs, objectives, map icons and fast-travel points used to plan a mission run |
| `ambush-camp` | Exploration, not yet a pass/fail regression: host and guest travel to the uncleared ambush camp `IB_AZ_05`, the guest fights with debug hits, the host opens the bunker; checks job completion, the host save and guest catch-up |
| `marauders` | Exploratory: the host spawns six ambient Marauders and steps 70 m away; records whether the guest (no god mode) shows them and whether their attacks on its stand-in reach it. The damage check SKIPs when nothing hurt the stand-in. |
| `horde-pawns` | On the day-823 save the host wakes the horde and the guest joins it without god mode; every forwarded hit must come from an enemy the guest already shows as a stand-in, no pawn outside the stream may swing at it within reach, and hits by crowd members it cannot see must not reach it |
| `horde` | The host wakes 100+ natural crowd members; the guest must display them and must not take damage before horde replicas arrive; if crowd replication is missing, probe guest-local generation, manager spawn at an isolated collision-traced point and component-transform persistence. Group POI steering is skipped until full controller-state restoration can be verified; the former `Research.HordePoiControl` setting cannot enable it |
| `sleep` | At Iron Mike's, the guest's bedroll moves both clocks to dusk, then the host's moves both past midnight to morning (`interact` debug command) |
| `edges` / `edges-late` | The host alone walks out in four directions to find where the play area ends (base or later save) |

The filesystem-failure scenarios need a lab user that cannot delete a file
from a read-only directory; otherwise they report INCOMPLETE, not PASS.

For `native-loading-trace`, recognizable but malformed pin, loading-tick or
final-sample records make the timing comparison SKIP rather than being ignored.

`guard-join-divergent`, `save-recovery`, `save-recovery-autolan`, `story`, `catchup`, `midjoin`,
`travel`, `horde`, `sleep` and `edges-late` need a later save (`THEYS_GONE_LAB_LATE_SAVE`,
default `tools/saves/deck-missionstart-823.sav`, not committed). On the
base save the prologue's play area ends about 1100 m east of the start;
walking past it reloads the checkpoint.

Each run's archive holds the participating games' `TheysGone.log`, snapshots, screenshots
and `results.json`, plus `<name>-wine.log` (Wine output) and any UE logs or
crash folders. The shipping game writes no crash report of its own; the ASI
logs faults as `fault: exception ... at <module>+<offset>` (see
[Development](../../docs/DEVELOPMENT.md#build-and-test)).

## Limitations

- Paired lab scenarios use LAN UDP or Steam between isolated accounts on one
  PC. The host-only native listener does not test a guest join; use two PCs
  to test separate machines and real-network behavior, with
  [`tools/twopc/`](../twopc/README.md).
- Lab runs are one-PC paired tests, not two-PC tests. Record each run in the
  [research log](../../docs/REPLICATION-RESEARCH.md) and status changes in
  the [co-op roadmap](../../docs/COOP-ROADMAP.md).
- The desktop and sandboxed clients must be signed in to different accounts.
  One-PC Steam sessions have been tested with one account on each client;
  that does not establish two-PC connectivity.
- The splash needs a key press per instance; `enter` uses Down rather than
  confirming a menu row, and stops if Continue or a fresh gameplay status
  cannot be verified.
- Scenario cleanup never uses Enter to dismiss the splash. If the splash
  covers an already active menu, it navigates only after verifying the native
  Quit row and still requires the on-screen quit confirmation. Otherwise it
  retains the clone rather than selecting Continue.
- Scenario cleanup currently recognizes the English `QUIT TO DESKTOP` row and
  confirmation. A missing OCR tool, another language or an unreadable dialog
  leaves the game and clone running rather than guessing or killing the game.
- Saves live under `Saved/<SteamID64>`. `start` copies the base copy's saves
  for the account that will run the instance, read from that client's
  `loginusers.vdf`.
- An authenticated Steam guest needs a different account in the sandboxed
  client than in the desktop client; check after a reboot, since the desktop
  client may auto-login to the other one.
