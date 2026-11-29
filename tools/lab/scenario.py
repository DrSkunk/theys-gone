#!/usr/bin/env python3
"""Scripted co-op scenarios for the one-PC lab, scored PASS / FAIL / INCOMPLETE.

Runs on the lab PC next to lab.sh. Each scenario creates disposable instances, drives them through debug
commands (DebugTools=1) and reads each game's `snapshot` JSON, then archives logs, snapshots, screenshots
and a results.json under the archive directory. The base copy's saves are hashed before and after; any
change fails the run.

  scenario.py list
  scenario.py run <scenario> --asi TheysGone.asi [--archive DIR]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

HERE = Path(__file__).resolve().parent
LAB_SH = HERE / "lab.sh"
LAB = Path(os.environ.get("THEYS_GONE_LAB", Path.home() / "TheysGone-lab"))
BASE = Path(os.environ.get("THEYS_GONE_LAB_BASE", Path.home() / "TheysGone-coop-test" / "run1"))
SECOND_STEAM = Path(os.environ.get("THEYS_GONE_LAB_SECOND_STEAM", LAB / "steam-second"))
SAVED = Path("prefix/pfx/drive_c/users/steamuser/AppData/Local/BendGame/Saved")
WIN64 = Path("game/BendGame/Binaries/Win64")
HOST_PORT = 27777
# A later-game save (day 823, 50 missions complete, outside a mission); kept outside the repository.
LATE_SAVE = Path(os.environ.get("THEYS_GONE_LAB_LATE_SAVE", HERE.parent / "saves" / "deck-missionstart-823.sav"))
# The story mission whose start trigger the later save stands in (PBC2).
LATE_SAVE_MISSION = 56
# Extra INI keys for every instance, e.g. "MissionDiscovery=1 Research.TraceEvents=1".
EXTRA_CONFIG = os.environ.get("THEYS_GONE_LAB_CONFIG", "").split()


@dataclass
class Check:
    name: str
    state: str  # PASS, FAIL or SKIP
    detail: str = ""


@dataclass
class Checks:
    items: list[Check] = field(default_factory=list)

    def check(self, name: str, ok: bool, detail: str = "") -> bool:
        self.items.append(Check(name, "PASS" if ok else "FAIL", detail))
        print(f"{'PASS' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}", flush=True)
        return ok

    def skip(self, name: str, reason: str) -> None:
        self.items.append(Check(name, "SKIP", reason))
        print(f"SKIP {name}: {reason}", flush=True)

    def verdict(self) -> str:
        """PASS only when every check ran and passed; a skipped check is not a pass."""
        states = {item.state for item in self.items}
        if "FAIL" in states:
            return "FAIL"
        if not self.items or "SKIP" in states:
            return "INCOMPLETE"
        return "PASS"


def hash_tree(root: Path) -> dict[str, str]:
    hashes = {}
    if root.is_dir():
        for path in sorted(root.rglob("*")):
            if path.is_file():
                hashes[str(path.relative_to(root))] = hashlib.sha256(path.read_bytes()).hexdigest()
    return hashes


def tree_changes(before: dict[str, str], after: dict[str, str]) -> list[str]:
    return sorted(name for name in before.keys() | after.keys() if before.get(name) != after.get(name))


class Lab:
    def __init__(self, out: Path, asi: Path):
        self.out, self.asi = out, asi
        self.out.mkdir(parents=True, exist_ok=True)
        self.commands = (out / "commands.log").open("a", encoding="utf-8")
        self.instances: list[str] = []
        self.guarded: dict[str, dict[str, str]] = {}  # instance -> hashes of saves it must never write

    def sh(self, *args: str, timeout: float = 1200, check: bool = True) -> subprocess.CompletedProcess:
        started = time.monotonic()
        result = subprocess.run([str(LAB_SH), *args], capture_output=True, text=True, timeout=timeout)
        self.commands.write(f"$ lab.sh {' '.join(args)}  [{result.returncode}, {time.monotonic() - started:.0f}s]\n"
                            f"{result.stdout}{result.stderr}\n")
        self.commands.flush()
        if check and result.returncode:
            raise RuntimeError(f"lab.sh {' '.join(args)} failed: {(result.stderr or result.stdout).strip()[-400:]}")
        return result

    @staticmethod
    def win64(name: str) -> Path:
        return LAB / name / WIN64

    @staticmethod
    def saves(name: str) -> Path:
        return LAB / name / SAVED

    def create(self, name: str, **config: str) -> None:
        self.sh("stop", name, check=False)
        self.sh("destroy", name, check=False)
        self.sh("create", name)
        self.instances.append(name)
        self.sh("deploy", name, str(self.asi))
        (self.win64(name) / "TheysGone.log").unlink(missing_ok=True)
        self.sh("config", name, "DebugTools=1", *(f"{key}={value}" for key, value in config.items()), *EXTRA_CONFIG)

    def use_save(self, name: str, save: Path) -> None:
        """Makes `save` the instance's only save, so Continue loads it; the profile stays."""
        for folder in [*self.saves(name).glob("*/SaveGames"), self.saves(name) / "SaveGames"]:
            if not folder.is_dir():
                continue
            for old in folder.glob("*.sav"):
                if old.name != "profile.sav":
                    old.unlink()
            shutil.copyfile(save, folder / "slot01.sav")
            self.commands.write(f"# {save} is the only save in {folder}\n")

    def debug(self, name: str, command: str, arg: str = "", timeout: float = 20) -> tuple[bool, str]:
        args = ["debug", name, "--timeout", str(timeout)] + (["--arg", arg] if arg else []) + [command]
        result = self.sh(*args, timeout=timeout + 30, check=False)
        text = (result.stdout + result.stderr).strip()
        return result.returncode == 0, text

    def snapshot(self, name: str) -> dict | None:
        path = self.win64(name) / "TheysGone-snapshot.json"
        ok, _ = self.debug(name, "snapshot", timeout=10)
        if not ok:
            return None
        try:
            state = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return None
        with (self.out / f"{name}-snapshots.jsonl").open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(state) + "\n")
        return state

    def wait_for(self, name: str, predicate: Callable[[dict], bool], timeout: float,
                 interval: float = 5) -> dict | None:
        """The first snapshot that satisfies the predicate, or None (the last one is still logged)."""
        deadline = time.monotonic() + timeout
        while True:
            state = self.snapshot(name)
            if state is not None and predicate(state):
                return state
            if time.monotonic() >= deadline:
                return None
            time.sleep(interval)

    def log_text(self, name: str) -> str:
        try:
            return (self.win64(name) / "TheysGone.log").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""

    def shot(self, name: str, label: str) -> None:
        self.sh("shot", name, str(self.out / f"{name}-{label}.png"), check=False)

    def guard_saves(self, name: str) -> None:
        self.guarded[name] = hash_tree(self.saves(name))

    def settle_saves(self, name: str, quiet: float = 10, timeout: float = 90) -> None:
        """Waits until the player's saves stop changing, e.g. for the autosave after loading its own world."""
        deadline, last, since = time.monotonic() + timeout, hash_tree(self.saves(name)), time.monotonic()
        while time.monotonic() < deadline and time.monotonic() - since < quiet:
            time.sleep(2)
            now = hash_tree(self.saves(name))
            if now != last:
                last, since = now, time.monotonic()

    def check_saves(self, checks: "Checks", name: str, label: str) -> None:
        """Checks the saves guarded so far and stops guarding them, e.g. before the player plays alone."""
        changes = tree_changes(self.guarded.pop(name, {}), hash_tree(self.saves(name)))
        checks.check(label, not changes, ", ".join(changes[:5]))

    def stop_all(self) -> None:
        for name in reversed(self.instances):
            self.sh("stop", name, check=False)

    def alive(self, name: str) -> bool:
        return subprocess.run(["pgrep", "-f", f"{self.win64(name)}/DaysGone[.]exe"], capture_output=True).returncode == 0

    def archive_and_destroy(self) -> None:
        self.stop_all()
        for name in self.instances:
            for suffix in ("log", "ini"):
                source = self.win64(name) / f"TheysGone.{suffix}"
                if source.exists():
                    shutil.copy2(source, self.out / f"{name}.{suffix}")
            # Wine's stderr and the engine's own log and crash reports explain hangs the plugin log cannot.
            wine = LAB / name / "gamescope.log"
            if wine.exists():
                lines = wine.read_text(encoding="utf-8", errors="replace").splitlines()[-400:]
                (self.out / f"{name}-wine.log").write_text("\n".join(lines) + "\n", encoding="utf-8")
            for log in sorted((LAB / name / SAVED / "Logs").glob("*.log")):
                shutil.copy2(log, self.out / f"{name}-ue-{log.name}")
            crashes = LAB / name / SAVED / "Crashes"
            if crashes.is_dir() and any(crashes.iterdir()):
                shutil.copytree(crashes, self.out / f"{name}-crashes", dirs_exist_ok=True)
            self.sh("destroy", name, check=False)
        self.instances.clear()


def connected(state: dict) -> bool:
    return state.get("connected") is True and state.get("pawn") is True


def settled_guest(state: dict) -> bool:
    save = state.get("save", {})
    return (connected(state) and save.get("adopted") is True and not save.get("pinned")
            and not save.get("loading") and not save.get("verifying") and state.get("health", 0) > 0)


def start_host(lab: Lab, checks: Checks, name: str = "host", save: Path | None = None) -> bool:
    lab.create(name, Transport="udp", PeerHost="", Port=str(HOST_PORT), PeerPort=str(HOST_PORT), PlayerName="Host")
    if save:
        lab.use_save(name, save)
    lab.sh("start", name)
    entered = lab.sh("enter", name, "600", check=False)
    return checks.check(f"{name} reaches gameplay", entered.returncode == 0, entered.stdout.strip()[-200:])


def start_guest(lab: Lab, checks: Checks, name: str = "guest", port: int = HOST_PORT + 1,
                steam_home: Path = SECOND_STEAM) -> bool:
    lab.create(name, Transport="udp", PeerHost="127.0.0.1", Port=str(port), PeerPort=str(HOST_PORT),
               PlayerName=name.capitalize())
    lab.sh("start", name, "--steam-home", str(steam_home))
    entered = lab.sh("enter", name, "900", check=False)
    # The guest joins at startup, before it could write a save; from then on its real saves are read-only.
    lab.guard_saves(name)
    return checks.check(f"{name} reaches gameplay", entered.returncode == 0, entered.stdout.strip()[-200:])


def wait_log(lab: Lab, name: str, text: str, timeout: float, interval: float = 2) -> str | None:
    """Waits until the instance's TheysGone.log contains the text; returns the log or None."""
    deadline = time.monotonic() + timeout
    while True:
        log = lab.log_text(name)
        if text in log:
            return log
        if time.monotonic() >= deadline:
            return None
        time.sleep(interval)


def check_joined(lab: Lab, checks: Checks, host: str, guest: str, label: str, story: bool = True) -> bool:
    joined = lab.wait_for(guest, settled_guest, timeout=420, interval=6)
    if not checks.check(f"{label}: guest loads the host's save and connects", joined is not None):
        return False
    host_state = lab.wait_for(host, connected, timeout=30)
    checks.check(f"{label}: host sees the guest", host_state is not None)
    guest_state = lab.wait_for(guest, lambda s: s.get("avatar", {}).get("live") is True, timeout=30)
    checks.check(f"{label}: guest renders the host's avatar", guest_state is not None)
    host_state = lab.wait_for(host, lambda s: s.get("avatar", {}).get("live") is True, timeout=30)
    checks.check(f"{label}: host renders the guest's avatar", host_state is not None)
    if story and host_state and guest_state:
        story_host, story_guest = host_state["story"], guest_state["story"]
        checks.check(f"{label}: story progress matches",
                     story_host["valid"] and story_guest["valid"] and story_host["hash"] == story_guest["hash"],
                     f"host {story_host['hash']:08x}/{story_host['completed']} guest "
                     f"{story_guest['hash']:08x}/{story_guest['completed']}")
    lab.shot(host, label)
    lab.shot(guest, label)
    return True


def scenario_pair(lab: Lab, checks: Checks) -> None:
    """Host enters gameplay, a guest hot-joins and loads the host's save; both see each other."""
    if not start_host(lab, checks):
        return
    if start_guest(lab, checks):
        check_joined(lab, checks, "host", "guest", "join")


def leave_to_own_save(lab: Lab, checks: Checks, guest: str = "guest") -> dict:
    """The guest leaves; a guest on the host's save returns to the title, then continues its own save."""
    ok, text = lab.debug(guest, "leave-session")
    checks.check("guest leaves through the session menu action", ok, text)
    gone = lab.wait_for("host", lambda s: s.get("connected") is False, timeout=15, interval=2)
    checks.check("host sees the goodbye within 15 s", gone is not None)
    checks.check("host keeps playing after the guest leaves", bool(gone and gone.get("health", 0) > 0))
    time.sleep(3)
    checks.check("host removes the departed guest's avatar",
                 not (lab.snapshot("host") or {}).get("avatar", {}).get("live"))
    # A guest playing on the host's save returns to the title, then continues its own save.
    title = lab.wait_for(guest, lambda s: s.get("pawn") is False and s.get("kind") == "none", timeout=60, interval=3)
    checks.check("guest returns to the title menu", title is not None)
    back = None
    for _ in range(12):
        lab.sh("key", guest, "Return", check=False)  # passes the splash; held on the menu until released
        back = lab.wait_for(guest, lambda s: s.get("save", {}).get("guard") is False, timeout=10, interval=2)
        if back:
            break
    checks.check("guest drops the host's save after leaving", back is not None)
    lab.check_saves(checks, guest, "guest's own saves untouched by the session")
    entered = lab.sh("enter", guest, "600", check=False)
    checks.check("guest continues its own save", entered.returncode == 0, entered.stdout.strip()[-200:])
    own = lab.snapshot(guest) or {}
    checks.check("guest plays its own save outside the session",
                 bool(own.get("pawn") and own.get("connected") is False and not own.get("save", {}).get("guard")),
                 f"connected {own.get('connected')} save {own.get('save')}")
    return own


def scenario_dropinout(lab: Lab, checks: Checks) -> None:
    """Join, leave cleanly, rejoin from the guest's own world, then drop out abruptly."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "join"):
        return
    leave_to_own_save(lab, checks)
    lab.settle_saves("guest")  # its own play autosaves just after loading
    lab.guard_saves("guest")  # its own play above wrote them; the second session must not
    ok, text = lab.debug("guest", "join-lan", f"127.0.0.1:{HOST_PORT}")
    checks.check("guest hot-joins again from its own world", ok, text)
    if not check_joined(lab, checks, "host", "guest", "rejoin"):
        return
    lab.sh("stop", "guest", check=False)
    lost = lab.wait_for("host", lambda s: s.get("connected") is False, timeout=30, interval=2)
    checks.check("host notices a crashed guest", lost is not None)
    time.sleep(20)
    alive = lab.snapshot("host")
    checks.check("host keeps playing after the guest crashes",
                 bool(alive and alive.get("pawn") and alive.get("health", 0) > 0 and not alive.get("avatar", {}).get("live")))
    lab.shot("host", "after-crash")


FLASHLIGHT = 1 << 1  # protocol ExtraFlags::kFlashlight


def avatar_light(state: dict) -> int:
    return state.get("avatar", {}).get("light", -1)


def check_flashlight(lab: Lab, checks: Checks, owner: str, viewer: str) -> None:
    lab.sh("key", owner, "f", check=False)
    on = lab.wait_for(owner, lambda s: s.get("flashlight", {}).get("on") == 1, timeout=10, interval=2)
    if not checks.check(f"{owner} turns the flashlight on", on is not None):
        return
    seen = lab.wait_for(viewer, lambda s: s.get("peer", {}).get("extra", 0) & FLASHLIGHT and avatar_light(s) == 1,
                        timeout=15, interval=2)
    checks.check(f"{viewer} sees {owner}'s flashlight", seen is not None,
                 f"{owner} yaw {on.get('yaw')}, beam {on.get('flashlight', {}).get('object')}")
    lab.shot(viewer, f"{owner}-flashlight-on")
    lab.sh("key", owner, "f", check=False)
    off = lab.wait_for(viewer, lambda s: avatar_light(s) == 0, timeout=15, interval=2)
    checks.check(f"{viewer} sees {owner}'s flashlight go off", off is not None)


def hours_apart(a: float, b: float) -> float:
    return min(abs(a - b), 24 - abs(a - b))


def check_world_and_enemies(lab: Lab, checks: Checks) -> None:
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session for world and enemy tests", ok, text):
        return
    try:
        ok, text = lab.debug("host", "time-shift")
        checks.check("host shifts the time of day", ok, text)
        host = lab.snapshot("host") or {}
        target = host.get("world", {}).get("time", -1)
        guest = lab.wait_for("guest", lambda s: s.get("world", {}).get("valid") and
                             hours_apart(s["world"]["time"], target) < 0.5, timeout=30, interval=3)
        checks.check("guest follows the host's time of day", guest is not None, f"host {target:.2f}")
        ok, text = lab.debug("host", "weather-next")
        checks.check("host changes the weather", ok, text)
        time.sleep(5)
        weather = (lab.snapshot("host") or {}).get("world", {}).get("weather")
        guest = lab.wait_for("guest", lambda s: s.get("world", {}).get("weather") == weather, timeout=60, interval=5)
        checks.check("guest follows the host's weather", guest is not None, f"host weather {weather}")
        lab.shot("guest", "world")
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        ok, text = lab.debug("host", "spawn-pack")
        checks.check("host spawns an enemy pack", ok, text)
        host = lab.wait_for("host", lambda s: s.get("enemies", {}).get("sources", 0) > 0, timeout=20, interval=2)
        checks.check("host streams its enemies", host is not None)
        guest = lab.wait_for("guest", lambda s: s.get("enemies", {}).get("replicas", 0) > 0, timeout=30, interval=3)
        sources = host.get("enemies", {}).get("sources", 0) if host else 0
        replicas = guest.get("enemies", {}).get("replicas", 0) if guest else 0
        checks.check("guest sees the host's enemies", guest is not None, f"host sources {sources}, guest replicas {replicas}")
        lab.shot("guest", "enemies")
        lab.shot("host", "enemies")
        # Enemies fight the guest through the host's stand-in, which is pinned in place without movement.
        engaged = None
        deadline = time.time() + 45
        while engaged is None and time.time() < deadline:
            targeting = re.findall(r"enemies target the partner (\d+)", lab.log_text("host")[host_mark:])
            hits = re.findall(r"partner enemy hit you for [\d.]+", lab.log_text("guest")[guest_mark:])
            if hits or any(int(n) > 0 for n in targeting):
                engaged = f"targeting the partner {max(map(int, targeting), default=0)}; hits {', '.join(hits) or 'none'}"
            else:
                time.sleep(3)
        checks.check("host's enemies engage the guest through its stand-in", engaged is not None, engaged or "none")
    finally:
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)


def peer_meters(state: dict) -> float:
    return state.get("peer", {}).get("distance", -100) / 100


MOVE_STEP_M = 300  # a longer move-by lands in terrain that is not streamed in yet


def horizontal_meters(a: list, b: list) -> float:
    return ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5 / 100


def walk(lab: Lab, who: str, east: int, north: int = 0, step_m: int = MOVE_STEP_M) -> tuple[bool, str]:
    """Move in steps short enough for the ground ahead to stream in; each step must land where it was sent."""
    total = (east ** 2 + north ** 2) ** 0.5
    steps = max(1, int(-(-total // step_m)))
    for i in range(steps):
        before = (lab.snapshot(who) or {}).get("pos")
        if not before:
            return False, f"no pawn after {i} of {steps} steps"
        ok, text = lab.debug(who, "move-by", f"{east / steps:.0f} {north / steps:.0f}")
        if not ok:
            return False, f"step {i + 1}: {text}"
        landed = lab.wait_for(who, lambda s: s.get("pawn") and not s.get("moving"), timeout=40, interval=2)
        moved = horizontal_meters(landed["pos"], before) if landed else 0
        if not landed or abs(moved - total / steps) > 20:
            last = lab.snapshot(who) or {}
            return False, (f"step {i + 1} of {steps} from {[round(v) for v in before]} moved {moved:.0f} m; "
                           f"pawn {last.get('pawn')} at {last.get('pos')}")
    return True, f"{total:.0f} m in {steps} steps"


def walk_east(lab: Lab, who: str, meters: int) -> tuple[bool, str]:
    return walk(lab, who, meters)


def check_avatars(lab: Lab, checks: Checks, label: str) -> None:
    """Each side rebuilds the other's avatar after a jump once its own player has settled."""
    for who in ("host", "guest"):
        seen = lab.wait_for(who, lambda s: s.get("avatar", {}).get("live") and not s.get("avatar", {}).get("hidden"),
                            timeout=30, interval=2)
        checks.check(f"{who} sees its partner again {label}", seen is not None,
                     f"avatar {(lab.snapshot(who) or {}).get('avatar')}")


def check_distance(lab: Lab, checks: Checks) -> None:
    """The guest wanders off in steps, then both ways of regrouping bring the players together."""
    start = lab.snapshot("host") or {}
    base = peer_meters(start)
    # The prologue's play area ends about 1100 m east of the base save's start.
    for east in (100, 300, 400):
        before = peer_meters(lab.snapshot("host") or {})
        ok, text = walk_east(lab, "guest", east)
        if not checks.check(f"guest walks {east} m further east", ok, text):
            return
        moved = lab.wait_for("host", lambda s: s.get("connected") and peer_meters(s) > before + east * 0.8,
                             timeout=60, interval=3)
        far = peer_meters(moved) if moved else -1
        checks.check(f"host tracks the guest about {far:.0f} m away", moved is not None,
                     f"start {base:.0f} m, before {before:.0f} m")
        time.sleep(10)
        host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
        checks.check(f"both stay connected and alive at {far:.0f} m",
                     connected(host) and connected(guest) and host.get("health", 0) > 0 and guest.get("health", 0) > 0,
                     f"host avatar {host.get('avatar')}, enemies {host.get('enemies')}; guest avatar "
                     f"{guest.get('avatar')}, enemies {guest.get('enemies')}, separated {host.get('separated')}")
        lab.shot("guest", f"far-{east}")
    check_boundary_reload(lab, checks)
    ok, text = lab.debug("guest", "teleport")
    checks.check("guest teleports to the host", ok, text)
    near = lab.wait_for("guest", lambda s: 0 <= peer_meters(s) < 15, timeout=40, interval=2)
    checks.check("guest arrives within 15 m of the host", near is not None)
    time.sleep(10)
    guest = lab.snapshot("guest") or {}
    checks.check("guest is still alive and near the host after landing",
                 guest.get("health", 0) > 0 and 0 <= peer_meters(guest) < 30, f"{peer_meters(guest):.1f} m")
    check_avatars(lab, checks, "after the guest's teleport")
    lab.shot("guest", "teleported")
    ok, text = walk_east(lab, "host", 300)
    if checks.check("host walks 300 m east", ok, text):
        lab.wait_for("host", lambda s: peer_meters(s) > 200, timeout=60, interval=3)
        ok, text = lab.debug("host", "teleport")
        checks.check("host teleports to the guest", ok, text)
        near = lab.wait_for("host", lambda s: 0 <= peer_meters(s) < 15, timeout=40, interval=2)
        checks.check("host arrives within 15 m of the guest", near is not None)
        check_avatars(lab, checks, "after the host's teleport")


def check_boundary_reload(lab: Lab, checks: Checks) -> None:
    """The guest leaves the play area; its game reloads the checkpoint while the session carries on."""
    ok, text = walk_out(lab, "guest", 1, 0, 800)
    if not checks.check("guest's game reloads its checkpoint past the play area", not ok and "pawn lost" in text, text):
        return
    back = lab.wait_for("guest", lambda s: s.get("pawn") and s.get("health", 0) > 0, timeout=120, interval=3)
    checks.check("guest respawns after the checkpoint reload", back is not None)
    time.sleep(10)
    host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
    checks.check("session holds through the guest's checkpoint reload", connected(host) and connected(guest),
                 f"host connected {host.get('connected')} guest connected {guest.get('connected')}")
    check_avatars(lab, checks, "after the guest's checkpoint reload")
    check_story_matches(lab, checks, "after the guest's checkpoint reload")


def check_story_matches(lab: Lab, checks: Checks, label: str) -> None:
    host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
    story_host, story_guest = host.get("story", {}), guest.get("story", {})
    checks.check(f"story progress matches {label}",
                 bool(story_host.get("valid") and story_host.get("hash") == story_guest.get("hash")),
                 f"host {story_host.get('hash', 0):08x}/{story_host.get('completed')} "
                 f"guest {story_guest.get('hash', 0):08x}/{story_guest.get('completed')}")


def check_host_mission(lab: Lab, checks: Checks, mission_id: int) -> None:
    """The host starts a story mission; the guest sees it as the host's and runs no copy."""
    lab.debug("host", "mission-act", f"BendGameMission.StartMissionFromID - MissionID={mission_id} OnlyLoadIfUnlocked=0")
    started = lab.wait_for("host", lambda s: bool(s.get("mission", {}).get("code")), timeout=90)
    if not checks.check("host starts the mission", started is not None,
                        f"{(started or {}).get('mission')}"):
        return
    seen = lab.wait_for("guest", lambda s: s.get("peer", {}).get("mission") == started["mission"]["id"], timeout=30)
    checks.check("guest sees the host's mission", seen is not None, f"{(seen or {}).get('peer', {}).get('mission')}")
    time.sleep(30)
    host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
    checks.check("guest runs no copy of the host's mission", not guest.get("mission", {}).get("code"),
                 f"{guest.get('mission')}")
    checks.check("session holds through the host's mission start",
                 bool(host.get("connected") and guest.get("connected") and host.get("avatar", {}).get("live")),
                 f"host connected {host.get('connected')} avatar {host.get('avatar')} guest connected "
                 f"{guest.get('connected')} story host {host.get('story', {}).get('hash', 0):08x} "
                 f"guest {guest.get('story', {}).get('hash', 0):08x} pending {guest.get('story', {}).get('pendingResync')}")


def scenario_story(lab: Lab, checks: Checks) -> None:
    """A guest early in the story joins a host far ahead: it plays the host's progress, then its own again."""
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    ahead = (lab.snapshot("host") or {}).get("story", {})
    if not checks.check("host plays the later save", bool(ahead.get("valid") and ahead.get("completed", 0) > 0),
                        f"{ahead.get('hash', 0):08x}/{ahead.get('completed')}"):
        return
    if not start_guest(lab, checks) or not check_joined(lab, checks, "host", "guest", "join"):
        return
    near = lab.wait_for("guest", lambda s: 0 <= s.get("peer", {}).get("distance", -1) < 3000, timeout=30)
    checks.check("guest starts within 30 m of the host", near is not None,
                 f"{(near or {}).get('peer', {}).get('distance')} cm")
    # The later save stands the host in a story mission's start trigger, so the guest arrives inside it.
    time.sleep(15)
    guest = lab.snapshot("guest") or {}
    checks.check("guest does not start the host's next mission itself",
                 not guest.get("mission", {}).get("code") and guest.get("story", {}).get("hash") == ahead.get("hash"),
                 f"mission {guest.get('mission', {}).get('code')!r} story {guest.get('story', {}).get('hash', 0):08x}")
    check_host_mission(lab, checks, LATE_SAVE_MISSION)
    mine = leave_to_own_save(lab, checks).get("story", {})
    checks.check("guest's own story progress is its own again",
                 bool(mine.get("valid") and mine.get("hash") != ahead.get("hash")
                      and mine.get("completed", 0) < ahead.get("completed", 0)),
                 f"own {mine.get('hash', 0):08x}/{mine.get('completed')} host {ahead.get('hash', 0):08x}/{ahead.get('completed')}")


# Open jobs active in the late save's free roam whose completion counts towards story progress.
LATE_SAVE_JOBS = ("HS_CJ_EC_01-JobData", "CC_CJ_EC_04_JobData")


def check_catch_up(lab: Lab, checks: Checks, label: str, before: int) -> None:
    """The host's progress moved on from `before`; the guest loads the host's new save and stands with it again."""
    # The host often autosaves within milliseconds of the change, so the baseline is the hash from before it.
    saved = lab.wait_for("guest", lambda s: s.get("story", {}).get("hostSaved") not in (None, 0, before),
                         timeout=30, interval=5)
    if saved is None:
        ok, text = lab.debug("host", "mission-act", "BendGameplayStatics.SaveGameOW - bCriticalSave=1", timeout=40)
        checks.check(f"{label}: host saves", ok, text)
    else:
        checks.check(f"{label}: host saves", True, f"{saved['story']['hostSaved']:08x}")
    caught = lab.wait_for("guest", lambda s: settled_guest(s) and s.get("story", {}).get("hash")
                          == s.get("story", {}).get("hostSaved") != before, timeout=420, interval=6)
    host = lab.snapshot("host") or {}
    checks.check(f"{label}: guest catches up to the host's story", caught is not None,
                 f"host {host.get('story', {}).get('hash', 0):08x}/{host.get('story', {}).get('completed')} guest "
                 f"{(lab.snapshot('guest') or {}).get('story')}")
    if caught is None:
        return
    checks.check(f"{label}: guest is beside the host", 0 <= peer_meters(caught) < 50, f"{peer_meters(caught):.1f} m")
    check_avatars(lab, checks, label)
    check_story_matches(lab, checks, label)
    lab.shot("guest", label.replace(" ", "-").replace("'", ""))


def end_host_mission(lab: Lab, code: str) -> tuple[str, str]:
    """Ends the host's story mission; returns the mission running afterwards ('' for none) and notes."""
    # "Start Ending Mission" is BP_MissionScriptBase's own ending. It is ignored until the mission has set up its
    # objectives (30-50 s after the start); PBC2 then chains straight into PBC3, which ignores it altogether.
    for _ in range(4):
        ok, text = lab.debug("host", "mission-act", "ActiveMission.Start_Ending_Mission", timeout=40)
        if not ok:
            return code, f"{text}; host process {'running' if lab.alive('host') else 'gone'}"
        after = lab.wait_for("host", lambda s: s.get("mission", {}).get("code") != code, timeout=30, interval=5)
        if after is not None:
            return after.get("mission", {}).get("code") or "", ""
    return code, f"still running; host process {'running' if lab.alive('host') else 'gone'}"


def scenario_catchup(lab: Lab, checks: Checks) -> None:
    """The guest follows the host's saved progress in free roam, and waits while the host plays a mission chain."""
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    if not start_guest(lab, checks) or not check_joined(lab, checks, "host", "guest", "join"):
        return
    progress = (lab.snapshot("host") or {}).get("story", {})
    tried = []
    for job in LATE_SAVE_JOBS:
        ok, text = lab.debug("host", "mission-act", f"{job}.CompleteTheJob", timeout=40)
        tried.append(f"{job}: {text}")
        if ok:
            break
    if not checks.check("host completes an open job", ok, "; ".join(tried)):
        return
    moved = lab.wait_for("host", lambda s: s.get("story", {}).get("completed", 0) > progress.get("completed", 0),
                         timeout=30, interval=3)
    if not checks.check("host's story progress moves on", moved is not None,
                        f"{progress.get('hash', 0):08x}/{progress.get('completed')} -> "
                        f"{(lab.snapshot('host') or {}).get('story')}"):
        return
    check_catch_up(lab, checks, "after the host's job", progress.get("hash", 0))
    caught_up = (lab.snapshot("guest") or {}).get("story", {}).get("hash")
    check_host_mission(lab, checks, LATE_SAVE_MISSION)
    host = lab.snapshot("host") or {}
    code = host.get("mission", {}).get("code")
    if not checks.check("host is in a story mission", bool(code), f"{code!r}"):
        return
    following, notes = end_host_mission(lab, code)
    if not checks.check(f"host finishes {code}", following != code, f"now {following!r} {notes}"):
        return
    if not following:
        check_catch_up(lab, checks, f"after {code}", host.get("story", {}).get("hash", 0))
        return
    # The guest must not reload into the host's chained mission. During a story mission the host announces
    # the progress of its open-world save, which the guest already plays.
    time.sleep(30)
    guest = lab.snapshot("guest") or {}
    story = guest.get("story", {})
    checks.check(f"guest waits while the host plays the chained {following}",
                 settled_guest(guest) and not guest.get("mission", {}).get("code") and
                 story.get("hash") == caught_up == story.get("hostSaved") and not story.get("pendingResync"),
                 f"connected {guest.get('connected')} mission {guest.get('mission')} story {story}")
    check_avatars(lab, checks, f"during {following}")


def check_guest_beside_host_mission(lab: Lab, checks: Checks, label: str, mission_id: int) -> None:
    """While the host plays a mission, the guest stands with it in the open world: no mission copy, no black screen."""
    clear = lab.wait_for("guest", lambda s: settled_guest(s) and not s.get("black"), timeout=30, interval=3)
    guest = clear or lab.snapshot("guest") or {}
    checks.check(f"{label}: guest's screen is not left black", clear is not None,
                 f"black {guest.get('black')} cinematic {guest.get('cinematic')}")
    checks.check(f"{label}: guest runs no copy of the host's mission", not guest.get("mission", {}).get("code"),
                 f"{guest.get('mission')}")
    checks.check(f"{label}: guest sees the host's mission", guest.get("peer", {}).get("mission") == mission_id,
                 f"{guest.get('peer', {}).get('mission')}")
    checks.check(f"{label}: guest is beside the host", 0 <= peer_meters(guest) < 50, f"{peer_meters(guest):.1f} m")


def scenario_midjoin(lab: Lab, checks: Checks) -> None:
    """A guest drops in while the host is inside a story mission, and stays through the next mission in the chain.

    The host's newest save is then its mission-start save; a guest that loaded it would run the mission's
    script alone. The host serves the save it had in the open world instead, and the guest catches up at the
    host's first save after the mission.
    """
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    ready = wait_log(lab, "host", "open-world snapshot", timeout=60)
    checks.check("host prebuilds an open-world snapshot", ready is not None)
    open_world = (lab.snapshot("host") or {}).get("story", {}).get("hash")
    lab.debug("host", "mission-act",
              f"BendGameMission.StartMissionFromID - MissionID={LATE_SAVE_MISSION} OnlyLoadIfUnlocked=0")
    started = lab.wait_for("host", lambda s: bool(s.get("mission", {}).get("code")), timeout=90)
    if not checks.check("host starts the mission", started is not None, f"{(started or {}).get('mission')}"):
        return
    code = started["mission"]["code"]
    time.sleep(10)  # the mission-start autosave
    if not start_guest(lab, checks) or not check_joined(lab, checks, "host", "guest", f"join during {code}",
                                                        story=False):
        return
    checks.check("host offers its open-world snapshot during the mission",
                 "offering the open-world snapshot" in lab.log_text("host"))
    guest = lab.snapshot("guest") or {}
    checks.check(f"join during {code}: guest plays the host's open-world progress",
                 guest.get("story", {}).get("hash") == open_world,
                 f"guest {guest.get('story', {}).get('hash', 0):08x} host before the mission {open_world or 0:08x}")
    checks.check(f"join during {code}: guest verified the host save",
                 "verified loaded host progress" in lab.log_text("guest"))
    check_guest_beside_host_mission(lab, checks, f"join during {code}", started["mission"]["id"])
    time.sleep(30)
    guest = lab.snapshot("guest") or {}
    checks.check(f"guest stays with the host through {code}",
                 settled_guest(guest) and 0 <= peer_meters(guest) < 50 and not guest.get("mission", {}).get("code"),
                 f"connected {guest.get('connected')} {peer_meters(guest):.1f} m mission {guest.get('mission')} "
                 f"pending {guest.get('story', {}).get('pendingResync')}")
    following, notes = end_host_mission(lab, code)
    if not checks.check(f"host finishes {code}", following != code, f"now {following!r} {notes}"):
        return
    time.sleep(30)
    host = lab.snapshot("host") or {}
    guest = lab.snapshot("guest") or {}
    checks.check(f"session holds after the host finishes {code}",
                 bool(host.get("connected") and settled_guest(guest) and not guest.get("mission", {}).get("code")),
                 f"host connected {host.get('connected')} guest connected {guest.get('connected')} "
                 f"mission {guest.get('mission')} black {guest.get('black')}")
    checks.check(f"guest still waits for the host's mission chain after {code}",
                 guest.get("story", {}).get("hash") == open_world,
                 f"guest {guest.get('story', {}).get('hash', 0):08x} host now {host.get('mission')}")
    check_avatars(lab, checks, f"after {code}")
    lab.shot("guest", f"after-{code}")


EDGE_REACH_M = 2500


def walk_out(lab: Lab, who: str, east: int, north: int, reach_m: int) -> tuple[bool, str]:
    """Steps 100 m at a time, noting where the story hash changes and where the pawn is lost."""
    notes, start = [], lab.snapshot(who) or {}
    last_hash = start.get("story", {}).get("hash")
    for done in range(100, reach_m + 1, 100):
        before = (lab.snapshot(who) or {}).get("pos")
        ok, text = lab.debug(who, "move-by", f"{east * 100} {north * 100}")
        landed = ok and lab.wait_for(who, lambda s: s.get("pawn") and not s.get("moving"), timeout=40, interval=2)
        if not landed or not before or abs(horizontal_meters(landed["pos"], before) - 100) > 20:
            notes.append(f"pawn lost at {done} m (from {[round(v / 100) for v in before or []]})")
            return False, "; ".join(notes)
        story = landed.get("story", {}).get("hash")
        if story != last_hash:
            lab.debug(who, "story-probe")
            notes.append(f"story {last_hash or 0:08x}->{story or 0:08x} at {done} m")
            last_hash = story
    notes.append(f"reached {reach_m} m")
    return True, "; ".join(notes)


def explore_edges(lab: Lab, checks: Checks, save: Path | None) -> None:
    """One player walks away from the start in each direction, to find where the game reloads it."""
    if not start_host(lab, checks, save=save):
        return
    lab.debug("host", "story-probe")
    home = (lab.snapshot("host") or {}).get("pos")
    for name, east, north in (("east", 1, 0), ("north", 0, 1), ("west", -1, 0), ("south", 0, -1)):
        ok, text = walk_out(lab, "host", east, north, EDGE_REACH_M)
        checks.check(f"host walks {EDGE_REACH_M} m {name} of the start", ok, text)
        lab.shot("host", f"edge-{name}")
        back = lab.wait_for("host", lambda s: s.get("pawn"), timeout=90, interval=3)
        if not back:
            checks.check(f"host has a pawn again after walking {name}", False)
            return
        # A checkpoint reload puts the pawn back at the start; otherwise walk back.
        here = back.get("pos")
        if horizontal_meters(here, home) > 100:
            walk(lab, "host", round((home[0] - here[0]) / 100), round((home[1] - here[1]) / 100))


def scenario_edges(lab: Lab, checks: Checks) -> None:
    explore_edges(lab, checks, None)


def scenario_edges_late(lab: Lab, checks: Checks) -> None:
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    explore_edges(lab, checks, LATE_SAVE)


def scenario_coop(lab: Lab, checks: Checks) -> None:
    """One joined session through what co-op players notice: flashlights, world, enemies, distance and regrouping."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "join"):
        return
    check_flashlight(lab, checks, "host", "guest")
    check_flashlight(lab, checks, "guest", "host")
    check_world_and_enemies(lab, checks)
    check_distance(lab, checks)
    check_story_matches(lab, checks, "at the end")


TRAVEL_LINE = re.compile(r"fast-travel: (\S+) available=(\d) (\d+) m spot")


def travel_targets(lab: Lab, who: str) -> list[tuple[str, bool, int]]:
    """The fast-travel locations the player's game lists: name, available, metres away."""
    mark = len(lab.log_text(who))
    ok, _ = lab.debug(who, "fast-travel")
    if not ok:
        return []
    return [(m[1], m[2] == "1", int(m[3])) for m in TRAVEL_LINE.finditer(lab.log_text(who)[mark:])]


def pick_travel(targets: list[tuple[str, bool, int]], low: int, high: int, avoid: str = "") -> str:
    usable = [t for t in targets if low <= t[2] <= high and t[0] != avoid]
    usable.sort(key=lambda t: (not t[1], t[2]))
    return usable[0][0] if usable else ""


def host_fast_travels(lab: Lab, checks: Checks, label: str, avoid: str = "") -> tuple[str, dict]:
    targets = travel_targets(lab, "host")
    target = pick_travel(targets, 1200, 6000, avoid)
    if not checks.check(f"{label}: host finds a fast-travel location 1.2-6 km away", bool(target),
                        f"{len(targets)} listed, {sum(t[1] for t in targets)} available"):
        return "", {}
    before = lab.snapshot("host") or {}
    ok, text = lab.debug("host", "fast-travel", target, timeout=30)
    if not checks.check(f"{label}: host fast travels to {target}", ok, text):
        return "", {}
    arrived = lab.wait_for("host", lambda s: s.get("pawn") and not s.get("black") and s.get("pos") and
                           horizontal_meters(s["pos"], before.get("pos", s["pos"])) > 1000, timeout=120, interval=4)
    checks.check(f"{label}: host arrives at {target}", arrived is not None,
                 f"from {before.get('pos')} now {(lab.snapshot('host') or {}).get('pos')}")
    return target, arrived or {}


def check_travel_together(lab: Lab, checks: Checks) -> str:
    target, _ = host_fast_travels(lab, checks, "together")
    if not target:
        return ""
    follows = wait_log(lab, "guest", "regroup: host fast travelled", timeout=30)
    checks.check("guest follows the host's fast travel", follows is not None)
    arrived = wait_log(lab, "guest", "regroup: arrived", timeout=260)
    checks.check("guest arrives with the host", arrived is not None)
    near = lab.wait_for("guest", lambda s: settled_guest(s) and not s.get("black") and 0 <= peer_meters(s) < 15,
                        timeout=60, interval=3)
    guest = near or lab.snapshot("guest") or {}
    checks.check("guest lands within 15 m of the host", near is not None,
                 f"{peer_meters(guest):.1f} m, health {guest.get('health')}, black {guest.get('black')}")
    time.sleep(10)
    guest = lab.snapshot("guest") or {}
    checks.check("guest is alive and still beside the host 10 s later",
                 guest.get("health", 0) > 0 and 0 <= peer_meters(guest) < 20 and connected(guest),
                 f"{peer_meters(guest):.1f} m, pos {guest.get('pos')}")
    bike = guest.get("regroup", {}).get("bike", -1)
    checks.check("guest's bike travelled along", 0 <= bike < 40, f"bike {bike:.1f} m from the guest")
    host = lab.snapshot("host") or {}
    checks.check("guest keeps the host's time of day after travelling",
                 hours_apart(host.get("world", {}).get("time", 0), guest.get("world", {}).get("time", 12)) < 0.5,
                 f"host {host.get('world')} guest {guest.get('world')}")
    check_avatars(lab, checks, "after travelling together")
    lab.shot("guest", "travelled")
    lab.shot("host", "travelled")
    return target


def check_travel_apart(lab: Lab, checks: Checks, previous: str) -> None:
    away = len(lab.log_text("guest"))
    ok, text = walk(lab, "guest", 450, 0, step_m=150)
    if not checks.check("guest walks 450 m away from the host", ok, text):
        return
    target, _ = host_fast_travels(lab, checks, "apart", avoid=previous)
    if not target:
        return
    stays = wait_log(lab, "guest", "not following (we were apart)", timeout=30)
    checks.check("guest that was away does not travel along", stays is not None)
    # AI health rescales with light and weather after spawning; that drop on the host's stand-in for the guest
    # once reached the guest as an enemy hit while no enemy was near.
    time.sleep(20)
    hits = re.findall(r"partner enemy hit you for [\d.]+", lab.log_text("guest")[away:])
    checks.check("guest far from the host takes no hits from the host's enemies", not hits,
                 ", ".join(hits) or "none")
    mark = len(lab.log_text("guest"))
    ok, text = lab.debug("guest", "teleport")
    checks.check("guest teleports to the host instead", ok, text)
    # A far teleport holds the guest at the host until the ground there has streamed in.
    landed = lab.wait_for("guest", lambda s: settled_guest(s) and not s.get("moving"), timeout=90, interval=3)
    placed = re.search(r"teleported (beside|on) partner \S+(?: after ([\d.]+) s)?", lab.log_text("guest")[mark:])
    guest = landed or lab.snapshot("guest") or {}
    checks.check("guest lands once the ground at the host has loaded", landed is not None and placed is not None,
                 f"{placed[0] if placed else 'no placement logged'}; moving {guest.get('moving')}")
    checks.check("guest is placed beside the host, not on it",
                 bool(placed and placed[1] == "beside" and 0.5 < peer_meters(guest) < 15), f"{peer_meters(guest):.1f} m")
    time.sleep(10)
    guest = lab.snapshot("guest") or {}
    checks.check("guest is alive after the teleport", guest.get("health", 0) > 0 and connected(guest),
                 f"{peer_meters(guest):.1f} m")
    lab.shot("guest", "teleported")


def scenario_travel(lab: Lab, checks: Checks) -> None:
    """The host fast travels; a guest nearby travels along, a guest far away stays and teleports instead."""
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    if not start_guest(lab, checks) or not check_joined(lab, checks, "host", "guest", "join"):
        return
    previous = check_travel_together(lab, checks)
    check_travel_apart(lab, checks, previous)
    check_story_matches(lab, checks, "after travelling")


def world_hours(lab: Lab, name: str) -> float:
    return (lab.snapshot(name) or {}).get("world", {}).get("time", -1)


def sleep_at_bedroll(lab: Lab, checks: Checks, name: str) -> tuple[float, float]:
    before = world_hours(lab, name)
    ok, text = lab.debug(name, "interact", "Sleep")
    checks.check(f"{name} walks to the bedroll", ok, text)
    time.sleep(3)
    ok, text = lab.debug(name, "interact", "Sleep")
    checks.check(f"{name} uses the bedroll", ok, text)
    for i in range(6):
        time.sleep(5)
        lab.shot(name, f"sleep-{i}")
    time.sleep(15)
    return before, world_hours(lab, name)


def scenario_sleep(lab: Lab, checks: Checks) -> None:
    """Either player's bedroll passes time for both; the host's crosses midnight from dusk."""
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    if not start_guest(lab, checks) or not check_joined(lab, checks, "host", "guest", "join"):
        return
    ok, text = lab.debug("host", "fast-travel", "IronMikes", timeout=30)
    checks.check("host fast travels to an encampment", ok, text)
    checks.check("guest follows the fast travel", wait_log(lab, "guest", "regroup: arrived", timeout=260) is not None)
    time.sleep(15)
    before, after = sleep_at_bedroll(lab, checks, "guest")
    host = world_hours(lab, "host")
    checks.check("guest sleep advances the guest's clock", hours_apart(before, after) > 2,
                 f"guest {before:.2f} -> {after:.2f}")
    checks.check("host's clock follows the guest's sleep", hours_apart(before, host) > 2 and hours_apart(after, host) < 0.3,
                 f"guest {after:.2f}, host {host:.2f}")
    log = wait_log(lab, "host", "sleep: partner sleeps; following", timeout=5) or ""
    checks.check("host logs that it follows the sleeping guest", bool(log))
    before, after = sleep_at_bedroll(lab, checks, "host")
    guest = world_hours(lab, "guest")
    checks.check("host sleep advances the host's clock", hours_apart(before, after) > 2,
                 f"host {before:.2f} -> {after:.2f}")
    checks.check("guest's clock follows the host's sleep", hours_apart(after, guest) < 0.3,
                 f"host {after:.2f}, guest {guest:.2f}")
    host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
    checks.check("both stay connected after the sleeps", connected(host) and connected(guest),
                 f"host connected {host.get('connected')} guest connected {guest.get('connected')}")

    # A guest sleeping while the host runs a story mission must not move the mission's clock.
    lab.debug("host", "mission-act", f"BendGameMission.StartMissionFromID - MissionID={LATE_SAVE_MISSION} OnlyLoadIfUnlocked=0")
    started = lab.wait_for("host", lambda s: bool(s.get("mission", {}).get("code")), timeout=90)
    if not checks.check("host starts a mission", started is not None, f"{(started or {}).get('mission')}"):
        return
    time.sleep(15)
    sleeps, follows = (lab.log_text("guest").count("sleep: local sleep at"),
                       lab.log_text("host").count("sleep: partner sleeps; following"))
    sleep_at_bedroll(lab, checks, "guest")
    checks.check("guest sleep during the host's mission is detected",
                 lab.log_text("guest").count("sleep: local sleep at") > sleeps)
    checks.check("host logs that it does not follow during its mission",
                 wait_log(lab, "host", "not followed during a mission", timeout=5) is not None)
    checks.check("host's clock does not follow the guest's sleep",
                 lab.log_text("host").count("sleep: partner sleeps; following") == follows)
    # The host reports no clock during its mission cinematic; wait until it does.
    lab.wait_for("host", lambda s: s.get("world", {}).get("time", -1) > 0, timeout=120, interval=5)
    time.sleep(5)
    host, guest = world_hours(lab, "host"), world_hours(lab, "guest")
    checks.check("guest's clock returns to the host's after waking", host > 0 and hours_apart(host, guest) < 0.3,
                 f"host {host:.2f}, guest {guest:.2f}")
    host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
    checks.check("session holds through the refused sleep", connected(host) and connected(guest) and
                 not guest.get("mission", {}).get("code"),
                 f"host connected {host.get('connected')} guest connected {guest.get('connected')} "
                 f"guest mission {guest.get('mission')}")


def scenario_standin(lab: Lab, checks: Checks) -> None:
    """The host's enemies attack the guest's stand-in and their hits reach the guest."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "join"):
        return
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session", ok, text):
        return
    try:
        ok, text = lab.debug("host", "god-on")
        checks.check("host turns on god mode", ok, text)
        host_mark = len(lab.log_text("host"))
        ok, text = lab.debug("host", "spawn-pack")
        checks.check("host spawns an enemy pack", ok, text)
        lab.wait_for("host", lambda s: s.get("enemies", {}).get("sources", 0) > 0, timeout=20, interval=2)
        # The pack spawns 6-8 m ahead of the host. The guest walks into it and the host backs off in steps short
        # enough not to count as travel (which rebuilds the avatar and the stand-in), leaving the guest the nearest
        # target.
        host, guest = lab.snapshot("host") or {}, lab.snapshot("guest") or {}
        yaw = math.radians(host.get("yaw", {}).get("actor", 0))
        hx, hy = host.get("pos", [0, 0])[:2]
        gx, gy = guest.get("pos", [hx, hy])[:2]
        pack = (hx + math.cos(yaw) * 700, hy + math.sin(yaw) * 700)
        ok, text = walk(lab, "guest", round((pack[0] - gx) / 100), round((pack[1] - gy) / 100), step_m=30)
        checks.check("guest walks into the pack", ok, text)
        ok, text = walk(lab, "host", round(-math.cos(yaw) * 60), round(-math.sin(yaw) * 60), step_m=30)
        checks.check("host backs off 60 m without travelling", ok, text)
        guest_mark, left_mark = len(lab.log_text("guest")), len(lab.log_text("host"))
        hits: list[str] = []
        deadline = time.time() + 90
        while not hits and time.time() < deadline:
            time.sleep(5)
            hits = re.findall(r"partner enemy hit you for [\d.]+", lab.log_text("guest")[guest_mark:])
        time.sleep(3)
        host_log = lab.log_text("host")
        targeting = re.findall(r"target the partner (\d+)", host_log[host_mark:])
        sent = re.findall(r"partner stand-in took [\d.]+|swung at the partner from \d+ cm; forwarded", host_log[left_mark:])
        rebuilt = "rebuilding avatar" in host_log[host_mark:]
        checks.check("the stand-in is not rebuilt by the moves", not rebuilt, "rebuilt" if rebuilt else "kept")
        checks.check("enemies target the guest's stand-in", any(int(n) > 0 for n in targeting),
                     f"most targeting {max(map(int, targeting), default=0)}")
        checks.check("hits reach the guest after the host has left", bool(hits) and bool(sent),
                     f"guest {', '.join(hits[:3]) or 'none'}; host {', '.join(sent[:3]) or 'none'}")
        lab.shot("guest", "standin")
        lab.shot("host", "standin")
        guest = lab.snapshot("guest") or {}
        checks.check("guest stays connected", connected(guest), f"health {guest.get('health')}")
    finally:
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)


def crowd_member_count(log: str) -> int:
    counts = re.findall(r"horde-members: (\d+) visible crowd members; manager lists \d+", log)
    return int(counts[-1]) if counts else 0


def crowd_spawn_probe_readback(log: str) -> tuple[int, float, float, float] | None:
    matches = re.findall(
        r"horde-spawn-probe: target -?\d+ -?\d+ -?\d+; baseline (-?\d+(?:\.\d+)?) cm; "
        r"handle (\d+) API (-?\d+(?:\.\d+)?) cm; visible match (-?\d+(?:\.\d+)?) cm",
        log,
    )
    if not matches:
        return None
    baseline, handle, api_distance, visible_distance = matches[-1]
    return int(handle), float(baseline), float(api_distance), float(visible_distance)


def crowd_transform_readback(
    log: str,
) -> tuple[str, tuple[float, float, float], tuple[float, float, float]] | None:
    matches = re.findall(
        r"horde-transform-probe: (\S+) target (-?\d+) (-?\d+) (-?\d+), "
        r"observed (-?\d+) (-?\d+) (-?\d+)",
        log,
    )
    if not matches:
        return None
    component, *coordinates = matches[-1]
    target = tuple(map(float, coordinates[:3]))
    observed = tuple(map(float, coordinates[3:]))
    return component, target, observed


def crowd_transform_displacement(
    before: tuple[str, tuple[float, float, float], tuple[float, float, float]] | None,
    after: tuple[str, tuple[float, float, float], tuple[float, float, float]] | None,
) -> float | None:
    if before is None or after is None or before[0] != after[0]:
        return None
    return math.dist(before[2], after[2])


def scenario_horde(lab: Lab, checks: Checks) -> None:
    """Wake a natural horde on the host and verify its members are represented on the guest."""
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "horde"):
        return
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session", ok, text):
        return
    guest_debug = False
    try:
        guest_open, guest_text = lab.debug("guest", "begin")
        if not checks.check("guest opens a debug session", guest_open, guest_text):
            return
        guest_debug = True
        guest_god, guest_text = lab.debug("guest", "god-on")
        if not checks.check("guest enables god mode for the horde probe", guest_god, guest_text):
            return
        ok, text = lab.debug("host", "god-on")
        if not checks.check("host enables god mode for the horde probe", ok, text):
            return
        host_mark = len(lab.log_text("host"))
        guest_mark = len(lab.log_text("guest"))
        first_ok, first_text = lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(3)
        second_ok, second_text = lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(3)
        lab.debug("host", "wake-horde", "members")
        host_count = crowd_member_count(lab.log_text("host")[host_mark:])
        checks.check("host wakes a 100+ natural horde", first_ok and second_ok and host_count >= 100,
                     f"{host_count} visible nearby crowd members; each generator call is capped at 60")

        guest_members_mark = len(lab.log_text("guest"))
        lab.debug("guest", "wake-horde", "members")
        guest_count = crowd_member_count(lab.log_text("guest")[guest_members_mark:])
        checks.check("guest receives the host's natural horde", host_count >= 100 and guest_count >= 100,
                     f"host {host_count}, guest {guest_count}")
        lab.shot("host", "horde")
        lab.shot("guest", "horde")
        time.sleep(2)

        if guest_count < 100:
            guest_local_mark = len(lab.log_text("guest"))
            lab.debug("guest", "wake-horde", "hibernate 60")
            time.sleep(3)
            lab.debug("guest", "wake-horde", "hibernate 60")
            time.sleep(3)
            lab.debug("guest", "wake-horde", "members")
            guest_count = crowd_member_count(lab.log_text("guest")[guest_local_mark:])
            checks.check("guest can generate a local 100+ natural horde", guest_count >= 100,
                         f"{guest_count} visible nearby crowd members; each generator call is capped at 60")
            lab.shot("guest", "horde-local")
            if guest_count >= 100:
                spawn_mark = len(lab.log_text("guest"))
                placed, text = lab.debug("guest", "wake-horde", "place")
                checks.check("guest asks the manager to place a member at a remote transform", placed, text)
                if placed:
                    spawn_readback = crowd_spawn_probe_readback(lab.log_text("guest")[spawn_mark:])
                    for _ in range(8):
                        if spawn_readback and spawn_readback[0] != 0x7fff:
                            break
                        time.sleep(1)
                        read, _ = lab.debug("guest", "wake-horde", "members")
                        if not read:
                            break
                        spawn_readback = crowd_spawn_probe_readback(lab.log_text("guest")[spawn_mark:])
                    spawned = (
                        spawn_readback is not None
                        and spawn_readback[0] != 0x7fff
                        and spawn_readback[1] > 500
                        and spawn_readback[2] >= 0
                        and spawn_readback[3] >= 0
                    )
                    placed_at_target = (
                        spawned
                        and spawn_readback[2] <= 500
                        and spawn_readback[3] <= 250
                    )
                    detail = (
                        f"handle {spawn_readback[0]}, baseline {spawn_readback[1]:.0f} cm, "
                        f"API distance {spawn_readback[2]:.0f} cm, visible match {spawn_readback[3]:.0f} cm"
                        if spawned else "no new live member handle observed"
                    )
                    checks.check("manager spawn appears at the requested transform", placed_at_target, detail)
                    if spawned:
                        time.sleep(2)
                        updated_mark = len(lab.log_text("guest"))
                        read, text = lab.debug("guest", "wake-horde", "members")
                        checks.check("guest reads the manager-spawned member after native updates", read, text)
                        updated = crowd_spawn_probe_readback(lab.log_text("guest")[updated_mark:])
                        remains_live = (
                            updated is not None
                            and updated[0] == spawn_readback[0]
                            and updated[2] >= 0
                            and updated[3] >= 0
                            and updated[3] <= 250
                        )
                        detail = (
                            f"handle {updated[0]}, API distance {updated[2]:.0f} cm, "
                            f"visible match {updated[3]:.0f} cm"
                            if updated else "no matching handle readback"
                        )
                        checks.check("manager-spawned member remains live and mapped", remains_live, detail)
                        stays_near = remains_live and updated[2] <= 1000
                        checks.check("manager-spawned member stays near its requested transform", stays_near, detail)
                    else:
                        checks.skip("manager-spawned member remains live and mapped",
                                    "no new live member handle was observed")
                        checks.skip("manager-spawned member stays near its requested transform",
                                    "no new live member handle was observed")
                transform_mark = len(lab.log_text("guest"))
                moved, text = lab.debug("guest", "wake-horde", "move")
                checks.check("guest can move a local crowd member", moved, text)
                if moved:
                    time.sleep(2)
                    read, text = lab.debug("guest", "wake-horde", "members")
                    checks.check("guest can read local crowd state after moving", read, text)
                    result = crowd_transform_readback(lab.log_text("guest")[transform_mark:])
                    error = math.dist(result[1], result[2]) if result else None
                    held = error is not None and error < 250
                    detail = (f"{result[0]} position error {error:.0f} cm" if result
                              else "no transform readback")
                    checks.check("guest frame override holds the moved crowd member", held, detail)
                    if held:
                        time.sleep(3)
                        expired_mark = len(lab.log_text("guest"))
                        read, text = lab.debug("guest", "wake-horde", "members")
                        checks.check("guest reads crowd state after the override expires", read, text)
                        after = crowd_transform_readback(lab.log_text("guest")[expired_mark:])
                        displacement = crowd_transform_displacement(result, after)
                        resumed = displacement is not None and displacement > 250
                        detail = (f"{result[0]} moved {displacement:.0f} cm after the override expired"
                                  if displacement is not None else "no matching component readback")
                        checks.check("native crowd movement resumes after the override", resumed, detail)
                    else:
                        checks.skip("native crowd movement resumes after the override",
                                    "frame override did not hold the moved component")
                    lab.shot("guest", "horde-transform")
        host_probe_log = lab.log_text("host")[host_mark:]
        guest_probe_log = lab.log_text("guest")[guest_mark:]
        blocked_hits = re.findall(
            r"partner stand-in took [\d.]+; not forwarded \(no streamed enemy targeting it\)", host_probe_log
        )
        guest_lines = guest_probe_log.splitlines()
        replica_lines = [i for i, line in enumerate(guest_lines)
                         if "enemies: replica " in line and "swarmer_horde_" in line]
        hit_lines = [i for i, line in enumerate(guest_lines) if "enemies: partner enemy hit you for " in line]
        first_replica = min(replica_lines, default=len(guest_lines))
        pre_stream_hits = [i for i in hit_lines if i < first_replica]
        if hit_lines and replica_lines:
            checks.check("enemy replicas arrive before forwarded damage", not pre_stream_hits,
                         f"{len(replica_lines)} horde replica(s), {len(hit_lines)} hit(s), "
                         f"{len(pre_stream_hits)} hit(s) before the first replica")
        elif hit_lines:
            checks.check("enemy replicas arrive before forwarded damage", False,
                         f"{len(hit_lines)} hit(s), no horde replicas")
        else:
            checks.skip("enemy replicas arrive before forwarded damage", "no partner damage was observed")
        if blocked_hits:
            checks.check("unstreamed enemy hits do not damage the guest", not pre_stream_hits,
                         f"{len(blocked_hits)} stand-in hit(s) blocked; "
                         f"{len(pre_stream_hits)} hit(s) reached the guest before any horde replica")
        else:
            checks.skip("unstreamed enemy damage guard", "no stand-in hit occurred before enemy streaming")
    finally:
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)
        if guest_debug:
            lab.debug("guest", "god-off")
            ok, text = lab.debug("guest", "end", timeout=40)
            checks.check("guest debug session ends and saving is restored", ok, text)


SCENARIOS: dict[str, Callable[[Lab, Checks], None]] = {
    "horde": scenario_horde,
    "standin": scenario_standin,
    "pair": scenario_pair,
    "story": scenario_story,
    "catchup": scenario_catchup,
    "midjoin": scenario_midjoin,
    "dropinout": scenario_dropinout,
    "coop": scenario_coop,
    "edges": scenario_edges,
    "edges-late": scenario_edges_late,
    "travel": scenario_travel,
    "sleep": scenario_sleep,
}


def run(name: str, asi: Path, archive: Path) -> int:
    out = archive / f"{name}-{time.strftime('%Y%m%dT%H%M%S')}"
    lab, checks = Lab(out, asi), Checks()
    (archive / "latest").write_text(str(out) + "\n", encoding="utf-8")
    base_saves = BASE / SAVED
    before = hash_tree(base_saves)
    started = time.time()
    try:
        SCENARIOS[name](lab, checks)
    except Exception as error:  # a crashed scenario must still archive and clean up
        checks.check("scenario completes without errors", False, repr(error))
    finally:
        lab.stop_all()
        for instance, hashes in lab.guarded.items():
            changes = tree_changes(hashes, hash_tree(lab.saves(instance)))
            checks.check(f"{instance}'s own saves unchanged", not changes, ", ".join(changes[:5]))
        lab.archive_and_destroy()
        changes = tree_changes(before, hash_tree(base_saves))
        checks.check("base copy saves unchanged", not changes, ", ".join(changes[:5]))
    verdict = checks.verdict()
    (out / "results.json").write_text(json.dumps({
        "scenario": name, "verdict": verdict, "asi_sha256": hashlib.sha256(asi.read_bytes()).hexdigest(),
        "started": started, "seconds": round(time.time() - started),
        "checks": [vars(item) for item in checks.items]}, indent=2) + "\n", encoding="utf-8")
    print(f"{verdict}: {name} ({out})", flush=True)
    return {"PASS": 0, "FAIL": 1}.get(verdict, 2)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("list")
    runner = sub.add_parser("run")
    runner.add_argument("scenario", choices=sorted(SCENARIOS))
    runner.add_argument("--asi", type=Path, required=True)
    runner.add_argument("--archive", type=Path, default=LAB / "archive")
    args = parser.parse_args(argv)
    if args.command == "list":
        for key, function in SCENARIOS.items():
            print(f"{key:12} {(function.__doc__ or '').strip()}")
        return 0
    if not args.asi.is_file():
        parser.error(f"no file {args.asi}")
    return run(args.scenario, args.asi.resolve(), args.archive)


if __name__ == "__main__":
    sys.exit(main())
