# Co-op status and roadmap

The goal: a second player joins the host's save and helps with the host's
missions. Story progress stays on the host's save. This page holds the
**current status and plan only**; dated evidence, run details and history are
in the [research log](REPLICATION-RESEARCH.md). If this page and the log
disagree, the log's newest entry wins and this page must be corrected.

Reset on 2026-12-01: the previous roadmap had grown into a running log, and
several threads were repeating runs without changing the plan. The full
previous text is in git history (`git show c5bee5f:docs/COOP-ROADMAP.md`).

## Status at a glance

`one-PC lab` means two games on one Linux PC over LAN UDP, driven and scored
by [`tools/lab`](../tools/lab/README.md). It is good regression evidence but
does not prove two PCs, Steam transport or real network timing.
QA levels are defined in [DEVELOPMENT.md](DEVELOPMENT.md#qa-levels-and-evidence).

| Area | One-PC lab | Two PCs / Steam | State |
|---|---|---|---|
| Join from title, hot join, leave, rejoin | Automated: `pair`, `dropinout`, `coop`; over Steam between two accounts: `steam-pair`, `steam-dropinout`, `steam-coop`, `steam-catchup`, `steam-midjoin` (all passed; 1 earlier guest load fault, 1 Steam lobby loss) | CO-OP menu join PASS over Steam on two PCs (2026-12-13); leave and rejoin untested | Works on one PC; [Steam lab evidence](REPLICATION-RESEARCH.md#steam-drop-inout-crash-recovery-and-save-transfer-pacing-2026-12-03-one-pc-two-games-steam-and-lan) |
| Guest or host crash, then recovery | Automated in `dropinout` and `steam-dropinout`: either game is killed, the other keeps playing or returns to its own save, both rejoin with matching story | Untested | Works on one PC |
| Host-save transfer | Automated; 7.7 MB in 51–53 s over Steam with no send failures after the adaptive pull window ([evidence](REPLICATION-RESEARCH.md#steam-drop-inout-crash-recovery-and-save-transfer-pacing-2026-12-03-one-pc-two-games-steam-and-lan)) | 7.4 MB in 51 s with 0 send failures (2026-12-13, [evidence](REPLICATION-RESEARCH.md#two-pc-steam-baseline-of-the-core-loop-2026-12-13-two-pcs-steam)) | Works |
| Guest save safety (sandbox, recovery) | Automated: `saveguard`, `save-recovery`, `save-recovery-autolan`, `guard-*` | Not rerun since the recovery rework | Works on one PC; pause-menu return on a borrowed save is unvalidated |
| Avatars, animation, items, appearance, flashlight | Automated (`coop`) | Two-PC tested (no flashlight) | Works |
| Time, weather, shared sleep | Automated (`coop`, `sleep`) | Time/weather two-PC tested; sleep untested | Works |
| Story signature, catch-up, joining mid-mission | Latest traced `catchup` passed save adoption and scripted PBC2-to-PBC3 checks; companion setter/vtable captured; shutdown KNOWN, guest teardown unverified | One debug-driven job catch-up | **Intermittent failure**; original guest fault remains unexplained; mission participation and long campaign runs untested |
| Debug-spawned enemies (stand-ins, hits, kills) | Automated (`coop`, `standin`) | Up to 21 stand-ins over Steam (2026-11-08) | Works |
| Natural enemies (swarms) | Partial: 5 horde-class pawn replicas per `horde` run | 2026-11-06: none streamed, guest hurt by unseen enemies; fix untested on two PCs | **Unproven** |
| Natural hordes (crowd members) | Research-only display: 120 sampled positions matched twice; host faulted in both runs | Untested | **Broken**; [latest evidence](REPLICATION-RESEARCH.md#horde-display-stability-follow-up-2026-12-07-one-pc-two-games-lan) |
| Distance, checkpoint reload, teleports, fast-travel regroup | Automated (`coop`, `travel`) | Untested | Works on one PC; map fast travel untested |
| Shared menu pause, weapon wheel | LAN and one-PC Steam; modal barrier, both dismissal orders and simple-hint nonpause pass | One-PC Steam passed; separate PCs untested | Partial: natural triggers, dismissal semantics and packet-loss/reconnect remain unverified ([LAN evidence](REPLICATION-RESEARCH.md#simple-tutorial-hint-pause-retest-2026-12-07-one-pc-two-games-lan), [Steam evidence](REPLICATION-RESEARCH.md#tutorial-synchronization-over-one-pc-steam-2026-12-07)) |
| Passenger riding | `225150` showed the host on foot with the seat offer but no in-vehicle flag; native-entry attempt `230733` never reached gameplay because the host stayed at a black screen ([evidence](REPLICATION-RESEARCH.md#passenger-native-entry-setup-blocked-by-startup-2026-12-07-one-pc)) | Earlier two-PC custom attachment worked with attack, weapon, prompt and label defects; native seating unverified | Defective |
| Game shutdown in the lab | Both games SIGSEGV on menu quit, also without the co-op ASI; now scored `KNOWN`, separately from gameplay | Not observed | Lab environment issue; cause unknown |
| Native engine replication | `native-join` passed its scripted checks twice: Steam join, pawn takeover, a 10-minute hold with intermittent walking, nearby proxy movement and a proxy death state, disconnect and both menu quits. The nearby proxy had no skeletal mesh or animation ([evidence](REPLICATION-RESEARCH.md#crash-baseline-and-native-steam-join-2026-12-04-one-pc-two-games-steam)) | Historical movement and enemy replication experiments were partial | **Partial one-PC evidence**; enemy presentation is broken, combat and clean shutdown unverified |
| Host stability with far-region enemy replicas | 2 host access violations in 9 comparable `coop` runs; latest fault followed 14 enemy-replica mesh rebuilds after a guest checkpoint reload | Untested | **Unexplained**; [latest fault](REPLICATION-RESEARCH.md#standard-co-op-regression-after-guest-checkpoint-reload-2026-12-01-one-pc-two-games-lan), [focused test](REPLICATION-RESEARCH.md#targeted-human-npc-replica-rebuild-regression-2026-12-01-one-pc-two-games-lan) |
| Lab game startup | 3 hosts stalled at a black screen before gameplay; the latest clone remains retained because no safe menu exit was possible ([evidence](REPLICATION-RESEARCH.md#passenger-native-entry-setup-blocked-by-startup-2026-12-07-one-pc)). `enter` now fails within 120 s with `startup stall` when the 2026-12-01 signature appears (network startup, no first plugin tick) instead of waiting 600 s (unit-tested, not yet seen live) | Not observed | Intermittent; cause unknown |
| More than two players | — | — | Not supported: the protocol and session model are two-peer |

The `coop-20261201T185857` rerun passed initial co-op checks but lost the
session after guest checkpoint reload; the host faulted after 14 enemy
replicas finished lazy mesh rebuilds. The timing does not establish cause.
The next `coop-20261201T193031` run passed all 57 gameplay checks, including
the same reload, reconnection, teleports and story checks; the prior host
fault is intermittent, not fixed. Both runs' evidence is in the
[research log](REPLICATION-RESEARCH.md).

`pair-20261201T191738` verified join, avatars, story signature and both
menu-based quits, but the scenario returned FAIL because OCR did not
recognize the CO-OP menu visible in its archived screenshot. The title-tip
cleanup path passes unit tests; neither the pair nor coop run showed the
`FIGHT OR FLIGHT` prompt, so that specific live path remains unverified.
Shutdown was the known lab SIGSEGV in both successful menu-cleanup runs.

The separate `dropinout` run passed all executed leave, own-save return and
rejoin checks; it is INCOMPLETE because the two crash-injection checks were
skipped. `story` and `midjoin` both passed gameplay, including guest-save
restoration, joining an active PBC2 mission and staying connected through
PBC3. All are one-PC evidence only; shutdown remains the known lab SIGSEGV
where recorded.
The focused `replica-rebuild-20261201T130353` run then reproduced two partial
human-NPC rebuilds and passed its 20-second host-survival check once. The
intermittent access violation remains unexplained; this single pass does not
close it ([evidence](REPLICATION-RESEARCH.md#targeted-human-npc-replica-rebuild-regression-2026-12-01-one-pc-two-games-lan)).

## What went in circles, and the reset

1. **Hordes.** Since 2026-11-29 thirteen `horde` runs reconfirmed the same
   result (host 120 crowd members, guest 0) while trying native crowd
   controls: component transform overrides, manager spawns, POI steering.
   No reflected per-member position setter was found, the transform
   overrides missed by about 30 m, and POI steering has unrestorable pending
   state. *Reset:* stop rerunning `horde` until a new design exists. Treat
   crowd members as display replicas the mod owns (see item 4) instead of
   steering the guest's native crowd.
2. **Shutdown crashes fail every run.** Lab games crash during menu quit
   even with the co-op ASI removed, so every scenario now reports FAIL and
   a regression can no longer be told apart from this baseline. *Reset:*
   score gameplay and shutdown separately (item 1); keep retaining clones
   and never count a Windows exit code 0 as a clean exit.
3. **Save-guard hardening.** Many synthetic Wine rounds closed edge cases
   after the one-PC player paths already passed. *Reset:* freeze further
   hardening unless a live run or a reproduced bug shows a gap; the next
   evidence needed is two-PC.
4. **One-PC only.** Everything since 2026-11-08 is one-PC LAN. A "real
   co-op" claim needs a two-PC Steam regression of the core loop (item 2).
5. **The roadmap as a log.** Status entries kept every run. This page now
   keeps only status and plan; each run belongs in the research log.

## Next, in priority order

Each item names where to start and what proves it done. Do not rerun a live
scenario without a code change or a written hypothesis that a result could
change the plan.

**Direction (2026-12-13).** Native engine replication (item 3) is the
long-term architecture. The mod-owned path stays the playable fallback until
native replication passes every
[port gate](REPLICATION-HANDOFF.md#follow-up-gates-toward-campaign-co-op).
Work in this order:
1. Stability: the immediate blocker below, then the unexplained host faults
   (far-region replica rebuilds, horde display) and lab startup stalls.
2. A two-PC Steam baseline of the current core loop (item 2). Native
   replication must match or beat it.
3. Native replication: run one decisive loading-screen test (item 3
   *Next*), then the port gates.

New gameplay features on the mod-owned path (hordes, riding, campaign) wait
until the item 3 decision unless native replication fails.

**Immediate blocker:** a LAN `catchup` run recorded a guest access
violation just after a partial companion replica appeared, then the guest
stopped responding. The preceding `midjoin` survived a similar partial
replica. Session-only controls suppressing companions and waiting for all
advertised meshes each passed once, but do not establish the cause or a
production fix. The 2026-12-04 research-only trace now captures Skizzo asset
ownership and the active component vtable/setter. The latest guarded catch-up
passed gameplay in 599 seconds and observed the partial replica become complete;
the guest fault did not recur. Offline analysis of the supported binary
places the fault in the GPU skin cache (`r.SkinCaching`) creating a shader
resource view on a skin vertex buffer whose RHI resource does not exist, and
shows an async-loading mesh is findable before `PostLoad` creates those
resources. In the original fault run the head-only replica was built while
its loads were in flight. Replicas, materials, stand-ins, gear and vehicle
classes now wait until `RF_NeedLoad`/`RF_NeedPostLoad` clear. Follow-up
mid-join and catch-up runs both passed without `stage=loading` or a guest
fault; both still built a head-only replica while the other mesh parts were
missing, then rebuilt it after they loaded. These runs show that the head
itself was fully post-loaded, not that its GPU buffer was ready, and do not
demonstrate the guard prevents the fault. A later guest catch-up reported
`r.SkinCaching=1`; offline analysis traced the selected per-LOD section
factory to a mesh-buffer initialization/release path, but not the original
fault's resource lifetime or render-thread ordering. Establish those before
adding a readiness guard. If the fault recurs with `asset-loaded=yes`, test
`r.SkinCaching 0` as a diagnostic
([fault](REPLICATION-RESEARCH.md#guest-fault-after-story-catch-up-2026-12-01-one-pc-two-games),
[complete-mesh control](REPLICATION-RESEARCH.md#complete-companion-mesh-control-2026-12-01-one-pc-two-games),
[resource trace](REPLICATION-RESEARCH.md#companion-resource-trace-and-catch-up-verification-2026-12-04-one-pc-two-games-lan),
[active vtable](REPLICATION-RESEARCH.md#companion-active-vtable-and-native-callbacks-2026-12-04-one-pc-two-games-lan),
[PostLoad guard](REPLICATION-RESEARCH.md#companion-fault-path-and-postload-guard-2026-12-04-one-pc-two-games-lan),
[follow-up runs](REPLICATION-RESEARCH.md#postload-guard-midjoin-and-catch-up-follow-up-2026-12-04-one-pc-two-games-lan),
[skin-cache path](REPLICATION-RESEARCH.md#companion-skin-cache-setting-and-per-lod-path-2026-12-07-one-pc-two-games-lan)).

1. **Make lab verdicts meaningful again.** Report the gameplay verdict
   separately from a shutdown result, and mark a shutdown crash that matches
   the no-ASI baseline as a known environment issue rather than hiding it.
   Clones with crashes stay retained.
   *Start:* `tools/lab/scenario.py` (cleanup checks and verdict),
   [shutdown evidence](REPLICATION-RESEARCH.md#windows-exit-code-diagnostics-and-native-teardown-2026-11-30).
   *Done when:* `coop` reports a gameplay PASS with the shutdown crash shown
   separately, the scorer has unit tests, and a real gameplay failure still
   fails the run.
   *Status (2026-12-01): DONE.* The scorer and tests are in place, the
   `KNOWN` shutdown class was observed live, and `coop-20261201T115722`
   passed all 57 gameplay checks while reporting shutdown separately. Earlier
   runs proved host death and access-violation failures still fail gameplay.
   The separate host access violation during far-region human-NPC replica
   rebuilds remains unexplained; the passing run did not recreate those
   rebuilds
   ([log](REPLICATION-RESEARCH.md#separate-gameplay-and-shutdown-verdicts-host-fault-and-startup-hang-2026-12-01-one-pc-two-games-lan)).
2. **Two-PC Steam regression of the core loop.** On two PCs with
   [`tools/twopc`](../tools/twopc/README.md): join through the CO-OP menu,
   host-save transfer, avatars, flashlights, time and weather, debug
   enemies, leave and rejoin, story catch-up after a host save, and the
   guest's own save afterwards. Save-transfer pulls now adapt to the link
   and logged no Steam send failures in the one-PC lab
   ([evidence](REPLICATION-RESEARCH.md#steam-drop-inout-crash-recovery-and-save-transfer-pacing-2026-12-03-one-pc-two-games-steam-and-lan));
   confirm on two PCs. **2026-12-13:** join, transfer (0 send failures),
   avatars, time/weather and menu quit PASS
   ([evidence](REPLICATION-RESEARCH.md#two-pc-steam-baseline-of-the-core-loop-2026-12-13-two-pcs-steam)).
   Remaining: flashlight, debug enemies (`DebugTools=1`), leave and rejoin,
   story catch-up, the guest's own save in a later session.
   *Start:* `src/coop/steam.cpp`, `save_transfer.cpp`, `savesync.hpp`.
   *Done when:* each step has a PASS/FAIL entry in the research log and the
   transfer logs no send failures. Needs a second PC and a second Steam
   account.
3. **Native replication spike (decides the long-term architecture).**
   Seamless co-op aims for one simulated world: the host runs the game and
   the guest is an Unreal client. This could reduce bespoke save syncing and
   enemy stand-ins, but host-owned story and save safety still need proof.
   Earlier runs reached guest movement
   and look, and replicated enemy movement, but crashed on map load (worked
   around), lost navigation, missed death presentation and crashed the host
   once ([handoff](REPLICATION-HANDOFF.md)). Hordes are crowd components,
   not actors, so they need the item 4 stream either way.
   *Question:* with the guest joined through `SteamNetDriver`, can it walk
   for 10 minutes beside the host and see the host's enemies move, fight
   and die, without a crash on either side, in two consecutive one-PC runs?
   *Start:* `src/coop/research.cpp` behind `[Research]` keys; repeat
   Run C's matching controller/pawn pair, not Runs A or B.
   *Status:* **partially answered on one PC** (two Steam accounts,
   2026-12-04). `native-join` runs 13 and 14 passed their scripted gameplay
   checks after fixes for the guest's `?closed` reload, a stale
   `PlayerControllerList` entry, the departed player's
   `AmbientSpawnGenerator` and the controller-owned ambient-spawner global
   ([evidence](REPLICATION-RESEARCH.md#crash-baseline-and-native-steam-join-2026-12-04-one-pc-two-games-steam)).
   The join, possession and teardown use debug commands. The enemy was
   spawned, teleported and killed by debug commands; its guest proxy lacked
   a skeletal mesh and animation, and it did not demonstrate combat.
   Walking was intermittent during the 10-minute hold. Host shutdown matched
   the known lab crash; guest clean shutdown was unverified. Natural AI
   combat, guest damage, missions, UI, distance streaming and two PCs remain
   untested.
   The next two guarded combat runs rearmed saving protection but observed no
   active AI, including with a larger ambient spawn request. In the third
   attempt the host screenshot showed a loading tip, while the guest
   screenshot showed the game world
   ([evidence](REPLICATION-RESEARCH.md#guarded-native-combat-third-attempt-2026-12-04-one-pc-two-games-steam)).
   A staged control showed the host world in every pre-join capture, then
   loading screens in its joined and takeover captures; its live pawn and
   save-loading snapshot did not explain the image
   ([evidence](REPLICATION-RESEARCH.md#native-presentation-stage-control-2026-12-04-one-pc-two-games-steam)).
   A follow-up recorded the host's own in-viewport loading widget and its
   focused game window during the loading images. The host moved before
   joining but not after takeover, where an obstacle was possible
   ([evidence](REPLICATION-RESEARCH.md#native-host-input-and-focus-control-2026-12-04-one-pc-two-games-steam)).
   A join trace recorded construction of the host loading widget, loading
   audio events and the local controller reporting the loading level visible;
   the aggregated trace does not establish their order or cause. Both games
   stuck on loading screens during automated cleanup, then exited after
   normal window-close requests. Post-exit save hashes matched their
   baselines; the host had the known lab shutdown crash and the guest's
   clean exit remains unverified
   ([evidence](REPLICATION-RESEARCH.md#native-loading-join-trace-2026-12-04-one-pc-two-games-steam)).
   An ordered caller trace then showed the remote controller beginning
   play before the loading level and widget. The widget was constructed
   inside the loading-level BeginPlay chain, called from an
   `ABendAmbientGenerator` loading-screen request. The trace did not identify
   the generator instance or explain why loading persisted
   ([evidence](REPLICATION-RESEARCH.md#ordered-native-loading-caller-trace-2026-12-04-one-pc-two-games-steam)).
   A follow-up attributed the host's request to the joining controller's
   ambient generator and live Steam connection. It did not explain persistent
   loading or identify the guest's loading source; the same shutdown and
   post-exit save qualifications apply
   ([evidence](REPLICATION-RESEARCH.md#ambient-generator-loading-attribution-2026-12-04-one-pc-two-games-steam)).
   A recovered follow-up attributed the guest's loading request to its
   joining controller's generator too. Both generators had raw state 3 at
   the first post-Tick and final samples, but those endpoints do not prove
   continuous ticking or which state-3 path ran
   ([evidence](REPLICATION-RESEARCH.md#ambient-loading-completion-trace-2026-12-04-one-pc-two-games-steam)).
   The next control found `paused=0` and `global=1.0000` on both games before
   and after joining. Both still showed loading screens. The generator pin
   was logged between the single post-Tick and final samples
   ([evidence](REPLICATION-RESEARCH.md#native-loading-pause-control-2026-12-04-one-pc-two-games-steam)).
   The next trace found the loading generator's actor-tick flag still true
   about 30 s after joining, but no second Tick callback. The world pointer
   then matched the local generator. This is consistent with redirected
   singleton dispatch, not proof of cause; the pin remains necessary for safe
   teardown
   ([evidence](REPLICATION-RESEARCH.md#native-loading-actor-tick-status-2026-12-04-one-pc-two-games-steam)).
   The 2026-12-07 trace after sandbox sign-in recorded continued local
   generator Tick calls on both games. The loading generator's count stayed
   at 1 on the guest but rose from 1 to 43 on the host; the sampled host
   calls do not show when the additional 42 occurred relative to the pin
   ([evidence](REPLICATION-RESEARCH.md#native-loading-generator-tick-comparison-2026-12-07-one-pc-two-games-steam)).
   The next trace recorded one host and nine guest loading-generator calls,
   all before the pin; it cannot time the previous run's 42 additional host
   calls or prove complete dispatch coverage. The observed paths are
   consistent with actor dispatch followed by singleton dispatch on the
   guest, but do not establish why loading persists
   ([evidence](REPLICATION-RESEARCH.md#native-loading-per-call-dispatch-trace-2026-12-07-one-pc-two-games-steam)).
   *Stop tracing.* The loading-screen thread has run more than two traces
   without changing the plan. *Next:* test one hypothesis. If the joining
   controller's `ABendAmbientGenerator` loading-screen request is completed
   or suppressed on both games, with the singleton pin kept for teardown,
   both games leave the loading screen and stay stable. Allow at most two
   runs. If neither clears the loading screen, record the blocker in the
   handoff and continue gameplay work on the mod-owned path. Then repeat
   `native-join` on two PCs early.
   Separately distinguish blocked input from an obstructed movement path.
   Investigate targeting, damage and appearance only after the setup shows
   an active AI and protection is verified.
   Follow the [port gates](REPLICATION-HANDOFF.md#follow-up-gates-toward-campaign-co-op);
   two-PC Steam validation remains necessary before a real-network claim.
   *Stop rule:* each run tests one written hypothesis. If two consecutive
   runs do not move the question forward, stop, record why in the handoff
   and keep the current architecture.
   *Done when:* the question is answered PASS or FAIL in the research log.
   On PASS, a follow-up plan ports the core loop (joining, avatars,
   enemies, missions) to native replication and keeps save syncing as a
   fallback; on FAIL, the handoff records what blocks it.
4. **Show natural enemies and hordes on the guest.**
   - *Swarms:* confirm natural AI pawns stream with `[Research]
     PawnEnemies=1` near a natural swarm, and that the guest never takes
     damage from an enemy it does not show
     ([enemy scan](REPLICATION-RESEARCH.md#enemy-scan-pools-hordes-and-the-2026-11-06-gap-2026-11-07-one-pc-one-and-two-games)).
   - *Hordes:* design a crowd-member stream: the host reads each member's
     handle, position and facing (already readable,
     [handle mapping](REPLICATION-RESEARCH.md#crowd-member-handle-mapping-2026-11-29-one-pc-two-games-lan));
     the guest shows mod-owned display replicas with a shared looping
     animation, not native crowd members. Guest hits on a replica go to the
     host by crowd handle. Budget about 8–12 bytes per member at a reduced
     rate for distant members.
     Two display-only experiments matched 120 sampled positions; stable asset
     selection stopped the observed mesh churn, but the host faulted in both
     ([evidence](REPLICATION-RESEARCH.md#horde-display-stability-follow-up-2026-12-07-one-pc-two-games-lan)).
     Investigate the fault before another run; animation, combat and
     simultaneous accuracy remain unverified.
   *Start:* `FinishEnemyScan` and `SharedEnemy` in `coop.cpp`,
   `src/coop/enemy.hpp`, the `HordeMembers` probe in `research.cpp`.
   *Done when:* a one-PC run shows 100+ host horde members on the guest
   within 2 m of their host positions, frame time and bandwidth are
   recorded, guest damage only comes from shown enemies, then one two-PC run.
5. **Synchronize tutorials and pause modal popups.** A multi-page popup that
   pauses one player (such as "Fight or flight") shows on both and play
   resumes once both dismiss it. Simple tutorial hints mirror without pausing
   either world.
   *Start:* the tutorial widget in the reflection dump, `kMenuPause` and
   `UpdateMenuPause` in `coop.cpp`.
   *Status:* the protected host's loaded multi-page tutorial mirrors to the
   guest, and both worlds stay paused through either dismissal order on one-PC
   LAN and Steam. Simple hints mirror without pausing on both transports.
   Natural mission-trigger interception, hint dismissal semantics,
   packet-loss/reconnect behavior and two-PC behavior remain unverified
   ([earlier evidence](REPLICATION-RESEARCH.md#tutorial-synchronization-and-pause-barrier-2026-12-07-one-pc-two-games-lan),
   [simple-hint retest](REPLICATION-RESEARCH.md#simple-tutorial-hint-pause-retest-2026-12-07-one-pc-two-games-lan),
   [Steam runs](REPLICATION-RESEARCH.md#tutorial-synchronization-over-one-pc-steam-2026-12-07)).
   *Done when:* a lab and a two-PC run show modal tutorials paused until the
   second dismissal, in either order, and simple hints mirrored without
   pausing either world.
6. **Ride on the native passenger seat.** Seat the guest on a local bike
   actor that follows the host's stream, using `TryEnterVehicle` /
   `TryExitVehicle` and the passenger camera; otherwise block attacks,
   holster the weapon, show **Get off** and fix the label size.
   *Start:* passenger code and `ride_prompt.cpp`.
   *Status:* The current ride is a socket-aligned display body while the
   guest pawn's movement and collision are disabled; it is not a native
   vehicle-seat ride. The `230733` native-entry attempt never reached gameplay
   because the lab host stayed at a black screen. Restore a safe, responsive
   lab state, verify native driver entry, then replace the guest's display
   attachment with native seat entry and exit.
   *Done when:* lab and two-PC runs show native seating, no attack input, a
   visible prompt and an uncropped label.
7. **Follow the host through the campaign.** Several consecutive host story
   missions with a connected guest, including deaths, checkpoint reloads
   and one region change (`RNA1`/`LRH1` saves); confirm catch-up after each
   host save.
   *Start:* `story.hpp`, the resync logic in `coop.cpp`, `save_policy.hpp`.
8. **Mission combat and policy coverage.** Real aimed guest shots and melee
   on mission enemies, ranged enemy attacks on the guest, duplicate damage,
   the `RBC` Lisa seat, stealth with an already-fighting enemy, more
   cutscenes, companions and mission vehicles
   ([story co-op](STORY-COOP.md)).

### Later

- Menu timing on separate PCs: controller menus over Steam, wheel open
  during join or disconnect, focus/combat overlap, photo mode, cinematics.
- Game updates, branches and DLC: re-derive RVAs after an update; test
  Broken Road modes and assets missing on a peer.
- Separated play (`FreeRoam=1`): guest-side host proxy, world authority
  while separated, enemy identity across ownership changes with epochs.
- More than two players: needs a new session model and protocol; start only
  after two-player co-op is solid on two PCs.
- Polish: partner map icon; explain phantom disconnect messages in the
  native CO-OP history (do not treat them alone as a disconnect).
- Listing in [coop-anything](https://github.com/cranebeaker/coop-anything)
  once areas are `automated`, after owner review.

### Manual checks (need a person, a controller or a second PC)

Record results in the research log and remove them here once covered.

- Controller parry on a swarmer stand-in, and whether the guest sees a
  counter prompt only for attacks aimed at it.
- Stand-in look: foot sliding, snapping, facing; enemy corpses on the guest.
- Ranged human attacks on the guest.
- Gamepad navigation of the CO-OP lobby, PLAYER SETTINGS and View+X.
- Internet/NAT play and a native Windows host or guest.

### Done

- Rule mutation twins: `make mutation` (also in CI) fails if any of the 15
  save, story or mission-policy twins passes.
- Scripted lab scenarios with PASS/FAIL/INCOMPLETE scoring, save-hash
  baselines and archived evidence ([lab guide](../tools/lab/README.md)).

The [native replication handoff](REPLICATION-HANDOFF.md) holds the
research behind item 3.
