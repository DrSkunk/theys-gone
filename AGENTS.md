# AGENTS.md

Theys Gone is a two-player co-op ASI plugin for Days Gone PC, Steam build
19221447 (UE4 BendGame 4.11). Read the relevant guide before changing code.

**Focus:** a guest joins the host's save and helps with the host's missions;
story progress stays on the host's save. Sessions are two-player only.

**Start every task with the [co-op roadmap](docs/COOP-ROADMAP.md):** its
status table is the single source of current state, and its numbered list is
the plan. History and run details belong in the research log, not there.

## Where things stand (2026-12-13)

The roadmap is authoritative; this is the orientation an agent needs before
reading it.

- **Architecture:** mod-owned sync. Each game simulates its own world on the
  host's save; the mod streams avatars, enemies, time and story state, and
  the host decides. Native engine replication is a budgeted research spike
  (roadmap item 8), not something to build features on.
- **Proven on two PCs over Steam:** menu join, host-save transfer, avatars,
  time and weather, guest save safety, leave and rejoin, recovery from a
  killed guest or host, spawn-pool enemies shown as dressed pawn
  stand-ins, and the host's objective text on the guest's HUD. Everything else is one-PC lab evidence or untested.
- **Biggest gap:** the game's own enemies. Pawn stand-ins are the default
  since 2026-12-14, but a natural swarm has not been retested on two PCs
  with them, and hordes are not shown.
- **Test-tool limit:** injected keys do not move a joined guest; a real
  keyboard does. Drive the guest with `net-walk` and `teleport`.
- **Open crashes:** C1 and C2 in the roadmap are intermittent. Each has a
  suspected mechanism and a guard that is not proven. Do not call one fixed
  because a rerun passed.
- **Target:** campaign-complete co-op, measured by the roadmap's levels L0
  to L4. No story mission has been played by two people on two PCs yet.

| Need | Start here |
|---|---|
| Current status and prioritized next work | [Co-op roadmap](docs/COOP-ROADMAP.md) |
| How to work on and test a roadmap item | [Working on a roadmap item](docs/DEVELOPMENT.md#working-on-a-roadmap-item) |
| Player setup and limitations | [README](README.md) |
| Design, packets and engine behavior | [How it works](docs/HOW-IT-WORKS.md) |
| Build, debug tools and releases | [Development](docs/DEVELOPMENT.md) |
| Live-test evidence | [Research log](docs/REPLICATION-RESEARCH.md) |
| Isolated two-game lab | [Lab guide](tools/lab/README.md) |
| Two-PC test sessions | [Two-PC tooling](tools/twopc/README.md) |
| Mission catalog and policies | [Story co-op](docs/STORY-COOP.md) |
| Native-replication research | [Research handoff](docs/REPLICATION-HANDOFF.md) |

Most gameplay logic is in `src/coop/coop.cpp`. Pure rules live in headers
such as `enemy.hpp`, `protocol.hpp`, `streaming.hpp`, `story.hpp`,
`mission_policy.hpp` and `save_policy.hpp`, with tests in `tools/test_protocol.cpp`. Engine replication
experiments belong in `src/coop/research.cpp` behind `[Research]` INI keys;
they are not normal play.

## Commands

```sh
poetry install   # Python tooling; never create your own venv
make test        # C++ protocol/motion/combat and Python unit tests
make mutation    # rule twins: each disabled save/story/mission rule must fail the tests
make build       # package/TheysGone.asi and branding pak
make dist        # versioned zip and SHA-256
git diff --check
```

The build requires MinGW-w64 (`x86_64-w64-mingw32-g++`, GCC 13+, POSIX
threads); see [prerequisites](docs/DEVELOPMENT.md#prerequisites). Run
`make test build` before every push; CI runs the same targets.

## Rules

- **Evidence over claims.** Record each live test, its scope and log evidence
  in the research log; update the roadmap when status changes. One-PC paired
  tests and unit tests do not establish two-PC gameplay. Separate observed,
  derived and unknown, mark each area's
  [QA level](docs/DEVELOPMENT.md#qa-levels-and-evidence), and stop to correct
  any claim the evidence contradicts.
- **Scripts before playtests.** Prefer a repeatable lab scenario with a
  PASS/FAIL result; a SKIP or a check that never ran is not a pass.
- **No loops.** Before a live run, write down the hypothesis and which result
  would change the plan. Do not rerun a scenario without a code change or
  such a hypothesis. After two runs that change nothing, stop and revise the
  approach in the roadmap instead of adding probes.
- **Keep the roadmap short.** Update its status row and item in a few lines,
  link the research-log entry, and move finished items to *Done*. An item's
  status is at most five lines; the page stays under 300 lines. Never
  append a run summary to an item: replace its status.
- **One architecture.** New gameplay goes on the mod-owned path. Do not
  move a feature to native replication, or start a second design for a
  system, without the owner's decision recorded in the roadmap.
- **Research keys are not features.** Something behind `[Research]` or
  `DebugTools=1` does not work "in normal play". A fix is done when it is
  the default and tested at the level the roadmap asks for.
- **Build-specific offsets.** Addresses and offsets target build 19221447
  only. Derive them with reflection or `tools/re/`; never guess.
- **Protocol changes.** Changing a packet layout or meaning bumps
  `kProtocolVersion` in `src/coop/protocol.hpp` (or the datagram's own
  version), updates `tools/test_protocol.cpp` and `VERSION` in
  `tools/fake_peer.py`, and uses a breaking commit (`feat!:`).
- **Live testing.** Never touch a player's game install or saves. Test in
  isolated copies (the [lab](tools/lab/README.md)) or on a dedicated test
  PC's own install, the latter only through
  [`tools/twopc`](tools/twopc/README.md) `prep` and `restore`: back up ASI,
  INI and saves first, archive logs outside the repo, then restore and verify
  hashes. Quit the game through its menu, never by killing it. One
  exception, allowed by the owner on 2026-12-14: a crash-recovery test on a
  dedicated test PC may kill the game, between `prep` and `restore` only.
  Keep player, account and host names out of committed docs. Debug commands require
  `DebugTools=1`; see [debug tools](docs/DEVELOPMENT.md#debug-tools).
- **Never commit** game files, saves, logs, credentials or local token files
  (`apitoken`, `sshpw`). The only binary asset is the project's own
  `assets/branding/` pak.
- **Commits** follow Conventional Commits. Release-please manages versions
  and changelogs; do not edit `version.txt`, `CHANGELOG.md` or
  `.release-please-manifest.json` by hand.
- **Python** uses Poetry and existing `make` targets. Keep comments for
  non-obvious engine behavior only.
