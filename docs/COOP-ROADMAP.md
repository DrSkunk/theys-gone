# Co-op status and roadmap

The goal is for a second player to join the host's save and help with the
host's missions. Story progress stays on the host's save; this is not a fully
shared campaign or a thin client. This is the current status for the repository's
protocol v15 code. The [research log](REPLICATION-RESEARCH.md) contains the
evidence; its older plans are not the current roadmap.

**Evidence matters:** two games on one PC are a paired lab test, not a
two-PC test. An implemented feature, a debug command, or a passing unit test
does not prove an entire gameplay path.

## What works, and what was tested

QA levels are defined in
[DEVELOPMENT.md](DEVELOPMENT.md#qa-levels-and-evidence). Lab scenarios
(`tools/lab/scenario.py`) drive two games on one PC over LAN and score their
shared state; an `automated` result there still says nothing about two PCs
or Steam.

| Area | QA level | Evidence and limits |
|---|---|---|
| Sessions and players | two-PC | Two-PC UDP tests covered avatars and animation, held items, motorcycles, passenger riding, appearance, friendly fire, time and weather. On 2026-11-06 a no-INI two-PC Steam run covered JOIN A FRIEND, host-save transfer (7.5 MB in about 36 s, with Steam send-limit failures), avatars, PLAYER SETTINGS with a gamepad, teleport and passenger riding; the riding has known defects (item 4). Internet/NAT behavior and native Windows also remain unverified. The drop-in CO-OP menu (automatic friends lobby in gameplay, merged JOIN GAME list, automatic guest start on the title menu) replaced that menu afterwards, and a guest now leaves a session that has ended (protocol v14 goodbye, 15 s host silence, 20 s unanswered join) and returns from a borrowed host save to the main menu. The menu itself has not been rerun on two PCs. **Drop-in/out** was exercised on one PC over LAN (2026-11-29, historical `dropinout` scenario): join from the title, leave with a goodbye, return through `GoToMainMenu` (`ClientReturnToMainMenu` hung), sandbox release and the guest's own save continuing, and hot rejoin from gameplay. A forced guest process termination triggered host timeout and avatar removal; it was not a natural crash. The current safety-preserving scenario skips crash injection. The guest's guarded saves and the base copy were unchanged at their checks. This drop-in/out flow has not been tested over Steam or on two PCs; sessions support only two players. The `coop` scenario (2026-11-29, one PC, LAN, 50 of 50) covered flashlights both ways, time, weather, 8 debug-spawned enemies, the players 100–800 m apart, a guest checkpoint reload at the prologue's play-area edge (session, avatars and story held) and teleports both ways. |
| Host saves and story | two-PC (save transfer; catch-up of a debug-driven job start and completion) | Two PCs transferred and loaded a host save with the guest sandbox active. Forced divergence, an objective autosave, and one job's start/completion exercised catch-up. Full campaign progression and joining mid-mission need more testing. A running host story mission defers catch-up until a later host save. On one PC over LAN (2026-11-29) a guest joining inside the host's next mission trigger no longer starts that mission itself, and a host mission start kept the session (`story` scenario, 25 of 25). The story signature no longer follows position: open-world activities such as ambush zones activate as a player comes near, so they count only once complete (story datagram v4). The `catchup` scenario (2026-11-29, one PC, LAN, 26 of 26) covered catch-up in free roam: the host completed an open job and autosaved, and the guest reloaded onto that save in place and stood beside the host 31 s later; through a chained mission (PBC2 into PBC3) the guest waited without reloading and stayed connected. A host crash during that mission transition (the enemy stream read a freed pawn) is fixed. Guest catch-up after a host mission ends without chaining is untested: the mission-ending debug path did not end PBC3. A guest joining during a host story mission used to load the mission-start save and run the mission alone behind a black screen; the host now serves its open-world save during story missions, and the `midjoin` scenario (2026-11-29, one PC, LAN, 24 of 24) joined during PBC2 and stayed beside the host into PBC3. |
| Enemies and free roam | two-PC (debug-spawned) | **Broken for natural enemies:** in the 2026-11-06 two-PC Steam run the host streamed no enemies at all while a swarm attacked; the guest had despawned its own AI and took damage from enemies it could not see (item 2). Earlier two-PC tests covered host-owned enemies, guest damage and split/regroup ownership using debug-spawned enemies. `FreeRoam=1` is opt-in and decided by the host. The v9 guest-side host proxy has **not** been proven to make naturally spawned guest-owned enemies attack and damage the host after regrouping. Lab `standin` (one PC): debug-spawned swarmers keep attacking the guest's stand-in after the host walks 60 m away, once the host stopped re-sending awareness to enemies already targeting it (that had stopped their swings). |
| Mission policy | paired-lab | In a one-PC paired `OBR` test, a riding guest was let off and could not re-board while the story reserved the seat. In `AON1`, 9 of 13 Rippers targeted the stand-in before the stealth rule and 0 after. More missions and natural combat remain open. |
| Companions and missions | paired-lab | One-PC tests showed Boozer and his bike as display replicas, host mission weather, the partner map marker and partner hiding in the `WNG` flashback. Guest mission-start fade recovery is implemented; other companions, vehicles and cinematics need coverage. |
| Menu timing | paired-lab | One-PC tests covered weapon-wheel timing and shared menu pause. A combat tutorial paused only the host while the guest kept running, and again on two PCs ("Fight or flight", 2026-11-06; item 3). Separate-PC, focus/combat and other scripted pauses remain open. |
| Loading and travel | automated (fast-travel regroup, one PC, LAN) | One-PC tests covered a native host autosave load and host death from debug-spawned enemies: the guest stayed connected and the marker returned. Fast travel used to leave the guest 446–466 m behind. A guest within 400 m of the host now follows a host fast travel (`FollowTravel=1`): in the `travel` scenario (2026-11-29, one PC, LAN, 31 of 31) it arrived 1.5 m from the host with its bike and the host's time of day, and a guest 450 m away stayed and teleported 1765 m to the host, landing beside it after 48 s once the terrain streamed in. At an encampment (Iron Mike's) the guest's black screen lasted 80–130 s on one PC; the guest now waits up to 240 s and is then placed beside the host (`sleep` scenario). Other host jumps only show an F7 notice. Teleports place the guest beside the partner on open ground (one put the guest in a ceiling before). The map's own fast travel, its fuel cost, travel during missions and two PCs are untested. |
| Sleep | automated (one PC, LAN) | The `sleep` scenario (2026-11-29, three PASS runs) uses a bedroll at Iron Mike's: the guest's sleep moved both clocks from about 12:00 to 18:00, then the host's moved both past midnight to 07:00. Before the fix, world sync reverted the guest's fast-forward every 0.5 s. A guest sleeping while the host plays a story mission (PBC2, from its opening cinematic) is not followed: the host keeps the mission's time and the guest returns to it on waking. Two PCs and Steam are untested. |

Fresh one-PC LAN regressions on 2026-11-30: `coop` passed 57/57 checks,
covering both flashlights, weather/time, debug-spawned enemies, separation up
to 800 m, checkpoint reload and teleports. `story` passed 32/32 checks:
the host started PBC2 while the guest remained connected without running its
own copy, then the guest returned to its own story after leaving. `dropinout`
passed all 31 non-crash checks, but is **INCOMPLETE** because its two
crash-injection checks were skipped for safety. See the
[research log](REPLICATION-RESEARCH.md#drop-inout-and-broad-co-op-revalidation-2026-11-30-one-pc-two-games-lan).
A later supervised `coop` rerun passed the same 57 gameplay checks, but the
scenario **FAILED**: both games recorded signal 11 during shutdown despite
Windows exit code 0. Both clones were retained; guest and base-copy saves
matched their baselines. Do not count this as clean-shutdown evidence; see
the [supervised rerun](REPLICATION-RESEARCH.md#supervised-broad-co-op-revalidation-2026-11-30-one-pc-two-games-lan).

Important limits for players:

- A guest whose save sandbox cannot start leaves the session (one-PC lab run),
  but the sandbox hooks only selected game-executable calls; pre-existing
  mapped views and pending writes may bypass it. Back up saves. After a session the
  sandbox stays active until the guest is back on the title menu, then
  releases. A one-PC LAN test recovered the guest's different story progress
  and found its guarded files unchanged during the session; other save contents
  after solo reload and separate-PC recovery remain unverified. A cached
  transfer snapshot may also lag a recent host save.
- Missions, inventory, pickups and doors are not shared live.
  Completed-objective sync is on by default but experimental (tested on one
  job) and does not replace host-save catch-up. The host decides `HostSave`,
  `MissionObjectiveSync` and `FreeRoam`; the guest follows automatically.
- Natural enemies did not reach the guest at all in the latest two-PC run,
  and the guest can be hurt by enemies it does not see (item 2). The stream
  is also capped at 16 enemy and companion pawns within about 80 m, so hordes
  cannot be represented yet. Melee damage is estimated and ranged
  attacks on the guest are unverified.
- Player settings moved from the removed F8 overlay to the native CO-OP →
  **PLAYER SETTINGS** page. Lab runs covered the page in both menus, and a
  two-PC run covered it with a Steam Deck gamepad.
- Teleporting beside a partner near furniture can place a player inside
  geometry. Tutorial pauses can also behave differently from their host-side
  equivalents.
- LAN UDP is unauthenticated: use a trusted network and never expose its port
  to the Internet. Steam transport is authenticated and encrypted by Steam.

## Next, in priority order

Work is ordered by the core use case: a guest joins the host's save and helps
with the host's missions.

1. **Make joining the host's save safe.** Prevent guest play from silently
   continuing without an active save guard; make failure and recovery
   prominent, and tell guests when the sandbox releases after disconnect.
   The CO-OP status text alone does not block unprotected play.
   *Start:* `src/coop/save_guard.cpp` (`SaveGuardActive`),
   `src/coop/save_transfer.cpp` (the `Save sandbox failed` status) and the
   `InstallSaveGuard` call in `coop.cpp` startup.
   *Done when:* with the guard forced to fail, the guest cannot load the host's
   save or enter shared gameplay and sees a clear warning; the rule has a unit
   test, and a lab run records both the forced-failure and normal paths.
   *Status:* both paths passed a one-PC lab run on 2026-11-06, and the
   leaving notice passed a second run that day (research log). Since
   2026-11-29 the sandbox releases on the title menu instead of at restart;
   the `dropinout` lab scenario checks the guest's own saves during guarded
   sessions; crash injection is now skipped. The `saveguard` scenario
   (2026-11-29, one PC, LAN, 18 of 18 checks) blocked a forced sandbox failure,
   verified the persistent warning in a screenshot, and found no guest save
   changes between the title-screen baseline and the blocked join. The normal
   join path connected and matched story, but its cleanup sent Return twice
   while waiting for the title and gameplay resumed; the guest's fallback
   saves then changed after the guard had released. In a follow-up the join
   passed, but cleanup retained the guest because the splash stayed visible
   over an active menu. The guest was safely quit, and its guarded files and
   base saves matched their baselines after exit. The runner now avoids confirming the splash
   and verifies native rows before navigating beneath it. The `save-recovery`
   scenario then passed 26 of 26 checks: a guest with different progress
   hot-joined, kept its own files unchanged during the session, and recovered
   its original story progress after leaving. A subsequent fake-host test
   exposed damage being applied before a forced sandbox failure rejected the
   join. An early protection check blocked the same queued strike in a
   one-PC regression, and a real sandbox-cleanup failure now blocks the join
   at its immediate check. The latter run failed overall because native
   cleanup timed out; after a later verified exit one guest `profile.sav`
   differed from its pre-join baseline. Its last modification was after the
   return to title, but its writer and first content-change time are unknown.
   A title-join test rejected a host-save adoption cleanup failure and preserved
   the guest's files, but the splash initially covered its warning. After moving
   the warning, the `guard-adopt-filesystem` scenario passed all 21 checks:
   screenshots showed the warning below the splash immediately and ten seconds
   later, and the guest recovered its own save. An in-game adoption failure
   then disconnected the guest and preserved its measured saves, but got
   stuck at a load-failure dialog before sandbox release; final save checks
   were skipped and the clone was retained.
   A fresh recovery sandbox now permits protected reads of the guest's saves,
   or blocks all save access if recovery cannot be prepared. Synthetic Wine
   tests cover cleanup and partial-write failures. A one-game fake-host probe
   reached the title splash, but its runner waited for sandbox release before
   revealing the menu. Cleanup later observed release, but lacked a normal-exit
   log; the run failed, and the clone was retained. Subsequent stopped-clone
   and base hashes matched. A later one-game fake-host probe reached its own
   title and continued the save, but failed its solo check while a black screen
   and an automatically created Steam lobby were present. A subsequent run
   failed because OCR data was missing. With OCR configured, a fresh one-game
   fake-host run passed 23 checks, including protected return to the title and
   recovery of the original story identity; the fake host served a copy of the
   guest's own save, so that run alone did not establish paired recovery.
   Synthetic Wine tests also found concurrent writes
   could corrupt an adopted host save and a refused sandbox deletion was
   reported as successful. A later failed resync also left the previously
   adopted host save visible; recovery now quarantines it or blocks access.
   Synthetic Wine tests also found that failed writes and renames could reveal
   an original file deleted in the sandbox. The candidate keeps those names
   hidden and serializes guarded deletion and recreation; real-game and native
   Windows behavior remain unverified. Renaming a sandbox copy through a
   handle also revealed the original name; synthetic Wine tests now pass with
   the source hidden, pinned host saves protected and relative destinations
   resolved before guarding.
   Pre-opened real-save handles also permitted writes, truncation and new
   mappings; the hooks now deny these operations in synthetic Wine tests.
   The guard now attempts read-sharing locks on existing local saves; a
   pre-existing writable view blocked activation in synthetic Wine. A
   one-game fake-host failure run with locks passed 23 checks, including
   original story recovery and unchanged guarded files. A separate fake-host
   success run passed 17 checks with the guest's own save as the bundle, but
   the fake host supplied no story signature. A divergent fake-host run
   loaded later story progress but failed returning to the title; its synthetic
   bundle lacked `mainmenu.sav`, and the game repeatedly created load-failure
   dialogs. Copying that file into the disposable sandbox stopped the repeated
   callbacks in a short trace, but did not establish recovery. At that time,
   the candidate switching to protected guest-save reads before an automatic
   return still needed live verification. On 2026-11-30,
   `guard-join-divergent` passed 18/18 checks,
   loading later story progress and recovering the guest's exact prior story.
   Paired `save-recovery` passed 26/26 checks, and
   `save-recovery-autolan` passed 24/24; both preserved the guest and base
   saves and exited through native menus. These are one-PC LAN results, not
   two-PC or Steam-transport evidence. Pending writes, files outside the
   enumerated trees and native Windows behavior remain unverified.
   Automatic LAN joining previously kept its session after a host goodbye,
   preventing guard release at the title. It now leaves when the sandbox is
   active; the 2026-11-30 paired run verified goodbye, title return, and
   recovery of the guest's own save. This still needs two-PC and Steam
   transport testing.
   The native pause-menu return while playing a borrowed save does not use
   the automatic-return recovery path and needs separate validation.
   Steam and two PCs have not tested the new title warning or these recovery paths.
   The stacked dialogs in both failed clones were cleared, with individual
   verification near the end, but both games remain black without a title
   menu or pawn. A native reload and the pause key did not recover either
   clone. Both remain running; guest and base hashes match, but native exits
   and after-exit checks have not been verified.
2. **Show every host enemy on the guest.** The 16-enemy cap is not
   acceptable: a seamless session must show whole swarms and hordes. In the
   2026-11-06 two-PC run the host streamed no enemies while a swarm attacked
   the guest's stand-in, and the guest took that damage from enemies it could
   not see. The scan skipped every pawn without an AI controller as pooled,
   which also drops horde members promoted to full pawns (they are driven by
   a `BendCrowdController` actor); with `[Research] PawnEnemies=1` pools are
   recognised by their hidden and pool flags instead, but no natural swarm
   has been tested yet
   ([research log](REPLICATION-RESEARCH.md#enemy-scan-pools-hordes-and-the-2026-11-06-gap-2026-11-07-one-pc-one-and-two-games)). Then
   replace full-skeleton streaming for most enemies with native puppets: the
   guest spawns the same class with its AI stopped and drives its position,
   speed and facing from a compact state record (about 16–20 bytes), so the
   game animates it; full poses only for the few enemies near a player in an
   attack, stagger or death. Never forward a stand-in hit from an enemy the
   guest does not show.
   *Status:* puppets exist behind `[Research] PawnEnemies=1` (protocol v13,
   `src/coop/standin.cpp`): about 112 bytes per enemy at 15 Hz plus
   class, one-shot and death events. In the paired lab a host swarmer's
   attacks, grapples, the guest's hits and the host's kill all showed
   through the stand-in. With 8 swarmers, enemy traffic fell from 103 to
   about 17 kB/s once the guest acknowledged its stand-ins. A dead stand-in
   hands over to the pose replica of the owner's corpse, which avoids the
   guest's kill reward. The one-PC probe work behind it is in the research
   log from
   [native-style enemy animation](REPLICATION-RESEARCH.md#pawn-mirror-native-style-enemy-animation-from-movement-and-state-2026-11-06-one-pc-one-game)
   to the
   [pack run](REPLICATION-RESEARCH.md#pawn-stand-ins-dropping-poses-and-a-pack-of-eight-2026-11-07-one-pc-two-games).
   A two-PC Steam run (desktop host, Steam Deck guest) repeated it: 8
   stand-ins, 16–17 kB/s, hits and death forwarded; 51 of 129 one-shots
   were missed on the Deck
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-over-steam-first-two-pc-run-2026-11-07-two-pcs-steam)).
   That gap was an object lookup that could not match names ending in
   digits; fixed, the paired lab played 96 of 96 and 55 of 55
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-the-missing-sequences-were-a-name-lookup-bug-2026-11-07-one-pc-one-and-two-games)).
   With stand-ins the scan now keeps up to 64 enemies (poses only for the
   nearest 16); 16 stand-ins cost 28 kB/s in the lab
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-lifting-the-16-enemy-cap-2026-11-07-one-pc-two-games)).
   With natural enemies from `spawn-horde` the paired lab streamed up to 35
   at once (about 1.5 kB/s each); a frame hitch when many stand-ins spawn at
   once is fixed
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-past-16-enemies-2026-11-08-one-pc-two-games)).
   A two-PC Steam run with a Steam Deck guest showed 21 stand-ins at 31
   kB/s, hits and the kill forwarded
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-over-steam-past-16-enemies-2026-11-08-two-pcs-steam)).
   A group of new stand-ins no longer costs an object scan
   ([research log](REPLICATION-RESEARCH.md#pawn-stand-ins-finding-a-stand-ins-weapons-without-an-object-scan-2026-11-08-one-pc-two-games)).
   The base save's horde could not be woken; it is too early in the story
   ([research log](REPLICATION-RESEARCH.md#waking-a-world-horde-2026-11-08-one-pc-one-game)).
   A later free-roam save woke a real world horde (Westfir), by day or night,
   through its Hibernate generator; the enemy scan streamed none of its members
   ([research log](REPLICATION-RESEARCH.md#a-real-world-horde-from-a-later-save-2026-11-08-one-pc-one-game)).
   Its members are visible `CrowdSkeletalMeshComponent`s on one shared
   `BendCrowdSkeletalMeshActor_SwarmerB_C`, not AI pawns, so the scan cannot
   see them
   ([research log](REPLICATION-RESEARCH.md#what-a-woken-world-horde-is-made-of-2026-11-08-one-pc-one-game)).
   Each member's position and facing can be read; its animation cannot, and
   promotion to a full pawn returned none
   ([research log](REPLICATION-RESEARCH.md#reading-a-woken-hordes-members-2026-11-08-one-pc-one-game)).
   Fire from `AddStatusEffect` lands on a member but killed none
   ([research log](REPLICATION-RESEARCH.md#killing-a-woken-horde-member-with-fire-2026-11-08-one-pc-one-game)).
   The paired `horde` lab probes (2026-11-29) confirmed the gap at both
   60 and 120 members: the host showed the crowd and the guest showed 0.
   The guest independently generated and rendered 120 local crowd members,
   so a native guest-side representation is feasible; host state is not yet
   applied. The 120-member run also found that the crowd manager's position
   query returned 0 while the group's controller reported 120 alive
   ([research log](REPLICATION-RESEARCH.md#natural-horde-replication-probe-2026-11-29-one-pc-two-games-lan)
   and
   [100+ member follow-up](REPLICATION-RESEARCH.md#natural-horde-replication-at-100-members-2026-11-29-one-pc-two-games-lan)).
   A follow-up exposed a related safety gap: four stand-in hits from
   horde pawns arrived before the host's incremental scan streamed those
   pawns, killing the guest while it saw no horde members. The guard now
   requires a fresh streamed enemy targeting the stand-in before forwarding
   sampled damage. In the paired regression, three pre-stream samples were
   withheld and no such hit reached the guest; later damage followed the
   horde AI replicas. This verifies the observed timing case, not every
   concurrent-attacker case. In run `horde-20261129T172005`, five pre-stream
   stand-in hits were blocked; five horde AI replicas preceded 52 partner-hit
   events, with no hit before the first replica. In the later
   `horde-20261129T174423` run, that ordering held, but the guard-specific
   sample was SKIP because no pre-stream hit occurred.
   Guest-local generation reached 120, but a component transform set
   reverted near its original position (2413 cm from target after two
   seconds). The 120-member crowd still did not replicate
   ([damage and transform follow-up](REPLICATION-RESEARCH.md#guarded-damage-and-crowd-transform-follow-up-2026-11-29-one-pc-two-games-lan)).
   The guest manager-spawn probe now resolves the active group and tracks
   handles absent before the call. A new member appeared, but moved from
   662 cm to 4249 cm and then 8494 cm from the requested transform; its Z
   also dropped from -600 cm to -8433 cm. This does not distinguish an
   unsupported ground position from native movement
   ([placement run](REPLICATION-RESEARCH.md#native-crowd-manager-spawn-placement-2026-11-29-one-pc-two-games-lan)).
   Reflection found `GetCrowdMemberHandle`, `GetCrowdMemberTransform`,
   `GetCrowdMemberLocation` and `IsCrowdMemberAlive` in
   `BendCrowdFunctionLibrary`, but no setter there. A new read-only
   body-index probe found 121 handle results for a group of 120, with body 0
   matching the controller's member handle. It mapped indices 0-119 to
   handles 32768-32887; sampled handles 32768-32779 and 32884-32887 were
   within 0-20 cm of visible components. Body index 120 returned the invalid
   `32767` sentinel
   ([handle results](REPLICATION-RESEARCH.md#crowd-member-handle-mapping-2026-11-29-one-pc-two-games-lan)).
   A four-second frame-driven component override made 71 successful setter
   calls but still left the moved member 2937 cm from its target during the
   override and 3147 cm away afterward. This does not establish that native
   movement resumed, since the override never held the position.
   A collision-supported placement later produced one new guest-local member
   113 cm from the requested point, with a matching visible component; it
   remained 101 cm away about three seconds later
   ([grounded run](REPLICATION-RESEARCH.md#grounded-crowd-placement-2026-11-29-one-pc-two-games-lan)).
   The 2026-11-30 `horde` run again showed 120 host natural crowd members and
   0 on the guest; the guest generated 120 local members. A manager-spawned
   member remained 101 cm from a collision-supported target after native
   updates, with its visible component matching the queried transform. The
   frame-driven component override still missed by 2,986 cm and the native
   movement-resume check was SKIP. Five horde replicas preceded 83 forwarded
   hit events, with none before the first replica; a pre-stream stand-in hit
   was blocked. The run failed overall on natural horde replication and the
   transform override; this is not horde replication
   ([2026-11-30 revalidation](REPLICATION-RESEARCH.md#horde-revalidation-after-save-recovery-2026-11-30-one-pc-two-games-lan)).
   A second gated run, `horde-20261130T151024` (30 PASS, 5 FAIL, 4 SKIP),
   again showed 122 host natural members and 0 on the guest; the guest
   generated 120 locally. Group `SetPOI` left `GetPOI` on its original
   target, and the rollback call's immediate readback also matched the
   original. This did not verify all controller state. The grounded manager spawn
   remained 103 cm from its target; the component transform override missed
   by 2,946 cm. Five replicas preceded 114 hit events, with none early, and
   five unstreamed stand-in hits were blocked. Cleanup retained the guest
   after a quit hang. Following a user-initiated reboot, the lab was idle,
   both the retained guest's original saves and the base saves still matched
   their baselines, and the guest clone was moved to the lab archive
   ([POI steering follow-up](REPLICATION-RESEARCH.md#horde-poi-steering-follow-up-2026-11-30-one-pc-two-games-lan)).
   A third run, `horde-20261130T154712` (28 PASS, 5 FAIL, 5 SKIP),
   again showed 120 host members and 0 on the guest. The separately tested
   group `SetPOIActor` also left the original POI in the immediate readback
   after rollback; the component override missed by 3,090 cm. Five replicas
   preceded 113 hit events, but the unstreamed-hit check was SKIP. The
   guest stopped responding and disappeared without a normal-exit log.
   During host shutdown the OS recorded a SIGSEGV on its Steam IPC thread,
   despite the normal-exit log, so clean shutdown is not established for
   either game.
   Guest and base saves matched their baselines after the processes stopped,
   and the guest clone was archived intact
   ([actor setter run](REPLICATION-RESEARCH.md#horde-poi-actor-and-shutdown-follow-up-2026-11-30-one-pc-two-games-lan)).
   The runner now checks OS crash records and retains clones for reported
   crashes or unverified clean exits; absent records do not establish clean
   shutdown, which is reported as SKIP. The check matched the host crash
   retrospectively and in an isolated title-only live run.
   That title-only run reproduced a game shutdown SIGSEGV
   despite both a zero Windows supervisor exit code and the detach log.
   Windows exit supervision is now available as opt-in diagnostics, but
   zero must not count as clean native teardown
   ([title shutdown evidence](REPLICATION-RESEARCH.md#windows-exit-code-diagnostics-and-native-teardown-2026-11-30)).
   A direct-launch title baseline also crashed on the Steam IPC thread with
   the co-op ASI removed from its clone; the loader remained, so the cause
   is not isolated to a specific component.
   A fresh supervised paired run, `horde-20261130T182212` (31 PASS,
   3 FAIL, 5 SKIP), again showed 120 host natural crowd members and 0 on the
   guest; the guest generated 120 locally. Both clients joined, rendered
   avatars and matched story. Five horde-class pawn replicas preceded 101
   forwarded hits, with no hit before the first replica, and one unstreamed
   stand-in hit was blocked. The collision-supported manager spawn remained
   102 cm from its target, but the component transform override missed by
   3,082 cm. The host exited with Windows code 0 but had an OS-recorded
   shutdown SIGSEGV; the guest's Windows code was also 0, with clean exit
   still unverified. Guest-own and base saves matched their baselines, and
   both clones were retained and archived intact
   ([latest horde run](REPLICATION-RESEARCH.md#horde-revalidation-after-windows-exit-diagnostics-2026-11-30-one-pc-two-games-lan)).
   `FinishEnemyScan` selects AI pawns, while the 120 crowd members are
   reported through the separate crowd-group/member diagnostics. Increasing
   the AI-pawn cap alone is therefore not a horde-replication fix.
   *Next:* design a dedicated crowd-member stream and determine how the
   guest can safely render and track moving members; do not mutate POI or
   waypoint controller state until its pending fields and restoration are
   understood. Keep clean shutdown as SKIP when no independent native-exit
   proof exists, and continue treating the shutdown SIGSEGV cause as
   unknown. Validate the statically traced crowd matrix table against live
   reflected transforms; no reflected per-member position writer has been
   found, and the table's role in simulation is unknown
   ([getter trace](REPLICATION-RESEARCH.md#crowd-matrix-getter-trace-2026-11-29-static-analysis)).
   Then verify lifecycle,
   100+ member performance, damage attribution and two-PC behavior.
   *Start:* `FinishEnemyScan` and `SharedEnemy` in `coop.cpp`,
   `src/coop/enemy.hpp` (`kEnemyMaxStreamed`, packets), `BendCrowdGroupHorde`
   and `HordeSwarmerPawn_C` in the reflection dump.
   *Done when:* in a lab run near natural swarmers and in one two-PC run, every
   host enemy within range appears on the guest, a 100+ horde stays under the
   Steam send budget without new frame spikes, and no guest damage comes from
   an enemy it does not show.
3. **Pause both games for tutorial popups.** A game popup that pauses one
   player (such as the "Fight or flight" tutorial) shows on both PCs at once,
   and play resumes only once both players have dismissed it.
   *Start:* the tutorial widget and the function that opens it (reflection
   dump), the menu-pause flag (`kMenuPause`) and `UpdateMenuPause` in
   `coop.cpp`.
   *Done when:* a two-PC run shows a tutorial on both PCs, both worlds stay
   paused until the second player dismisses it, and either player's dismissal
   order works.
4. **Ride on the native passenger seat.** Riding along hides the guest's own
   character and poses a stand-in, so on two PCs the passenger could still
   attack, held a misplaced weapon, saw no **Get off** prompt, had no mount
   animation, and the **Ride with** label was cropped. Spawn a real bike
   actor on the guest that follows the host's stream with physics off and
   seat the guest with the game's own `TryEnterVehicle` / `TryExitVehicle`
   and passenger camera (`BendVehiclePassengerCamFollow`). If that fails,
   block attacks and holster the weapon while seated, show the prompt and fix
   the label size.
   *Start:* the passenger code and `ride_prompt.cpp` in `src/coop/`, seat
   functions in the reflection dump.
   *Done when:* a lab run and a two-PC run show the guest seated with native
   animation, no attack input, a visible **Get off** prompt and an uncropped
   label.
5. **Score lab runs automatically.** Add a lab scenario runner that drives
   both instances, asserts the mode first (both peers connected, `HostSave`
   sandbox active), checks shared state and prints `RESULT: PASS`, `FAIL` or
   `SKIP`; a skip or a check that never ran is not a pass. Let allowlisted debug
   commands write a machine-readable reply (status, story signature, save-guard
   state) so checks do not depend on log wording. Make `lab.sh` hash the base
   copy's saves before and after each run and fail on any change.
   *Start:* `tools/lab/lab.sh`, `tools/debug_control.py`, the debug command
   handler in `src/coop/coop.cpp`; method in coop-anything's
   [automated QA](https://github.com/cranebeaker/coop-anything/blob/main/playbook/automated-qa.md).
   *Done when:* scenarios for a normal join and a forced save-guard failure run
   unattended, the scorer has its own tests in `make test`, and both results are
   logged. Areas proven this way may then be marked `automated`.
6. **Make joining reliable on both transports.** Verify host-save transfer and
   invite acceptance over Steam. Test joining mid-mission on two PCs, joining right after
   a host save (the cached snapshot can lag) and rejoining after a disconnect.
   Repeat the save transfer over a lossy, partitioned link between lab instances
   (`tc netem`, or coop-anything's chaos relay). Over Steam the guest pulls 24
   chunks of 1 KB per tick, more than Steam's send rate accepts: a 7.5 MB
   transfer logged about 1,300 `send failed (result 25)` lines and took 36 s.
   Pace the pulls to the transport, or raise Steam's send rate through a
   vtable slot derived from the binary.
   *Start:* `src/coop/steam.cpp`, `session.hpp`, `save_transfer.cpp` and
   `savesync.hpp`.
   *Done when:* each case has a PASS/FAIL entry in the research log, scored by
   the lab runner where the lab can cover it and with Steam cases run on two PCs; failures become their own roadmap items.
7. **Follow the host through the campaign.** Play host story missions with a
   connected guest and confirm catch-up after each host save, including
   mission-start fades, deaths and checkpoint reloads. Use legitimately
   reached `RNA1`/`LRH1` saves to check region changes, guest resync and
   replica rebuilding.
   *Start:* `src/coop/story.hpp` (`StoryNeedsResync`, `StoryResyncAllowed`),
   the story resync logic in `coop.cpp` and `save_policy.hpp`.
   *Done when:* a run of consecutive host story missions with a connected guest
   is logged, with the guest on the host's progress after each host save,
   including one region change.
8. **Prove the rule tests can fail.** Add mutation twins for the save, story
   and mission-policy rules: a test-only switch disables each rule and the
   matching test must then fail.
   *Start:* `src/coop/save_policy.hpp`, `story.hpp`, `mission_policy.hpp`,
   `tools/test_protocol.cpp`; method in coop-anything's automated QA page.
   *Done when:* a `make` target runs every twin and fails if any twin passes.
   *Status:* done. `make mutation` (also in CI) rebuilds the tests once per
   `COOP_MUTANT_IS(n)` twin in the rule headers; all 15 twins (save sandbox
   paths and writes, guest leave and LAN recovery, story resync and packet
   order, mission flags, passenger seat, stealth awareness) fail the tests.
9. **Broaden mission policy coverage.** Test the `RBC` Lisa seat, an already
   fighting enemy in stealth, additional cutscenes, and the partner's return
   after flashbacks. `OBR`, `AON1` and `WNG` do not cover every mission.
10. **Make the guest's combat count in missions.** Test real aimed guest shots
   and melee on mission enemies, ranged enemy attacks on the guest, stand-in
   collision and possible duplicate damage. Archive both logs.
11. **Broaden companion and vehicle replicas.** Test more mission companions,
   their meshes and materials, mission trucks, and moving vehicles. Decide
   whether any interactions should work on these currently display-only
   replicas.
12. **Keep the players together.** Fast-travel regroup and placement beside
   the partner are `automated` on one PC (`travel` scenario); repeat them with
   the map's own fast travel and on two PCs. Shared sleep, including a guest
   sleeping during a host mission, is `automated` on one PC (`sleep`
   scenario); repeat it on two PCs.
13. **Take story hordes through missions.** After item 2, play a horde
    mission with both players and measure frame time, bandwidth and ownership
    for [hordes of 25–500](https://daysgone.fandom.com/wiki/Hordes); the debug
    spawner stops at 16.
14. **Broaden menu timing QA.** Cover controller/mouse menus over Steam and
    repeat menu timing on separate PCs, including joins/disconnects with a
    wheel open, focus/combat overlap, photo mode and scripted/cinematic pause
    transitions. Monitor for new frame-time spikes.
15. **Track game updates, branches and DLC.** The mod supports Steam build
    19221447 only; fixed RVAs must be re-derived after an update. Document
    recovery when Steam offers no rollback to that build; `Classic` is a
    different branch. Test the unverified Broken Road modes and saves or assets
    shared between owners and non-owners. Replicas requiring assets missing on
    a peer are skipped.

### Manual checks

The lab sends keyboard input to one PC and scores runs by reading logs, so
these checks need a person, a controller or a second PC. Use an isolated lab
copy or two-PC setup, never a real install or save. Record each result in the
research log and remove it here once it is covered.

Combat and enemy stand-ins (items 2 and 10):

- **Counter a swarmer with a controller.** Press Parry (Y / Triangle) in the
  counter window while `anim-mirror-pawn` logs, with and without
  `mute-source-counter`. Note what happens to the attacker (stagger,
  knockdown, damage, kill) and whether `OnCounterAttackSuccessful` fires.
  The lab showed keyboard and mouse have no counter: the left click is a
  plain melee swing.
- **Counter prompt on the guest.** On a guest screen, does the stand-in's
  `CounterIcon` draw a prompt, and only for attacks aimed at the guest?
- **Stand-in look.** Watch a stand-in attack, grapple and move beside its
  source: foot sliding, snapping between states, wrong facing or offset.
- **Enemy death on the guest.** Does a killed enemy fall and lie as a corpse
  on the guest, or freeze or vanish?
- **Ranged attacks on the guest.** Shots from human enemies at the guest:
  do they hit and do they hurt?

Menus and settings:

- **Gamepad navigation** of the CO-OP lobby and PLAYER SETTINGS pages, and the
  View+X shortcut.
- **Title-menu PLAYER SETTINGS**, the guest-side page, F9, and the "sandbox
  stays active" notice on leaving.
- **Menu timing on separate PCs** with a controller, a wheel open during
  join or disconnect, photo mode and cinematic pauses (item 14).

Sessions, saves and travel (two PCs):

- **Steam transport** with host-save transfer and the newer gameplay paths;
  Internet/NAT play; a native Windows host or guest.
- **Shared sleep** on two PCs (one-PC `sleep` scenario only).
- **Fast travel** through the map and on two PCs; the one-PC regroup
  (`travel` scenario) used the debug command.
- **Joining mid-mission** on two PCs and over Steam (one-PC lab only), and a
  longer stretch of campaign progress.
- **Broken Road modes** and DLC assets shared between owners and non-owners
  (item 15).

### Later: separated play

These matter only when players split up with `FreeRoam=1`, outside the core
use case.

- **Validate the guest-side host proxy.** Split up with naturally spawned
  guest-owned enemies; confirm the host receives their replicas before
  regrouping, then show those enemies targeting the host and reducing host
  health. Keep this experimental if inconclusive.
- **Share world authority while separated.** Define conflict handling for
  interactions, pickups and mission progress in the guest's region; test
  simultaneous interaction and subsequent save/resync.
- **Preserve enemy identity across ownership release.** Test split, regroup,
  death, unload and reload without duplicates or forgotten enemies.
  Give each ownership assignment an epoch so stale or echoed handoffs are
  rejected, as in coop-anything's
  [actor ownership](https://github.com/cranebeaker/coop-anything/blob/main/playbook/actor-ownership.md) page.

### Housekeeping

- **List the mod in the coop-anything directory.** Once an area is
  `automated`, propose a Days Gone entry and write-up to
  [coop-anything](https://github.com/cranebeaker/coop-anything) with an honest
  QA level, after the owner reviews the draft.

- **Polish the partner map icon.** Choose a distinguishable texture and
  verify minimap and world-map placement and readability.
- **Explain phantom disconnect messages.** During Deck testing, the native
  CO-OP history showed disconnect/leave messages with no matching transport
  log entries while the UDP session stayed connected. Until the cause is
  found, do not treat those messages alone as proof of a disconnect.

The separate [native replication handoff](REPLICATION-HANDOFF.md) is research,
not a prerequisite for this roadmap. Use the [isolated lab](../tools/lab/README.md)
and record paired results in the research log.
