# Co-op status and roadmap

The goal: a second player joins the host's save and helps with the host's
missions. Story progress stays on the host's save. This page holds the
**current status and plan only**. Dated evidence, run details and history are
in the [research log](REPLICATION-RESEARCH.md). If this page and the log
disagree, the log's newest entry wins and this page must be corrected.

Rewritten on 2026-12-13 after a review of the whole research log. The
previous text had again grown into a run log (one item held 25 run
summaries); it is in git history (`git show 6068e74:docs/COOP-ROADMAP.md`).
**Page rules:** an item's status is at most five lines plus one link to the
log, and the whole page stays under 300 lines.

## Where the project stands

- **Works on two PCs over Steam, without debug tools:** joining through the
  native CO-OP menu, host-save transfer, both avatars with animation and
  bike, host time and weather, menu quit, and the guest's own saves left
  untouched ([2026-12-13 baseline](REPLICATION-RESEARCH.md#two-pc-steam-baseline-of-the-core-loop-2026-12-13-two-pcs-steam)).
- **Also on two PCs, driven by debug commands:** leave and menu rejoin,
  recovery from a killed guest and a killed host, debug-spawned enemies
  with guest hits, the modal tutorial barrier.
- **Works in the one-PC lab only:** story catch-up, joining
  mid-mission, shared sleep, regroup teleports.
- **Not proven yet:** fights against the game's own enemies. A natural
  swarm was invisible to the guest and still hurt them (two PCs,
  2026-11-06). Pawn stand-ins with the corrected pool rule are the default
  since 2026-12-14: thirteen spawn-pool Swarmers showed whole and dressed
  on two PCs and every hit on the guest had a visible attacker
  ([session I](REPLICATION-RESEARCH.md#two-pc-steam-session-stand-ins-dressed-as-the-owners-enemies-2026-12-14-two-pcs-steam)). In a woken horde the guest showed the horde's
  pawns and was hurt only by them (two PCs, session J). The horde's crowd
  members are not shown at all.
- **Not safe yet:** two intermittent crashes are unexplained (see
  [open crashes](#open-crashes)).
- **Not built:** live mission state beyond completed objectives, loot,
  pickups, doors, camp NPCs, projectiles, bike physics. Each player still
  runs their own copy of the world.

No campaign mission has been played start to finish by two people on two
PCs. That, not a feature count, is the distance to the goal.

## The target, in measurable terms

"Perfect co-op" is not a testable claim. The target is **campaign-complete
co-op**, reached in these levels. Each level needs the level before it.

| Level | The guest can… | Proven by |
|---|---|---|
| L0 Session | join, leave, rejoin and recover from a crash with no save damage | two-PC run of every step |
| L1 Combat | see every enemy that can hurt them, and hurt it back | natural swarm, horde and ranged humans on two PCs with god mode off |
| L2 Mission | play one host story mission start to finish, with cutscenes, companions, tutorials and riding | one mission per category in [story co-op](STORY-COOP.md), then two PCs |
| L3 Campaign | follow the host through consecutive missions, deaths, reloads and a region change | a multi-hour two-PC session |
| L4 Release | the same on native Windows, over the Internet, with a gamepad | `verified-playthrough` [QA level](DEVELOPMENT.md#qa-levels-and-evidence) |

Current level: **L0 in progress** (join, transfer, leave, rejoin and crash
recovery proven; catch-up and sleep are not). Nothing at L1 or above is proven on
two PCs.

## Architecture decision

Two designs exist in the code. The plan below builds on the first.

1. **Mod-owned sync (shipping path).** Each game simulates its own world on
   the host's save. The mod streams avatars, enemies, time and story state,
   and the host decides. Everything in *Where the project stands* that works
   uses this design.
2. **Native engine replication (research).** The guest joins as an Unreal
   client of the host through `SteamNetDriver`
   ([handoff](REPLICATION-HANDOFF.md)).

On 2026-12-13 native replication was written down as the long-term
architecture. The evidence reviewed the same day does not support building
on it yet:

- Bend removed replication from its gameplay classes
  (`GetLifetimeReplicatedProps` is empty on the character classes). Weapons,
  appearance, AI state, missions and interactions have no replicated
  properties or RPCs, so each still needs a hand-made channel. Native join
  does not remove the bespoke sync; it moves it into engine patches.
- Gameplay, HUD, camera and missions read player 0. The guest's gamepad did
  not work. Hordes are crowd components, not actors.
- After the October runs A to O and the December `native-join` series, the
  native guest can walk and look with mouse and keyboard, and receives an
  enemy proxy with no mesh or animation.
  No combat has run, and the guest cannot leave to its title menu.

**Decision for this plan:** mod-owned sync is the architecture. Native
replication continues only as the budgeted spike in item 8, and reuses its
engine findings where they help the mod-owned path. Revisit this if the
spike passes its gate. This reverses the direction recorded earlier on
2026-12-13; the project owner confirmed it the same day.

## Status at a glance

`Lab` is two games on one Linux PC, scored by [`tools/lab`](../tools/lab/README.md).
It is regression evidence, not proof of two PCs or real network timing.

| Area | Lab | Two PCs over Steam | State |
|---|---|---|---|
| Join from the CO-OP menu | Automated (`pair`, `steam-pair`) | PASS 2026-12-13 | Works |
| Host-save transfer | Automated | 7.4 MB in 51 s, 0 send failures | Works |
| Guest save safety | Automated (`saveguard`, `save-recovery`, `guard-*`) | Hashes matched after two sessions; own save loaded in a later game start | Works; pause-menu return on a borrowed save and native Windows unverified |
| Leave, rejoin, crash recovery | Automated (`dropinout`, `steam-dropinout`) | Leave and menu rejoin PASS; guest crash and host crash PASS (2026-12-14) | Works |
| Avatars, animation, items, appearance | Automated (`coop`) | PASS; flashlight host to guest PASS | Works; guest-to-host flashlight untested (injected guest keys fail while joined) |
| Time, weather, shared sleep | Automated (`coop`, `sleep`) | Time and weather PASS; sleep untested | Works |
| Story signature, catch-up, mid-mission join | Automated (`catchup`, `midjoin`, `story`), one guest fault | One debug-driven job catch-up | Lab only; intermittent guest fault (C2) |
| Debug-spawned enemies | Automated (`coop`, `standin`) | 8 pose replicas with guest hits (default) | Works; a killed pose replica was not seen dying on the guest |
| Natural swarms | `horde-pawns` PASS 2026-12-14: guest hurt only by the 5 horde pawns it shows; `pool-enemies` | **FAIL** 2026-11-06: invisible, guest hurt. 2026-12-14, 13 pool-spawned enemies: 13 spawn-pool stand-ins whole, dressed, hits attributed | Pool enemies and horde pawns show and are the only source of guest damage; dead enemies and armed humans unchecked |
| Natural hordes | Display-only prototype matched 120 positions; host fault fixed, one clean run | Untested | **Not shown** in normal play; prototype behind `CrowdDisplay=1` |
| Ranged enemies, real guest shots and melee | Untested | Untested | Unknown |
| Regroup, checkpoint reload, teleports | Automated (`coop`, `travel`) | Teleport PASS 2026-11-06 | Lab only; map fast travel untested |
| Shared menu pause, modal tutorials | Automated on LAN and one-PC Steam | Modal barrier PASS in both dismissal steps, opened by debug command | Works; natural mission triggers and reconnect untested |
| Passenger riding | Host never entered the bike in the fixture | Custom attachment worked with defects (2026-11-06) | Defective |
| Live mission state, loot, doors, NPCs | — | — | Not built |
| Native engine replication | Join, walk, look; leave is unsafe | Not run | Research, blocked (item 8) |
| More than two players | — | — | Not supported |

## Open crashes

Each is intermittent. A passing rerun does not close one.

| # | Fault | Seen | Known | Next bounded step |
|---|---|---|---|---|
| C1 | Host access violation `exe+0x2b954fe` (read `0x1c0`) | 2 lab runs on 2026-12-01, after about 14 enemy replicas rebuilt meshes | **Mechanism found offline:** a skinned component whose mesh has no inverse reference matrices (filled at the end of mesh load). A stricter readiness check is in; one `coop` run passed with it, the guarded state did not occur | Watch for the `inverse reference matrices` log line and for C1 in enemy runs ([log](REPLICATION-RESEARCH.md#host-fault-at-exe0x2b954fe-offline-analysis-and-readiness-guard-2026-12-13-offline-build-19221447)) |
| C2 | Guest access violation in the GPU skin cache after a partial companion replica | Once in `catchup` | A mesh is findable before `PostLoad` creates its render resources; a load guard is in, unproven | No reruns. If it recurs with `asset-loaded=yes`, test `r.SkinCaching 0` once ([log](REPLICATION-RESEARCH.md#companion-skin-cache-setting-and-per-lod-path-2026-12-07-one-pc-two-games-lan)) |
| C3 | Host access violation after crowd members die, first seen inside the mod's own lookups | 3 of 3 `horde-display` runs before the fix; 0 of 1 after | **Explained and fixed:** crowd handles returned by `GetCrowdMemberHandle` register their own address with the game; the mod freed them unreleased | Watch for it in the next horde runs ([log](REPLICATION-RESEARCH.md#horde-display-host-fault-cause-found-and-fixed-2026-12-13-one-pc-two-games-lan-and-offline)) |
| C4 | Lab host stays black at startup | 4 of 455 logs by 2026-12-04, once more on 2026-12-07 | Lab environment, cause unknown. `enter` now fails within 120 s instead of 600 s (unit-tested, not seen live) | None unless it blocks an item |
| C5 | Both lab games SIGSEGV on menu quit, also without the ASI | Every lab run | Lab environment; scored `KNOWN`. Not seen on two PCs | None |

## Next, in priority order

Rules for every item: write the hypothesis and the result that would change
the plan before a live run; no rerun without a code change or a new
hypothesis; after two runs that change nothing, stop and revise this page.

### 1. Finish the two-PC baseline (L0)

*Status (2026-12-14):* join, transfer, host-to-guest flashlight, debug
enemies with guest hits, the tutorial barrier, leave, menu rejoin, the
guest's own save afterwards, and recovery from a killed guest and a killed
host PASS on two PCs ([second session](REPLICATION-RESEARCH.md#two-pc-steam-baseline-second-session-with-debug-tools-2026-12-13-two-pcs-steam), [session G](REPLICATION-RESEARCH.md#two-pc-steam-session-roles-swapped-crash-recovery-debug-walk-guest-keys-2026-12-14-two-pcs-steam)).
*Remaining:*
- Injected gameplay keys do nothing for a joined guest, on either PC
  ([session G](REPLICATION-RESEARCH.md#two-pc-steam-session-roles-swapped-crash-recovery-debug-walk-guest-keys-2026-12-14-two-pcs-steam)).
  The owner pressed W on the joined guest's real keyboard on 2026-12-14
  and it moved, so this is a limit of the key tool, not of the mod. Tests
  drive the guest with debug commands (`net-walk`, `teleport`).
- Guest-to-host flashlight, story catch-up after a host save, shared sleep.
- Whether a killed pose replica dies or disappears on the guest.
*Done when:* each step has a PASS or FAIL line in the research log and both
PCs restore hash-identical. A FAIL becomes the next item.

### 2. Make natural enemies visible to the guest (L1)

This is the largest gap for a player.
*Hypothesis:* every natural enemy that attacks near the guest is in the
enemy stream, as a stand-in, before its first hit lands.
*Status (2026-12-14, two PCs):* stand-ins are the default. Thirteen pool
Swarmers whole and dressed at 18 kB/s ([session I](REPLICATION-RESEARCH.md#two-pc-steam-session-stand-ins-dressed-as-the-owners-enemies-2026-12-14-two-pcs-steam)). In a woken
horde the guest showed 7 horde pawns and took 30 of 30 hits from them, 59
crowd hits withheld, no refused sends ([session J](REPLICATION-RESEARCH.md#two-pc-steam-session-guest-without-god-mode-in-a-woken-horde-2026-12-14-two-pcs-steam)).
*Steps left:*
1. What a dead stand-in looks like on the guest (not identified yet).
2. Ranged damage from armed humans: shown and targeting the guest in the lab (`marauders`), no attack seen in three runs; needs a real camp fight.
3. Remove the README warning once the fixes are released.
*Start:* `ParkedPawn`, `SharedEnemy`, `FinishEnemyScan` and
`UpdatePartnerProxy` in `coop.cpp`; `enemy.hpp`; `standin.cpp`.
*Done when:* steps 1 to 3 are done.

### 3. Close C1 and C2 before more enemy load

*C3 is explained and fixed* ([log](REPLICATION-RESEARCH.md#horde-display-host-fault-cause-found-and-fixed-2026-12-13-one-pc-two-games-lan-and-offline)): one clean run after the fix, with the
disassembly accounting for all three faults.
*C1:* mechanism found offline ([log](REPLICATION-RESEARCH.md#host-fault-at-exe0x2b954fe-offline-analysis-and-readiness-guard-2026-12-13-offline-build-19221447)); the stricter mesh-readiness check
needs one lab `coop` run to show it does not block normal meshes. C2 may
share the cause; unproven.
*Tool:* `COOP_GUARD_ALLOC=1 bash build.sh` builds a diagnostic ASI that puts
each plugin allocation on a guard page. Use it on the host only: it is slow
enough to time a guest out during its startup dump.
*Lesson for new reflection calls:* a struct the game returns into a `Call`
frame may need its destructor. Check any handle-like return type offline
before calling its getter in a loop.
*Done when:* the readiness check passes a `coop` run, and C1 and C2 each
have a regression scenario or a written reason why they cannot be
reproduced and what would reopen them.

### 4. Show hordes (L1)

Design is settled: the host streams each crowd member's handle, position
and facing; the guest shows mod-owned display replicas, not native crowd
members. The prototype matched 120 positions within 7.5 cm at about
3.4 kB/s. No longer blocked: the host fault is fixed (C3).
*Still to build:* member animation, lifecycle when members die or are
promoted to pawns, guest hits sent to the host by crowd handle, a distance
tier for the send rate, and a frame-time budget (the guest update peaked at
14 ms).
*Done when:* a lab run shows 100+ members within 2 m of the host's, with
frame time and bandwidth recorded, guest damage only from shown enemies, no
host fault; then one two-PC run.

### 5. Combat that counts (L1)

Real aimed guest shots and melee on host enemies, ranged human attacks on
the guest, no duplicate damage, kills credited once, corpses on both sides.
Enemy melee damage is an estimate today and ranged damage is unverified.
*Start:* [combat delivery and authority](DEVELOPMENT.md#combat-delivery-and-authority),
`combat.hpp`.
*Done when:* a scripted fight against marauders and a swarm passes with god
mode off on both sides, then on two PCs.

### 6. One whole mission (L2)

*Owner priority since 2026-12-14:* push one story mission end to end before
more edge work; the guest must see objectives and cutscenes.
*Status (two PCs, 2026-12-15):* the guest's HUD tracker shows the host's
objective ("Follow Skizzo", `PBC2`) and, during a host cutscene, "The host
is watching a cutscene" ([log](REPLICATION-RESEARCH.md#host-objective-and-cutscene-notice-on-the-guest-two-pcs-2026-12-15-steam)).
**To improve (owner, 2026-12-15):** the guest gets a text notice, not the
cutscene. Playing it failed three ways: its level does not exist in a
world that does not run the mission ([log](REPLICATION-RESEARCH.md#host-objective-and-cutscene-on-the-guest-2026-12-14-one-pc-two-games-lan)).
*Next:* a person plays `PBC2` as host on two PCs (injected keys cannot
play a mission); native cutscenes need research into how a mission adds
its cinematic levels.

Pick one mission per category from [story co-op](STORY-COOP.md) and play it
with a connected guest: start, cutscene, companion, objectives, completion,
host save, guest catch-up. Fold in what a mission needs:
- **Modal tutorials:** natural mission triggers and reconnect behavior are
  unverified; two PCs come with item 1.
- **Riding:** the fixture host never entered its bike. First prove native
  driver entry (`TryEnterVehicle` through the seats component), then seat
  the guest natively; otherwise block attacks, holster the weapon, show
  **Get off** and fix the label.
- **Live mission state:** objective sync covers completed objectives on one
  job. List what else a guest must see for each category before building.
*Done when:* one mission per category has a lab scenario with a PASS, and
one of them passes on two PCs.

### 7. Campaign and release (L3, L4)

Consecutive host missions with deaths, checkpoint reloads and one region
change (`RNA1`/`LRH1` saves); then a multi-hour two-PC session; then native
Windows, Internet/NAT and gamepad. Decide per system whether loot, pickups,
doors and camp vendors are shared or per-player before building any of them.

### 8. Native replication spike (research, budgeted)

*State:* join, possession, walking and mouse look work on one PC. Blocked:
after `net-disconnect` the guest cannot return to its title menu (black
screen, no pawn), and a host fault at `exe+0x59bb0e` was seen once before
the general generator reaper. The loading-screen question is answered:
suppressing the joining controller's ambient loading request shows gameplay
([log](REPLICATION-RESEARCH.md#native-disconnect-cleanup-2026-12-13-one-pc-two-games-over-steam)).
*Budget:* three more live runs, each with one written hypothesis.
*Gate to continue:* in two consecutive runs the guest joins, walks for ten
minutes, leaves to a verified title menu, loads its own save with unchanged
hashes, and the host survives. Only then start the
[port gates](REPLICATION-HANDOFF.md#follow-up-gates-toward-campaign-co-op),
beginning with a visible, animated enemy proxy.
*If the budget is spent without passing:* record the blocker in the handoff
and stop native work until a new idea exists.

### Later

- Menu timing on separate PCs: weapon wheel during join or disconnect,
  photo mode, cinematics.
- Game updates, branches and DLC: re-derive RVAs; Broken Road modes.
- Separated play (`FreeRoam=1`): guest-side host proxy, authority while
  separated, enemy identity across ownership changes.
- More than two players: needs a new session model and protocol.
- Polish: partner map icon, phantom disconnect lines in the CO-OP history,
  the branding pak in `twopc prep`.
- Listing in [coop-anything](https://github.com/cranebeaker/coop-anything)
  once areas are `automated`, after owner review.

### Manual checks (need a person, a controller or a second PC)

Record results in the research log and remove them here once covered.

- Controller parry on a swarmer stand-in, and whether the guest sees a
  counter prompt only for attacks aimed at it.
- Stand-in look: foot sliding, snapping, facing; enemy corpses on the guest.
- Gamepad navigation of the CO-OP lobby, PLAYER SETTINGS and View+X.
- Internet/NAT play and a native Windows host or guest.

### Done

- Lab verdicts split gameplay from shutdown; the known lab quit crash is
  scored `KNOWN` and a real gameplay failure still fails the run.
- Save-transfer pacing adapts to the link: 0 Steam send failures in the lab
  and on two PCs.
- Rule mutation twins: `make mutation` (also in CI) fails if any of the 15
  save, story or mission-policy twins passes.
- Scripted lab scenarios with PASS/FAIL/INCOMPLETE scoring, save-hash
  baselines and archived evidence ([lab guide](../tools/lab/README.md)).
- Save-guard hardening is frozen unless a live run or a reproduced bug
  shows a gap.
