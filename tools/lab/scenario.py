#!/usr/bin/env python3
"""Scripted co-op scenarios for the one-PC lab, scored PASS / FAIL / INCOMPLETE.

The verdict covers gameplay and save safety. Game shutdown is reported separately as CLEAN, KNOWN
(the SIGSEGV on Steam's IPC thread that also happens without the co-op ASI), UNVERIFIED or FAIL; any
other crash or a nonzero exit fails the run, and only the `shutdown` scenario fails on a KNOWN crash.

Runs on the lab PC next to lab.sh. Each scenario creates disposable instances, drives them through debug
commands (DebugTools=1) and reads each game's `snapshot` JSON, then archives logs, snapshots, screenshots
and a results.json under the archive directory. The base copy's saves are hashed before and after; any
change fails the run.

  scenario.py list
  scenario.py preflight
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
import socket
import subprocess
import sys
import time
from contextlib import contextmanager
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable
from uuid import uuid4

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import fake_peer

LAB_SH = HERE / "lab.sh"
LAB = Path(os.environ.get("THEYS_GONE_LAB", Path.home() / "TheysGone-lab"))
BASE = Path(os.environ.get("THEYS_GONE_LAB_BASE", Path.home() / "TheysGone-coop-test" / "run1"))
SECOND_STEAM = Path(os.environ.get("THEYS_GONE_LAB_SECOND_STEAM", LAB / "steam-second"))
SAVED = Path("prefix/pfx/drive_c/users/steamuser/AppData/Local/BendGame/Saved")
WIN64 = Path("game/BendGame/Binaries/Win64")
HOST_PORT = 27777
SANDBOX_GATEWAY = "10.89.0.1"  # lab.sh's pasta gateway; maps to the host's loopback
# StateFlags bits from src/coop/protocol.hpp, exposed as snapshot.peer.flags.
STATE_IN_VEHICLE = 1 << 1
STATE_PASSENGER = 1 << 3
STATE_ACCEPT_PASSENGERS = 1 << 5
STATE_ALIVE = 1 << 6
# A later-game save (day 823, 50 missions complete, outside a mission); kept outside the repository.
LATE_SAVE = Path(os.environ.get("THEYS_GONE_LAB_LATE_SAVE", HERE.parent / "saves" / "deck-missionstart-823.sav"))
# The story mission whose start trigger the later save stands in (PBC2).
LATE_SAVE_MISSION = 56
# Extra INI keys for every instance, e.g. "MissionDiscovery=1 Research.TraceEvents=1".
EXTRA_CONFIG = os.environ.get("THEYS_GONE_LAB_CONFIG", "").split()


def companion_resource_trace_enabled() -> bool:
    for entry in EXTRA_CONFIG:
        key, separator, value = entry.partition("=")
        if separator and key.casefold() == "research.companionresourcetrace" and value == "1":
            return True
    return False


def check_companion_resource_trace(lab, checks) -> None:
    if not companion_resource_trace_enabled():
        return
    ok, detail = lab.debug("guest", "skin-cache-state")
    checks.check("guest runtime r.SkinCaching observed", ok, detail)
    lines = [line for line in lab.log_text("guest").splitlines() if "research: companion-resource " in line]
    checks.check("guest companion asset ownership trace",
                 any("stage=resolve" in line and "asset-owner=" in line and "async-global=" in line for line in lines),
                 f"{len(lines)} trace records")
    checks.check("guest companion component assignment trace",
                 any("stage=component" in line and "component-owner=" in line and "assigned-asset=" in line
                     for line in lines),
                 f"{len(lines)} trace records")
    checks.check("guest SetSkeletalMesh implementation target captured",
                 any("stage=component" in line and "set-mesh-virtual-rva=0x" in line for line in lines),
                 f"{len(lines)} trace records")
    checks.check("guest companion component vtable captured",
                 any("stage=component" in line and re.search(r"\bcomponent-vtable-rva=0x[0-9a-f]+\b", line)
                     for line in lines),
                 f"{len(lines)} trace records")
    checks.check("guest companion GPU readiness is not inferred",
                 bool(lines) and all("gpu-ready=unknown" in line for line in lines),
                 "per-mesh GPU readiness is unavailable through the verified reflection API")
    components = [line for line in lines if "stage=component" in line]
    checks.check("guest companion meshes assigned only after PostLoad",
                 bool(components) and all("asset-loaded=yes" in line for line in components),
                 f"{sum('asset-loaded=yes' in line for line in components)}/{len(components)} component records")


def capture_companion_reflection_dump(lab, checks) -> None:
    if not companion_resource_trace_enabled():
        return
    ok, detail = lab.debug("guest", "dump-reflection", timeout=60)
    if not checks.check("guest companion reflection dump generated", ok, detail):
        return
    source = lab.win64("guest") / "TheysGone-reflection.txt"
    target = lab.out / "guest-reflection.txt"
    try:
        with source.open(encoding="utf-8", errors="replace") as stream:
            classes = sum(line.startswith("CLASS ") for line in stream)
        if not classes:
            checks.check("guest companion reflection dump archived", False, "dump contains no classes")
            return
        shutil.copy2(source, target)
    except OSError as error:
        checks.check("guest companion reflection dump archived", False, str(error))
        return
    checks.check("guest companion reflection dump archived", True, f"{classes} classes")


# Lab shutdown crash that reproduces without the co-op ASI (research log, 2026-11-30).
KNOWN_SHUTDOWN_CRASH = (11, "IPC:CSteamEngin")


@dataclass
class Check:
    name: str
    state: str  # PASS, FAIL, SKIP or KNOWN (a shutdown crash matching the known baseline)
    detail: str = ""
    kind: str = "gameplay"  # or "shutdown": process exit and clone retention only


@dataclass
class Checks:
    items: list[Check] = field(default_factory=list)
    strict_shutdown: bool = False

    def check(self, name: str, ok: bool, detail: str = "", *, kind: str = "gameplay") -> bool:
        self.items.append(Check(name, "PASS" if ok else "FAIL", detail, kind))
        print(f"{'PASS' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}", flush=True)
        return ok

    def skip(self, name: str, reason: str, *, kind: str = "gameplay") -> None:
        self.items.append(Check(name, "SKIP", reason, kind))
        print(f"SKIP {name}: {reason}", flush=True)

    def known(self, name: str, detail: str) -> None:
        self.items.append(Check(name, "KNOWN", detail, "shutdown"))
        print(f"KNOWN {name}: {detail}", flush=True)

    def gameplay_verdict(self) -> str:
        """PASS only when every gameplay check ran and passed; a skipped check is not a pass."""
        states = {item.state for item in self.items if item.kind == "gameplay"}
        if "FAIL" in states:
            return "FAIL"
        if not states or "SKIP" in states:
            return "INCOMPLETE"
        return "PASS"

    def shutdown_verdict(self) -> str:
        states = {item.state for item in self.items if item.kind == "shutdown"}
        for state, result in (("FAIL", "FAIL"), ("KNOWN", "KNOWN"), ("SKIP", "UNVERIFIED")):
            if state in states:
                return result
        return "CLEAN" if states else "NONE"

    def verdict(self) -> str:
        """The gameplay verdict, failed by any unexpected shutdown result."""
        gameplay, shutdown = self.gameplay_verdict(), self.shutdown_verdict()
        if gameplay == "FAIL" or shutdown == "FAIL" or (self.strict_shutdown and shutdown == "KNOWN"):
            return "FAIL"
        if self.strict_shutdown and shutdown in ("UNVERIFIED", "NONE"):
            return "INCOMPLETE"
        return gameplay


def hash_tree(root: Path) -> dict[str, str]:
    hashes = {}
    if root.is_dir():
        for path in sorted(root.rglob("*")):
            if path.is_file():
                hashes[str(path.relative_to(root))] = hashlib.sha256(path.read_bytes()).hexdigest()
    return hashes


def tree_changes(before: dict[str, str], after: dict[str, str]) -> list[str]:
    return sorted(name for name in before.keys() | after.keys() if before.get(name) != after.get(name))


def lab_idle() -> tuple[bool, str]:
    try:
        games = subprocess.run(["pgrep", "-x", "DaysGone.exe"], capture_output=True, text=True, timeout=10)
        if games.returncode == 0:
            return False, "Days Gone is already running; quit it through its menu before starting a scenario"
        if games.returncode != 1 or games.stdout.strip():
            return False, f"cannot check running games (pgrep status {games.returncode}): {games.stderr.strip()}"
        services = subprocess.run(
            ["systemctl", "--user", "list-units", "theys-gone-lab-*.service", "--all", "--type=service",
             "--state=active,activating,deactivating,reloading,refreshing", "--no-legend", "--plain", "--no-pager"],
            capture_output=True, text=True, timeout=10,
        )
        if services.returncode:
            return False, f"cannot check lab services (systemctl status {services.returncode}): {services.stderr.strip()}"
        if services.stdout.strip():
            return False, "a lab service is still active; stop its helpers only after its game has exited"
    except (OSError, subprocess.TimeoutExpired) as error:
        return False, f"cannot check lab availability: {error}"
    return True, "no visible Days Gone process or active lab service"


def game_coredumps(name: str, started: float) -> tuple[list[tuple[int, int, str]] | None, str]:
    """OS crash records for an instance's game since `started` as (PID, signal, crashing thread name)."""
    args = [
        "journalctl", "--boot", "--no-pager", "--output=json",
        "--output-fields=COREDUMP_PID,COREDUMP_SIGNAL,COREDUMP_TIMESTAMP,COREDUMP_THREAD_NAME",
        f"--since=@{int(started)}",
        "COREDUMP_COMM=DaysGone.exe", f"COREDUMP_USER_UNIT=theys-gone-lab-{name}.service",
    ]
    try:
        result = subprocess.run(args, capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.TimeoutExpired) as error:
        return None, f"cannot read OS crash records: {error}"
    crashes = []
    errors = []
    if result.returncode:
        errors.append(f"journalctl exited {result.returncode}")
    for line in result.stdout.splitlines():
        try:
            record = json.loads(line)
            pid = int(record["COREDUMP_PID"])
            signal = int(record["COREDUMP_SIGNAL"])
            timestamp = int(record["COREDUMP_TIMESTAMP"])
            if pid <= 0 or signal <= 0 or timestamp <= 0:
                raise ValueError("invalid PID, signal or timestamp")
            if timestamp < int(started) * 1_000_000:
                continue
            thread = record.get("COREDUMP_THREAD_NAME") or ""
            crashes.append((pid, signal, thread if isinstance(thread, str) else ""))
        except (ValueError, KeyError, TypeError) as error:
            errors.append(str(error))
    if result.stderr.strip():
        errors.append(result.stderr.strip()[-400:])
    detail = "; ".join(errors)
    if errors and not crashes:
        return None, f"cannot interpret OS crash records: {detail}"
    return crashes, detail


def game_exit_report(name: str, started: float) -> tuple[int | None, str]:
    directory = LAB / name
    try:
        token_path = directory / "exit-token"
        token_text = token_path.read_text(encoding="ascii")
        if not re.fullmatch(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\n", token_text):
            return None, "invalid exit supervision token"
        if token_path.stat().st_mtime < started:
            return None, "exit supervision token predates this run"
        token = token_text.rstrip("\n")
        text = (directory / f"exit-{token}.txt").read_text(encoding="ascii")
    except (OSError, UnicodeError) as error:
        return None, f"cannot read exit supervision evidence: {error}"
    match = re.fullmatch(rf"theys-gone-exit-v1 {re.escape(token)} ([0-9]{{1,10}}) ([0-9]{{1,10}})\n", text)
    if not match:
        return None, "invalid or mismatched exit supervision report"
    pid, code = map(int, match.groups())
    if not 0 < pid <= 0xffffffff or not 0 <= code <= 0xffffffff:
        return None, "exit supervision PID or code is out of range"
    return code, f"Windows supervisor observed PID {pid} exit code {code} (0x{code:08x})"


def screenshot_text(path: Path, *, splash: bool = False) -> str:
    if not path.is_file() or not path.stat().st_size:
        raise RuntimeError(f"no screenshot at {path}")
    ocr = shutil.which("tesseract")
    if not ocr:
        raise RuntimeError("tesseract is required to verify the screenshot")
    # Keep OCR responsive while both games are using the lab CPU.
    env = dict(os.environ, OMP_THREAD_LIMIT="1")
    tessdata = HERE.parent / "tessdata"

    def recognize(source: str, data: bytes | None, psm: str) -> str:
        args = [ocr, source, "stdout", "--psm", psm]
        if not os.environ.get("TESSDATA_PREFIX") and (tessdata / "eng.traineddata").is_file():
            args.extend(["--tessdata-dir", str(tessdata)])
        try:
            result = subprocess.run(args, input=data, capture_output=True, env=env, timeout=30)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise RuntimeError(f"screenshot OCR failed: {error}") from error
        if result.returncode:
            raise RuntimeError(f"screenshot OCR failed: {result.stderr.decode(errors='replace').strip()[-400:]}")
        return result.stdout.decode(errors="replace")

    if not splash:
        return recognize(str(path), None, "3")
    image_tool = shutil.which("magick") or shutil.which("convert")
    if not image_tool:
        raise RuntimeError("ImageMagick is required to verify the title splash")
    parts = []
    for gravity, crop, size in (("Center", "60%x30%+0+0", "200%"), ("South", "50%x40%+0+0", "300%")):
        try:
            image = subprocess.run([image_tool, str(path), "-gravity", gravity, "-crop", crop,
                                    "+repage", "-resize", size, "-normalize", "png:-"],
                                   capture_output=True, env=env, timeout=30)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise RuntimeError(f"title splash image preparation failed: {error}") from error
        if image.returncode or not image.stdout:
            raise RuntimeError(f"title splash image preparation failed: {image.stderr.decode(errors='replace')[-400:]}")
        parts.append(recognize("stdin", image.stdout, "6"))
    return "\n".join(parts)


def has_quit_confirmation(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return "QUIT TO DESKTOP" in text and "UNSAVED PROGRESS" in text


def has_load_failure(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return "LOAD FAILED" in text and "UNABLE TO LOAD GAME" in text


def has_loading_tip(text: str) -> bool:
    return "NEXT TIP" in re.sub(r"[^A-Z]+", " ", text.upper())


def has_join_warning(text: str, reason: str, headline: str = "JOIN BLOCKED") -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return headline in text and reason in text


def has_title_splash(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return "PRESS ANY KEY" in text and "GONE" in text


def has_title_continue_prompt(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return "FIGHT OR FLIGHT" in text and "CONTINUE" in text


def has_title_menu(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return "PRESS ANY KEY" not in text and any(label in text for label in ("CONTINUE", "NEW GAME"))


def has_normal_coop_menu(text: str) -> bool:
    text = re.sub(r"[^A-Z]+", " ", text.upper())
    return (all(label in text for label in ("CO OP", "JOIN GAME", "PLAYER SETTINGS", "BACK"))
            and any(status in text for status in ("STEAM UNAVAILABLE LAN ONLY",
                                                  "LOAD YOUR GAME TO HOST OR JOIN A FRIEND")))


def title_row_position(log: str, target: str) -> tuple[int, int] | None:
    states = list(re.finditer(r"ui-probe: main-menu state cursor=(-?\d+) max=(-?\d+) options=(-?\d+) "
                              r"mainPageActive=(true|false)", log))
    visible_pages = []
    for index, state in enumerate(states):
        if state.group(4) != "true":
            continue
        end = states[index + 1].start() if index + 1 < len(states) else len(log)
        details = log[state.end():end]
        widgets = re.findall(r"ui-probe: main-menu=.*? viewport=(true|false) visibility=(\S+) "
                             r"visible=(true|false)", details)
        if len(widgets) != 1:
            return None
        viewport, visibility, visible = widgets[0]
        if viewport == "true" and visible == "true" and visibility not in ("hidden", "collapsed"):
            visible_pages.append((state, details))
    if len(visible_pages) != 1:
        return None
    state, details = visible_pages[0]
    menus = re.findall(r"ui-probe: main-menu instance MenuOptionNames_Text num=(\d+) max=\d+ \[([^\]]*)\]", details)
    if len(menus) != 1:
        return None
    cursor, maximum, options = state.group(1, 2, 3)
    count, text = menus[0]
    labels = [label.strip() for label in text.split("|")]
    cursor, maximum, options, count = map(int, (cursor, maximum, options, count))
    labels = [label.upper() for label in labels]
    if (count < 1 or count != options or count != maximum or len(labels) != count
            or labels[-1] != "QUIT TO DESKTOP" or labels.count(target) != 1 or not 0 <= cursor < count):
        return None
    return cursor, labels.index(target)


class Lab:
    def __init__(self, out: Path, asi: Path):
        self.out, self.asi = out, asi
        self.out.mkdir(parents=True, exist_ok=True)
        self.commands = (out / "commands.log").open("a", encoding="utf-8")
        self.instances: list[str] = []
        self.guarded: dict[str, dict[str, str]] = {}  # instance -> hashes of saves it must never write
        self.guarded_allow: dict[str, tuple[str, ...]] = {}
        self.quit_blocked: dict[str, str] = {}
        self.save_history: list[dict] = []
        self.base_hashes: dict[str, str] = {}
        self.sandboxed: set[str] = set()  # started with their own Steam user, in a pasta network namespace
        self.transport = "lan"  # "steam" runs the session through the host's public Steam lobby
        self.lobby = 0

    def sh(self, *args: str, timeout: float = 1200, check: bool = True) -> subprocess.CompletedProcess:
        if args[:1] == ("start",):
            self.keep_log(args[1])
            if "--steam-home" in args:
                self.sandboxed.add(args[1])
        started = time.monotonic()
        result = subprocess.run([str(LAB_SH), *args], capture_output=True, text=True, timeout=timeout)
        self.commands.write(f"$ lab.sh {' '.join(args)}  [{result.returncode}, {time.monotonic() - started:.0f}s]\n"
                            f"{result.stdout}{result.stderr}\n")
        self.commands.flush()
        if check and result.returncode:
            raise RuntimeError(f"lab.sh {' '.join(args)} failed: {(result.stderr or result.stdout).strip()[-400:]}")
        return result

    def keep_log(self, name: str) -> None:
        """The plugin truncates its log at startup; keeps an earlier session's log as <name>-run<N>.log."""
        log = self.win64(name) / "TheysGone.log"
        if not log.exists():
            return
        runs = 1
        while (self.out / f"{name}-run{runs}.log").exists():
            runs += 1
        shutil.copy2(log, self.out / f"{name}-run{runs}.log")

    @staticmethod
    def win64(name: str) -> Path:
        return LAB / name / WIN64

    @staticmethod
    def saves(name: str) -> Path:
        return LAB / name / SAVED

    def create(self, name: str, **config: str) -> None:
        self.sh("create", name)
        self.instances.append(name)
        self.sh("deploy", name, str(self.asi))
        (self.win64(name) / "TheysGone.log").unlink(missing_ok=True)
        self.sh("config", name, "DebugTools=1", "Visibility=private",
                *(f"{key}={value}" for key, value in config.items()), *EXTRA_CONFIG)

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

    def shot(self, name: str, label: str) -> bool:
        return self.sh("shot", name, str(self.out / f"{name}-{label}.png"), check=False).returncode == 0

    def record_baselines(self) -> None:
        (self.out / "save-baselines.json").write_text(json.dumps({
            "base": self.base_hashes, "guarded": self.guarded, "allowed": self.guarded_allow,
            "history": self.save_history,
        }, indent=2) + "\n", encoding="utf-8")

    def guard_saves(self, name: str, *, allow: tuple[str, ...] = ()) -> None:
        if not self.saves(name).is_dir():
            raise RuntimeError(f"{name}'s save directory is missing")
        hashes = hash_tree(self.saves(name))
        if not any(Path(path).suffix.lower() == ".sav" for path in hashes):
            raise RuntimeError(f"{name}'s save directory contains no saves")
        self.guarded[name] = hashes
        self.guarded_allow[name] = allow
        self.save_history.append({"instance": name, "event": "guard", "hashes": self.guarded[name]})
        self.record_baselines()

    def settle_saves(self, name: str, quiet: float = 10, timeout: float = 90) -> None:
        """Waits until the player's saves stop changing, e.g. for the autosave after loading its own world."""
        deadline, last, since = time.monotonic() + timeout, hash_tree(self.saves(name)), time.monotonic()
        while time.monotonic() < deadline and time.monotonic() - since < quiet:
            time.sleep(2)
            now = hash_tree(self.saves(name))
            if now != last:
                last, since = now, time.monotonic()
        if time.monotonic() - since < quiet:
            raise RuntimeError(f"{name}'s saves did not settle within {timeout:.0f} seconds")

    def observe_saves(self, name: str, label: str, before: dict[str, str]) -> list[str]:
        after = hash_tree(self.saves(name))
        changes = tree_changes(before, after)
        self.save_history.append({"instance": name, "event": "check", "label": label,
                                  "hashes": after, "changes": changes})
        self.record_baselines()
        return changes

    def check_saves(self, checks: "Checks", name: str, label: str, allow: tuple[str, ...] = (), *,
                    retain: bool = False) -> bool:
        """Check guarded saves; retain the baseline when it must also be checked after process exit."""
        if name not in self.guarded:
            return checks.check(label, False, "no save baseline was recorded")
        baseline = self.guarded[name]
        changes = self.observe_saves(name, label, baseline)
        allowed = [change for change in changes if Path(change).name in allow]
        changes = [change for change in changes if change not in allowed]
        if changes:
            return checks.check(label, False, ", ".join(changes[:5]))
        if allowed:
            print(f"INFO {label}: allowed changes {', '.join(allowed)}", flush=True)
        if retain:
            return checks.check(label, True)
        del self.guarded[name]
        allowed_after_exit = self.guarded_allow.pop(name, ())
        try:
            self.record_baselines()
        except OSError:
            self.guarded[name] = baseline
            self.guarded_allow[name] = allowed_after_exit
            raise
        return checks.check(label, True)

    def alive(self, name: str) -> bool:
        result = subprocess.run(["pgrep", "-x", "DaysGone.exe"], capture_output=True, text=True)
        if result.returncode == 1:
            return False
        if result.returncode:
            raise RuntimeError(f"cannot check game processes: pgrep status {result.returncode}")
        if not result.stdout.split():
            raise RuntimeError("cannot check game processes: no process IDs")
        expected = str(self.win64(name) / "DaysGone.exe")
        wine_path = "Z:" + expected.replace("/", "\\")
        for pid in result.stdout.split():
            if not pid.isdigit():
                raise RuntimeError("cannot check game processes: invalid process ID")
            args = subprocess.run(["ps", "-ww", "-p", pid, "-o", "args="], capture_output=True, text=True)
            if args.returncode or not args.stdout.strip():
                raise RuntimeError(f"cannot inspect game process {pid}")
            command = args.stdout.strip()
            if any(command == path or command.startswith(path + " ") for path in (expected, wine_path)):
                return True
        return False

    def title_row_position(self, name: str, target: str) -> tuple[int, int] | None:
        mark = len(self.log_text(name))
        ok, _ = self.debug(name, "ui-probe")
        return title_row_position(self.log_text(name)[mark:], target) if ok else None

    def reveal_title(self, name: str, timeout: float = 180, *,
                     allow_splash_menu: bool = False) -> tuple[dict | None, str]:
        deadline = time.monotonic() + timeout
        dismissed_splash = False
        dismissed_continue_prompt = False
        while time.monotonic() < deadline:
            state = self.snapshot(name)
            if state and (state.get("pawn") is not False or state.get("connected") is not False
                          or not without_partner(state)):
                return None, "title state was invalid, gameplay resumed, or a session started"
            if state:
                if not self.shot(name, "title-ready"):
                    return None, "could not capture the title screen"
                image = self.out / f"{name}-title-ready.png"
                text = screenshot_text(image)
                if has_load_failure(text):
                    return None, "native LOAD FAILED dialog is visible"
                if has_title_continue_prompt(text):
                    save = state.get("save", {})
                    if (not dismissed_continue_prompt and state.get("black") is False
                            and save.get("loading") is False and save.get("guard") is False):
                        self.sh("hold", name, "e", "0.6")
                        dismissed_continue_prompt = True
                    time.sleep(3)
                    continue
                ready = state.get("titleMenu") is True and state.get("save", {}).get("guard") is False
                if ready and has_title_menu(text) and not has_quit_confirmation(text):
                    return state, ""
                if allow_splash_menu or not dismissed_splash or state.get("titleMenu") is False:
                    splash = has_title_splash(text) or has_title_splash(
                        text + "\n" + screenshot_text(image, splash=True))
                    if (ready and allow_splash_menu and splash and not has_quit_confirmation(text)
                            and self.title_row_position(name, "QUIT TO DESKTOP") is not None):
                        return state, "native title menu verified beneath the splash"
                    if splash and (not dismissed_splash or state.get("titleMenu") is False):
                        self.sh("hold", name, "Down", "0.6")
                        dismissed_splash = True
            time.sleep(3)
        return None, "title menu or sandbox release did not become ready"

    def quit_via_menu(self, name: str) -> tuple[bool, str]:
        if not shutil.which("tesseract"):
            return False, "tesseract is required to verify the quit confirmation"
        state = self.snapshot(name)
        if not state:
            return False, "game did not answer the initial snapshot"
        if not without_partner(state):
            ok, text = self.debug(name, "leave-session")
            if not ok:
                return False, f"could not leave the session: {text}"
            state = self.wait_for(name, without_partner, timeout=30)
            if not state:
                return False, "session did not end"
        if state.get("pawn") is False and (state.get("black") is True or state.get("save", {}).get("loading") is True):
            if not self.shot(name, "cleanup-load-state"):
                return False, "could not capture the loading screen before cleanup"
            if has_load_failure(screenshot_text(self.out / f"{name}-cleanup-load-state.png")):
                return False, "native LOAD FAILED dialog is visible; clone retained"
            state = self.wait_for(name, lambda s: without_partner(s) and s.get("black") is False
                                  and s.get("save", {}).get("loading") is False
                                  and (s.get("pawn") is True or
                                       (s.get("pawn") is False and s.get("titleMenu") is True)),
                                  timeout=240, interval=3)
            if not state:
                return False, "game did not finish loading before cleanup"
        if state.get("pawn"):
            ok, text = self.debug(name, "main-menu")
            if not ok:
                return False, f"could not return to the title: {text}"
            state = self.wait_for(name, lambda s: s.get("pawn") is False, timeout=120)
            if not state:
                return False, "game did not return to the title"

        state, detail = self.reveal_title(name, allow_splash_menu=True)
        if not state:
            return False, detail

        position = self.title_row_position(name, "QUIT TO DESKTOP")
        if position is None:
            return False, "could not verify the native Quit to Desktop row"
        cursor, target = position
        attempts = 0
        while cursor < target and attempts < target * 3:
            self.sh("hold", name, "Down", "0.6")
            time.sleep(0.4)
            position = self.title_row_position(name, "QUIT TO DESKTOP")
            if position is None or position[1] != target or position[0] < cursor:
                return False, "title menu changed while selecting Quit to Desktop"
            cursor = position[0]
            attempts += 1
        if cursor != target:
            return False, "could not select the native Quit to Desktop row"
        self.sh("hold", name, "Return", "0.6")

        image = self.out / f"{name}-quit-confirmation.png"
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            if not self.shot(name, "quit-confirmation"):
                return False, "could not capture the native quit confirmation"
            # The existing center crop also makes the native dialog's small warning text readable.
            if (has_quit_confirmation(screenshot_text(image))
                    or has_quit_confirmation(screenshot_text(image, splash=True))):
                break
            time.sleep(2)
        else:
            return False, "the native quit confirmation was not visible"
        self.sh("hold", name, "Return", "0.6")
        deadline = time.monotonic() + 90
        last = ""
        while time.monotonic() < deadline:
            result = self.sh("stop", name, check=False, timeout=30)
            last = (result.stderr or result.stdout).strip()
            if result.returncode == 0:
                if "process: exiting" not in self.log_text(name):
                    return False, "game stopped without a process-detach log"
                return True, "Return sent at native quit confirmation; game and lab service stopped"
            time.sleep(3)
        return False, f"game or lab service did not exit: {last[-400:]}"

    def stop_all(self, checks: "Checks") -> dict[str, bool]:
        stopped = {}
        for name in reversed(self.instances):
            if name in self.quit_blocked:
                stopped[name] = False
                checks.check(f"{name} quit requested and game stopped", False, self.quit_blocked[name])
                continue
            try:
                ok, detail = self.quit_via_menu(name)
            except (OSError, RuntimeError, subprocess.SubprocessError) as error:
                ok, detail = False, str(error)
            checks.check(f"{name} quit requested and game stopped", ok, detail)
            try:
                result = self.sh("stop", name, check=False, timeout=30)
                stopped[name] = ok and result.returncode == 0
                if result.returncode:
                    checks.check(f"{name} game and lab service stopped", False,
                                 (result.stderr or result.stdout).strip()[-400:])
            except (OSError, subprocess.SubprocessError) as error:
                stopped[name] = False
                checks.check(f"{name} game and lab service stopped", False, str(error))
        return stopped

    def archive_and_retain(self, stopped: dict[str, bool], checks: "Checks", crashed: set[str]) -> None:
        for name in self.instances:
            try:
                for suffix in ("log", "ini"):
                    source = self.win64(name) / f"TheysGone.{suffix}"
                    if source.exists():
                        shutil.copy2(source, self.out / f"{name}.{suffix}")
                wine = LAB / name / "gamescope.log"
                if wine.exists():
                    lines = wine.read_text(encoding="utf-8", errors="replace").splitlines()[-400:]
                    (self.out / f"{name}-wine.log").write_text("\n".join(lines) + "\n", encoding="utf-8")
                for evidence in [LAB / name / "exit-token", *(LAB / name).glob("exit-*.txt")]:
                    if evidence.exists():
                        shutil.copy2(evidence, self.out / f"{name}-{evidence.name}")
                for log in sorted((LAB / name / SAVED / "Logs").glob("*.log")):
                    shutil.copy2(log, self.out / f"{name}-ue-{log.name}")
                crashes = LAB / name / SAVED / "Crashes"
                if crashes.is_dir() and any(crashes.iterdir()):
                    shutil.copytree(crashes, self.out / f"{name}-crashes", dirs_exist_ok=True)
            except OSError as error:
                checks.check(f"{name} diagnostics archived", False, str(error))
                continue
            if not stopped.get(name):
                reason = "game exit or lab cleanup was not verified"
            elif name in crashed:
                reason = "abnormal exit or OS crash recorded"
            else:
                reason = "clean process exit not verified"
            checks.skip(f"{name} clone destroyed", f"{reason}; clone retained", kind="shutdown")


def connected(state: dict) -> bool:
    return state.get("connected") is True and state.get("pawn") is True


def settled_guest(state: dict) -> bool:
    save = state.get("save", {})
    return (connected(state) and save.get("guard") is True and save.get("adopted") is True
            and save.get("pinned") is False and save.get("loading") is False
            and save.get("verifying") is False and state.get("health", 0) > 0)


def without_partner(state: dict) -> bool:
    """No co-op partner: no session, or only the empty Steam lobby a signed-in player hosts automatically
    (the plugin reopens it right after leave-session, so waiting for no session would never finish)."""
    if state.get("connected") or state.get("partner"):
        return False
    kind = state.get("kind")
    return kind == "none" or (kind == "steam" and state.get("host") is True and state.get("guest") is False)


def solo_gameplay(state: dict) -> bool:
    save = state.get("save", {})
    return (state.get("pawn") is True and state.get("guest") is False and state.get("connected") is False
            and state.get("black") is False and save.get("guard") is False
            and save.get("loading") is False and save.get("verifying") is False)


def story_identity(state: dict) -> tuple[int, int, int, int] | None:
    story = state.get("story", {})
    keys = ("hash", "completed", "unlocked", "episode")
    if story.get("valid") is not True or any(type(story.get(key)) is not int for key in keys):
        return None
    return story["hash"], story["completed"], story["unlocked"], story["episode"]


def check_recovered_story(lab: Lab, checks: Checks, guest: str, original: tuple[int, int, int, int]) -> None:
    recovered = lab.wait_for(guest, lambda s: solo_gameplay(s) and story_identity(s) == original, timeout=90)
    actual = story_identity(recovered or lab.snapshot(guest) or {})
    checks.check("guest recovers its exact prior story progress", recovered is not None,
                 f"before {original}, after {actual}")


def command_output(result: subprocess.CompletedProcess, limit: int = 200) -> str:
    """The tail of a lab command's output, including its stderr error (such as an `enter` startup stall)."""
    return f"{result.stdout.strip()} {(getattr(result, 'stderr', None) or '').strip()}".strip()[-limit:]


def start_host(lab: Lab, checks: Checks, name: str = "host", save: Path | None = None) -> bool:
    if lab.transport == "steam":
        lab.lobby = start_steam_host(lab, checks, name, save)
        return lab.lobby != 0
    lab.create(name, Transport="udp", PeerHost="", Port=str(HOST_PORT), PeerPort=str(HOST_PORT), PlayerName="Host")
    if save:
        lab.use_save(name, save)
    lab.sh("start", name)
    entered = lab.sh("enter", name, "600", check=False)
    return checks.check(f"{name} reaches gameplay", entered.returncode == 0, command_output(entered))


def start_guest_from_title(lab: Lab, checks: Checks, name: str = "guest", port: int = HOST_PORT + 1,
                           steam_home: Path = SECOND_STEAM, fail_guard: bool = False, *,
                           inspect_coop_menu: bool = False, join: Callable[[], tuple[bool, str]] | None = None) -> bool:
    config = {"DebugFailSaveGuard": "1"} if fail_guard else {}
    lab.create(name, Transport="menu", PeerHost="", Port=str(port), PeerPort=str(HOST_PORT),
               PlayerName=name.capitalize(), **config)
    lab.sh("start", name, "--steam-home", str(steam_home))
    lab.guard_saves(name)
    title, detail = lab.reveal_title(name, timeout=300)
    solo_title = bool(title and without_partner(title) and title.get("guest") is not True)
    if not checks.check(f"{name} reaches the title before attempting a join", solo_title, detail):
        return False
    lab.settle_saves(name)
    startup = lab.observe_saves(name, "title startup before joining", lab.guarded[name])
    print(f"INFO {name} title startup save changes: {', '.join(startup) if startup else 'none'}", flush=True)
    lab.guard_saves(name)
    if not lab.shot(name, "title-before-join"):
        print(f"INFO could not archive {name}'s title before joining", flush=True)
    if inspect_coop_menu and not inspect_normal_coop_menu(lab, checks, name):
        return False
    ok, detail = join() if join else join_host(lab, name)
    return checks.check(f"{name} starts a join from the title", ok, detail)


def join_host(lab: Lab, name: str) -> tuple[bool, str]:
    if lab.transport == "steam":
        return retry_debug(lab, name, "join-steam", str(lab.lobby))
    return lab.debug(name, "join-lan", lan_host(lab, name))


def lan_host(lab: Lab, name: str, port: int = HOST_PORT) -> str:
    """The LAN address of a game on the lab's loopback, as seen from the named game."""
    return f"{SANDBOX_GATEWAY if name in lab.sandboxed else '127.0.0.1'}:{port}"


FAULT_LINE = re.compile(r"fault: exception [^\n]*")
JOIN_FAILURE = re.compile(r"session event: (Could not join[^\n]*|That lobby runs a different[^\n]*)")


def start_guest(lab: Lab, checks: Checks, name: str = "guest", port: int = HOST_PORT + 1,
                steam_home: Path = SECOND_STEAM, *, inspect_coop_menu: bool = False,
                join: Callable[[], tuple[bool, str]] | None = None) -> bool:
    if not start_guest_from_title(lab, checks, name, port, steam_home, inspect_coop_menu=inspect_coop_menu,
                                  join=join):
        return False
    entered, failure = wait_for_join(lab, name, timeout=900)
    return checks.check(f"{name} reaches gameplay", entered is not None, failure)


def wait_for_join(lab: Lab, name: str, timeout: float, interval: float = 6) -> tuple[dict | None, str]:
    """Waits for the joining game's pawn; stops early on a reported join failure or when the game exits."""
    mark = len(lab.log_text(name))
    deadline = time.monotonic() + timeout
    while True:
        state = lab.snapshot(name)
        if state is not None and state.get("pawn") is True:
            return state, ""
        log = lab.log_text(name)[mark:]
        failure = JOIN_FAILURE.findall(log)
        if not failure and state is None and not lab.alive(name):
            failure = ["the game exited"]
        if failure:
            faults = FAULT_LINE.findall(log)
            return None, "; ".join(failure + faults[-1:])[:400]
        if time.monotonic() >= deadline:
            return None, f"no pawn within {timeout:.0f} s"
        time.sleep(interval)


def wait_log(lab: Lab, name: str, text: str, timeout: float, interval: float = 2, start: int = 0) -> str | None:
    """Waits until the instance's TheysGone.log contains the text; returns the log or None."""
    deadline = time.monotonic() + timeout
    while True:
        log = lab.log_text(name)
        if text in log[start:]:
            return log
        if time.monotonic() >= deadline:
            return None
        time.sleep(interval)


def open_title_coop(lab: Lab, checks: Checks, name: str) -> bool:
    position = lab.title_row_position(name, "CO-OP")
    if not checks.check("the title CO-OP entry is selectable", position is not None):
        return False
    cursor, target = position
    attempts = 0
    while cursor != target and attempts < 3 * (target + 1):
        key = "Down" if cursor < target else "Up"
        lab.sh("hold", name, key, "0.6")
        time.sleep(0.4)
        position = lab.title_row_position(name, "CO-OP")
        if position is None or position[1] != target:
            break
        cursor = position[0]
        attempts += 1
    if not checks.check(f"{name} selects the title CO-OP entry", cursor == target):
        return False
    lab.sh("hold", name, "Return", "0.6")
    opened = wait_log(lab, name, "native ui: CO-OP menu opened", timeout=20)
    return checks.check(f"{name} opens the title CO-OP menu", opened is not None)


def inspect_normal_coop_menu(lab: Lab, checks: Checks, name: str) -> bool:
    if not open_title_coop(lab, checks, name):
        return False
    detail = "screenshot capture failed"
    for attempt in range(5):
        if lab.shot(name, "normal-coop-menu"):
            try:
                text = screenshot_text(lab.out / f"{name}-normal-coop-menu.png")
            except RuntimeError as error:
                checks.skip("normal title CO-OP menu and status are visible", str(error))
                break
            detail = "expected the menu rows and the normal session status"
            if has_normal_coop_menu(text):
                checks.check("normal title CO-OP menu and status are visible", True, detail)
                break
        if attempt == 4:
            checks.check("normal title CO-OP menu and status are visible", False, detail)
        else:
            time.sleep(2)
    lab.sh("hold", name, "Escape", "0.6")
    closed = wait_log(lab, name, "native ui: CO-OP menu closed", timeout=20)
    return checks.check(f"{name} closes the title CO-OP menu", closed is not None)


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
    if lab.transport == "steam":
        check_steam_link(lab, checks, lab.lobby, label, host, guest)
    lab.shot(host, label)
    lab.shot(guest, label)
    return True


def snapshot_peer_has_flags(state: dict, flags: int) -> bool:
    peer = state.get("peer", {})
    return isinstance(peer, dict) and peer.get("flags", 0) & flags == flags


def scenario_passenger_pair(lab: Lab, checks: Checks) -> None:
    """Board and dismount a partner's bike from the isolated free-roam fixture."""
    if not LATE_SAVE.is_file():
        checks.skip("isolated late-game passenger save is available", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    probe_ok, probe_detail = lab.debug("host", "vehicle-probe")
    if not checks.check("host vehicle probe completes", probe_ok, probe_detail):
        return
    vehicle_lines = [
        line for line in lab.log_text("host").splitlines()
        if "vehicles:" in line and ", chassis " in line
    ]
    nearby_bikes = []
    for line in vehicle_lines:
        distance = re.search(r" ([0-9]+(?:\.[0-9]+)?) m, driver ", line)
        driver = re.search(r", driver ([^,]+), chassis ", line)
        if "/Game/Vehicles/Bikes/" not in line or not distance or not driver or driver.group(1) != "none":
            continue
        meters = float(distance.group(1))
        if meters <= 5:
            nearby_bikes.append((meters, line))
    if not nearby_bikes:
        details = "; ".join(line[-180:] for line in vehicle_lines[:4]) or "no vehicle actors"
        checks.skip(
            "host has a nearby bike actor to mount",
            f"vehicle probe found {len(vehicle_lines)} vehicle actors; {details}",
        )
        return
    _, nearby_bike = min(nearby_bikes, key=lambda candidate: candidate[0])
    checks.check("host has a nearby bike actor to mount", True, nearby_bike[-240:])
    bike_capture = lab.shot("host", "passenger-bike-before-mount")
    checks.check("host captures the nearby bike before mounting", bike_capture)
    mount_ok, mount_detail = lab.debug("host", "vehicle-enter")
    if not checks.check("host enters the bike through its native driver seat", mount_ok, mount_detail):
        return
    mounted_capture = lab.shot("host", "passenger-bike-after-mount")
    checks.check("host captures the bike after native entry", mounted_capture)

    if not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "passenger pair"):
        return

    riding = lab.wait_for(
        "guest",
        lambda state: snapshot_peer_has_flags(
            state, STATE_IN_VEHICLE | STATE_ACCEPT_PASSENGERS | STATE_ALIVE
        ),
        timeout=45,
        interval=2,
    )
    ride_flags = riding["peer"]["flags"] if riding is not None else 0
    if not checks.check(
        "guest observes the host riding and offering the passenger seat",
        riding is not None,
        f"peer_flags={ride_flags:#x}",
    ):
        return

    wait_log(lab, "guest", "ride prompt: native interact spawned", 20)
    ride_prompt = lab.shot("guest", "ride-with-prompt")
    ride_text = screenshot_text(lab.out / "guest-ride-with-prompt.png") if ride_prompt else ""
    ride_text = re.sub(r"\s+", " ", ride_text.upper())
    checks.check(
        "guest sees the Ride with Host prompt",
        ride_prompt and "RIDE WITH HOST" in ride_text,
        ride_text[-200:] if ride_text else "screenshot or OCR unavailable",
    )

    board_mark = len(lab.log_text("guest"))
    board_input = lab.sh("hold", "guest", "F9", check=False)
    boarded = lab.wait_for(
        "host", lambda state: snapshot_peer_has_flags(state, STATE_PASSENGER),
        timeout=30, interval=2,
    )
    board_log = wait_log(lab, "guest", "passenger: boarded using socket", 20, start=board_mark)
    checks.check(
        "guest boards the host's passenger seat",
        board_input.returncode == 0 and boarded is not None and board_log is not None,
        f"input={board_input.returncode == 0}, flag={boarded is not None}, log={board_log is not None}",
    )
    if boarded is None:
        return

    try:
        time.sleep(2)
        get_off_prompt = lab.shot("guest", "get-off-prompt")
        get_off_text = screenshot_text(lab.out / "guest-get-off-prompt.png") if get_off_prompt else ""
        get_off_text = re.sub(r"\s+", " ", get_off_text.upper())
        checks.check(
            "guest sees the Get off prompt",
            get_off_prompt and "GET OFF" in get_off_text,
            get_off_text[-200:] if get_off_text else "screenshot or OCR unavailable",
        )
    finally:
        dismount_mark = len(lab.log_text("guest"))
        dismount_input = lab.sh("hold", "guest", "F9", check=False)
        restored_log = wait_log(
            lab, "guest", "passenger: dismounted; native body, movement, collision, and saving restored",
            30, start=dismount_mark,
        )
        dismounted = lab.wait_for(
            "host",
            lambda state: state.get("connected") is True
            and not snapshot_peer_has_flags(state, STATE_PASSENGER),
            timeout=30, interval=2,
        )
        checks.check(
            "guest dismounts and restores native state",
            dismount_input.returncode == 0 and restored_log is not None and dismounted is not None,
            f"input={dismount_input.returncode == 0}, restored={restored_log is not None}, "
            f"passenger flag cleared={dismounted is not None}",
        )


def scenario_shutdown(lab: Lab, checks: Checks) -> None:
    """One disposable game reaches its native title, then cleanup verifies menu quit and exit."""
    lab.create("shutdown", Transport="menu", PeerHost="", Discovery="0", PlayerName="Lab")
    lab.sh("start", "shutdown")
    title, detail = lab.reveal_title("shutdown", timeout=300)
    if checks.check("game reaches its native title", title is not None, detail):
        lab.settle_saves("shutdown")
        lab.guard_saves("shutdown")


def scenario_pair(lab: Lab, checks: Checks) -> None:
    """A title-screen guest checks the CO-OP menu and joins the host's save; both see each other."""
    if not start_host(lab, checks):
        return
    if start_guest(lab, checks, inspect_coop_menu=True):
        check_joined(lab, checks, "host", "guest", "join")


def steam_identity(log: str) -> str | None:
    identities = re.findall(r"(?:network|steam): Steam ready as (\d{17}) on Days Gone using ", log)
    return identities[-1] if identities else None


def distinct_steam_users(host_log: str, guest_log: str) -> tuple[bool, str]:
    host, guest = steam_identity(host_log), steam_identity(guest_log)
    if not host:
        return False, "host has no initialized Steam user"
    if not guest:
        return False, "guest has no initialized Steam user"
    if host == guest:
        return False, "both games have the same Steam user"
    return True, "both games have distinct initialized Steam users"


def native_idle_listener(probe: str) -> str | None:
    for driver in re.findall(
        r"^NETDRIVER (SteamNetDriver \S+) ServerConnection=null ClientConnections=0$", probe, re.MULTILINE
    ):
        if re.search(rf"^WORLD .* NetDriver={re.escape(driver)} .* NetworkManager=(?!null\b|<stale>|\?)\S+ \S+",
                     probe, re.MULTILINE):
            return driver
    return None


NATIVE_HOST_CONFIG = {
    "Transport": "menu", "PeerHost": "", "Discovery": "0", "PlayerName": "Host",
    "Research.SpectatorJoin": "1", "Research.GuestPawnClass": "BendDefaultPlayerPawn_C",
    "Research.PawnReplication": "1", "Research.BendHealthReplication": "1",
    "Research.ClientAuthoritativePosition": "1",
}


def check_native_idle_listener(lab: Lab, checks: Checks, label: str, archive_name: str) -> str | None:
    probe_path = lab.win64("host") / "TheysGone-net.txt"
    probe_path.unlink(missing_ok=True)
    ok, text = lab.debug("host", "net-probe", timeout=120)
    if not checks.check(f"{label}: native network probe completes", ok, text):
        return None
    if not checks.check(f"{label}: native network probe exists", probe_path.is_file()):
        return None
    probe = probe_path.read_text(encoding="utf-8", errors="replace")
    shutil.copy2(probe_path, lab.out / archive_name)
    driver = native_idle_listener(probe)
    checks.check(f"{label}: host world owns an idle SteamNetDriver", driver is not None, driver or "")
    return driver


def end_native_debug(lab: Lab, checks: Checks, name: str) -> None:
    try:
        lab.debug(name, "god-off")
    finally:
        ok, text = lab.debug(name, "end", timeout=40)
        checks.check(f"{name} debug session ends and saving is restored", ok, text)


def scenario_native_listener(lab: Lab, checks: Checks, *, drop_streaming: bool = False) -> None:
    """Test a host-only listener and menu teardown with the chosen streaming-RPC drops."""
    lab.create("host", **NATIVE_HOST_CONFIG)
    drops = "1" if drop_streaming else "0"
    lab.sh("config", "host", f"Research.DropStreamingStatus={drops}", f"Research.DropLevelVisibility={drops}")
    lab.sh("start", "host")
    entered = lab.sh("enter", "host", "600", check=False)
    if not checks.check("host starts its own gameplay", entered.returncode == 0, command_output(entered)):
        return
    lab.settle_saves("host")
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a protected debug session", ok, text):
        return
    guarded = False
    try:
        lab.guard_saves("host")
        guarded = True
        ok, text = lab.debug("host", "god-on")
        if not checks.check("host enables damage protection", ok, text):
            return
        if not steam_identity(lab.log_text("host")):
            checks.skip("host has an initialized Steam user", "host Steam user is unavailable")
            return
        checks.check("host has an initialized Steam user", True)
        ok, text = lab.debug("host", "net-listen", timeout=40)
        if not checks.check("host requests a native Steam listener", ok, text):
            return
        before = check_native_idle_listener(lab, checks, "before the hold", "host-native-net.txt")
        if not before:
            return
        time.sleep(60)
        state = lab.snapshot("host") or {}
        checks.check("host remains in solo gameplay 60 seconds after listening",
                     solo_gameplay(state) and state.get("health", 0) > 0)
        checks.check("host gameplay screenshot captured after the hold", lab.shot("host", "listener-after-hold"))
        after = check_native_idle_listener(lab, checks, "after the hold", "host-native-net-after-hold.txt")
        if after:
            checks.check("same named idle listener is present after 60 seconds", after == before, after)
    finally:
        try:
            if guarded:
                lab.check_saves(checks, "host", "host saves unchanged during the protected probe")
        finally:
            end_native_debug(lab, checks, "host")


def scenario_native_listener_drops(lab: Lab, checks: Checks) -> None:
    scenario_native_listener(lab, checks, drop_streaming=True)


def steam_state(state: dict) -> dict:
    return state.get("steam", {}) if isinstance(state.get("steam"), dict) else {}


def steam_lobby(state: dict) -> int:
    try:
        return int(steam_state(state).get("lobby", "0"))
    except ValueError:
        return 0


def hosts_public_lobby(state: dict) -> bool:
    steam = steam_state(state)
    return (state.get("kind") == "steam" and steam.get("owner") is True and steam.get("visibility") == "public"
            and steam_lobby(state) != 0 and steam.get("busy") is False)


def retry_debug(lab: Lab, name: str, command: str, arg: str = "", attempts: int = 6) -> tuple[bool, str]:
    """Steam rejects session commands while a lobby call is in flight; the game's own lobby may be opening."""
    ok, text = False, ""
    for _ in range(attempts):
        ok, text = lab.debug(name, command, arg)
        if ok or "busy" not in text:
            break
        time.sleep(5)
    return ok, text


def start_steam_host(lab: Lab, checks: Checks, name: str = "host", save: Path | None = None) -> int:
    """The host plays under the desktop Steam account and opens a public lobby; returns its ID or 0."""
    lab.create(name, Transport="menu", PeerHost="", Discovery="0", Port=str(HOST_PORT), PlayerName="Host")
    if save:
        lab.use_save(name, save)
    lab.sh("start", name)
    entered = lab.sh("enter", name, "600", check=False)
    if not checks.check(f"{name} reaches gameplay", entered.returncode == 0, command_output(entered)):
        return 0
    return open_steam_lobby(lab, checks, name)


def open_steam_lobby(lab: Lab, checks: Checks, name: str = "host") -> int:
    ready = lab.wait_for(name, lambda s: steam_state(s).get("available") is True, timeout=60, interval=3)
    if not checks.check(f"{name} has Steam", ready is not None, str(steam_state(ready or lab.snapshot(name) or {}))):
        return 0
    ok, text = retry_debug(lab, name, "host-steam", "public")
    if not checks.check(f"{name} opens a public Steam lobby", ok, text):
        return 0
    hosted = lab.wait_for(name, hosts_public_lobby, timeout=60, interval=3)
    checks.check(f"{name} owns the public lobby", hosted is not None,
                 str(steam_state(hosted or lab.snapshot(name) or {})))
    return steam_lobby(hosted) if hosted else 0


def check_steam_link(lab: Lab, checks: Checks, lobby: int, label: str,
                     host_name: str = "host", guest_name: str = "guest") -> None:
    host, guest = lab.snapshot(host_name) or {}, lab.snapshot(guest_name) or {}
    hs, gs = steam_state(host), steam_state(guest)
    checks.check(f"{label}: both games use the Steam session", host.get("kind") == "steam" and
                 guest.get("kind") == "steam", f"host {host.get('kind')}, guest {guest.get('kind')}")
    checks.check(f"{label}: the guest is in the host's lobby", steam_lobby(guest) == lobby and gs.get("owner") is False,
                 f"lobby {lobby}, guest {gs}")
    checks.check(f"{label}: Steam partners are each other",
                 hs.get("partner") == gs.get("self") and gs.get("partner") == hs.get("self")
                 and hs.get("self") not in (None, "0") and hs.get("self") != gs.get("self"),
                 f"host {hs.get('self')}->{hs.get('partner')}, guest {gs.get('self')}->{gs.get('partner')}")


def scenario_steam_pair(lab: Lab, checks: Checks) -> None:
    """Two Steam accounts: the guest joins the host's public lobby by ID, plays, leaves and rejoins over Steam."""
    lab.transport = "steam"
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    lobby = lab.lobby
    if not check_joined(lab, checks, "host", "guest", "steam join"):
        return
    check_flashlight(lab, checks, "host", "guest")
    check_flashlight(lab, checks, "guest", "host")
    check_world_and_enemies(lab, checks)
    if not leave_to_own_save(lab, checks):
        return
    host = lab.snapshot("host") or {}
    checks.check("host keeps its public lobby after the guest leaves", hosts_public_lobby(host) and
                 steam_lobby(host) == lobby, str(steam_state(host)))
    lab.settle_saves("guest")
    lab.guard_saves("guest")
    ok, text = join_host(lab, "guest")
    checks.check("guest hot-joins the Steam lobby again from its own world", ok, text)
    if check_joined(lab, checks, "host", "guest", "steam rejoin"):
        check_story_matches(lab, checks, "after the Steam rejoin")


NATIVE_GUEST_CONFIG = {
    "Transport": "menu", "PeerHost": "", "Discovery": "0", "Port": str(HOST_PORT + 1), "PlayerName": "Guest",
    "Research.PawnReplication": "1", "Research.BendHealthReplication": "1",
    "Research.ClientNavigation": "1", "Research.ClientPossess": "1",
}


def scenario_native_readiness(lab: Lab, checks: Checks) -> None:
    """Two solo games with native research settings have distinct initialized Steam users."""
    for name, config in (("host", NATIVE_HOST_CONFIG), ("guest", NATIVE_GUEST_CONFIG)):
        lab.create(name, **config)
        if name == "guest":
            lab.sh("start", name, "--steam-home", str(SECOND_STEAM))
        else:
            lab.sh("start", name)
        entered = lab.sh("enter", name, "600", check=False)
        if not checks.check(f"{name} starts its own gameplay", entered.returncode == 0,
                            command_output(entered)):
            return
    lab.settle_saves("guest")

    debug_started: set[str] = set()
    guest_guarded = False
    try:
        for name in ("host", "guest"):
            ok, text = lab.debug(name, "begin")
            if not checks.check(f"{name} opens a protected debug session", ok, text):
                return
            debug_started.add(name)
            if name == "guest":
                lab.guard_saves(name)
                guest_guarded = True
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables damage protection", ok, text):
                return

        host_log, guest_log = lab.log_text("host"), lab.log_text("guest")
        ready, detail = distinct_steam_users(host_log, guest_log)
        if ready:
            checks.check("both games have distinct initialized Steam users", True, detail)
        else:
            checks.skip("both games have distinct initialized Steam users", detail)
        for name in ("host", "guest"):
            state = lab.snapshot(name) or {}
            checks.check(f"{name} remains in solo gameplay with the research settings",
                         solo_gameplay(state) and state.get("health", 0) > 0)
    finally:
        try:
            if guest_guarded:
                lab.check_saves(checks, "guest", "guest's own saves unchanged during the protected probe")
        finally:
            try:
                if "guest" in debug_started:
                    end_native_debug(lab, checks, "guest")
            finally:
                if "host" in debug_started:
                    end_native_debug(lab, checks, "host")


def native_client_connections(probe: str) -> int:
    counts = re.findall(r"^NETDRIVER SteamNetDriver \S+ ServerConnection=.+? ClientConnections=(\d+)$", probe,
                        re.MULTILINE)
    return max((int(count) for count in counts), default=0)


def native_server_connection(probe: str, driver: str | None = None) -> str | None:
    driver_pattern = re.escape(driver) if driver else r"SteamNetDriver \S+"
    match = re.search(rf"^NETDRIVER {driver_pattern} ServerConnection=(SteamNetConnection \S+) "
                      r"ClientConnections=\d+$", probe, re.MULTILINE)
    return match.group(1) if match else None


def native_world_driver(probe: str) -> str | None:
    """The net driver of the game world (ORWorld), or None."""
    match = re.search(r"^WORLD World /Game/Maps/ORWorld/ORWorld\.ORWorld NetDriver=(\S+(?: \S+)?) DemoNetDriver=",
                      probe, re.MULTILINE)
    if match is None:
        return "no ORWorld line"
    return None if match.group(1) == "null" else match.group(1)


def native_proxies(probe: str, cls: str) -> int:
    """Actors of a class that this game holds as replicated proxies (not authority)."""
    return sum(int(count) for count in re.findall(rf"^PROXY\s+(\d+) {re.escape(cls)} role=[12]$", probe, re.MULTILINE))


def native_swarmers(probe: str) -> list[dict]:
    swarmers = []
    probe = probe.replace("\r\n", "\n")
    pattern = (r"^SWARMER: (.+?) vtable=\S+ class=\S+ Role=(\d+) [^\n]*? Owner=([^\n]+)\n"
               r"  Health=(\S+) [^\n]*?Controller=(.+?) Location=(\S+(?: \S+ \S+\))?)\n"
               r"  IsAlive=(\S+) bIsDying=\S+ bTearOff=(\S+) bHidden=(\S+) Mesh=(.+?) "
               r"SkeletalMesh=(.+?) AnimInstance=([^\n]+)(?:\n  AITarget=([^\n]+))?")
    for match in re.finditer(pattern, probe, re.MULTILINE):
        name, role, owner, health, controller, location, alive, tear_off, hidden, mesh, skeletal, anim, target = match.groups()
        try:
            value = float(health)
            if not math.isfinite(value):
                value = None
        except ValueError:
            value = None
        at = re.fullmatch(r"\((-?[\d.]+) (-?[\d.]+) (-?[\d.]+)\)", location)
        swarmers.append({"name": name, "role": int(role), "owner": owner, "controller": controller,
                         "health": value, "alive": {"true": True, "false": False}.get(alive),
                         "tearOff": {"true": True, "false": False}.get(tear_off),
                         "hidden": {"true": True, "false": False}.get(hidden), "mesh": mesh,
                         "skeletal": skeletal, "anim": anim, "target": target,
                         "at": [float(v) for v in at.groups()] if at else None})
    return swarmers


def native_swarmer_has_appearance(swarmer: dict) -> bool | None:
    assets = (swarmer["mesh"], swarmer["skeletal"], swarmer["anim"])
    if swarmer["hidden"] is True or "null" in assets:
        return False
    if swarmer["hidden"] is None or any(asset in (None, "", "<stale>", "?") for asset in assets):
        return None
    return True


def check_native_appearance(checks: Checks, label: str, swarmer: dict) -> None:
    appearance = native_swarmer_has_appearance(swarmer)
    detail = (f"hidden={swarmer['hidden']} mesh={swarmer['mesh']} "
              f"skeletal={swarmer['skeletal']} animation={swarmer['anim']}")
    if appearance is None:
        checks.skip(label, f"appearance unavailable; {detail}")
    else:
        checks.check(label, appearance, detail)


def native_diag_pawns(log: str) -> list[dict]:
    pawns = []
    for match in re.finditer(r"research: diag PAWN (.+?) Role=(\d+) RemoteRole=(\d+) .*?GetNetConnection=(\S+) "
                             r".*?IsLocallyControlled=(\S+) .*? at=\((-?\d+) (-?\d+) (-?\d+)\)"
                             r"(?: Health=(\S+) bCanBeDamaged=(\S+))?", log):
        name, role, remote, connection, local, x, y, z, health, damageable = match.groups()
        try:
            health = float(health)
            if not math.isfinite(health):
                health = None
        except (TypeError, ValueError):
            health = None
        pawns.append({"name": name, "role": int(role), "remoteRole": int(remote), "connection": connection,
                      "at": [int(x), int(y), int(z)], "health": health,
                      "local": {"true": True, "false": False}.get(local),
                      "damageable": {"true": True, "false": False}.get(damageable)})
    return pawns


def native_combat_damage(log: str, victim: str, swarmers: list[dict]) -> list[dict]:
    """Positive damage to the exact pawn, attributed to one of the recorded AI actors or controllers."""
    events = []
    pattern = (r"research: native combat damage victim=\[([^]]+)] amount=(\S+) "
               r"instigator=\[([^]]+)] attacker=\[([^]]+)] causer=\[([^]]+)]")
    for match in re.finditer(pattern, log):
        target, raw_amount, instigator, attacker, causer = match.groups()
        try:
            amount = float(raw_amount)
        except ValueError:
            continue
        if target != victim or not math.isfinite(amount) or amount <= 0:
            continue
        for enemy in swarmers:
            if attacker not in ("null", "?", "<stale>", enemy["name"]):
                continue
            if (attacker == enemy["name"] or causer == enemy["name"]
                    or (enemy["controller"] not in ("null", "?", "<stale>") and instigator == enemy["controller"])):
                events.append({"victim": target, "amount": amount, "enemy": enemy["name"],
                               "instigator": instigator, "attacker": attacker, "causer": causer})
                break
    return events


def native_unique_enemy_proxy(enemy: dict, host: list[dict], guest: list[dict]) -> dict | None:
    """Find a uniquely nearby proxy candidate; proximity does not prove network identity."""
    if not enemy["at"]:
        return None
    near = lambda a, b: math.dist(a["at"], b["at"]) <= 200
    proxies = [s for s in guest if s["role"] == 1 and s["alive"] and s["at"] and near(enemy, s)]
    if len(proxies) != 1:
        return None
    authorities = [s for s in host if s["role"] == 3 and s["alive"] and s["at"] and near(s, proxies[0])]
    if len(authorities) != 1 or authorities[0]["name"] != enemy["name"]:
        return None
    return proxies[0]


def native_remote_pawn(pawns: list[dict]) -> dict | None:
    """On the host, the guest's pawn is the one owned by a network connection."""
    return next((p for p in pawns if p["role"] == 3 and p["connection"] not in ("null", "<stale>", "?")), None)


def native_driven_pawn(pawns: list[dict]) -> dict | None:
    """On the guest, the pawn it drives through the joined controller is its autonomous proxy."""
    return next((p for p in pawns if p["role"] == 2), None)


def native_probe(lab: Lab, checks: Checks, name: str, label: str) -> str | None:
    probe_path = lab.win64(name) / "TheysGone-net.txt"
    probe_path.unlink(missing_ok=True)
    ok, text = lab.debug(name, "net-probe", timeout=120)
    if not ok or not probe_path.is_file():
        checks.check(f"{label}: {name} native network probe completes", False, text)
        return None
    probe = probe_path.read_text(encoding="utf-8", errors="replace")
    shutil.copy2(probe_path, lab.out / f"{name}-net-{label.replace(' ', '-').replace(',', '')}.txt")
    return probe


def native_diag(lab: Lab, name: str) -> list[dict]:
    before = len(lab.log_text(name))
    ok, _ = lab.debug(name, "net-diag", timeout=40)
    return native_diag_pawns(lab.log_text(name)[before:]) if ok else []


def start_native_trace(lab: Lab, checks: Checks, label: str, *, name: str = "host",
                       suppress_loading: bool = False) -> bool:
    (lab.win64(name) / "TheysGone-trace.txt").unlink(missing_ok=True)
    if not suppress_loading:
        ok, detail = lab.debug(name, "trace-on")
        return checks.check(f"{name} {label} trace starts", ok, detail)
    mark = len(lab.log_text(name))
    ok, detail = lab.debug(name, "trace-on")
    recent = lab.log_text(name)[mark:]
    armed = "native loading suppression hook installed" in recent
    return checks.check(f"{name} {label} trace starts", ok and (not suppress_loading or armed),
                        detail if not suppress_loading or armed else "suppression hook was not installed")


def finish_native_trace(lab: Lab, checks: Checks, label: str, *, name: str = "host") -> bool:
    ok, detail = lab.debug(name, "trace-off", timeout=120)
    if not ok:
        return checks.check(f"{name} {label} trace recorded", False, detail)
    path = lab.win64(name) / "TheysGone-trace.txt"
    try:
        with path.open(encoding="utf-8", errors="replace") as stream:
            header = stream.readline().strip()
    except OSError as error:
        return checks.check(f"{name} {label} trace recorded", False, str(error))
    count = re.match(r"# [\d.]+ s, (\d+) unique class\.function pairs", header)
    if not count or int(count.group(1)) == 0:
        return checks.check(f"{name} {label} trace recorded", False, header or "trace is empty")
    shutil.copy2(path, lab.out / f"{name}-trace-native-{label}.txt")
    return checks.check(f"{name} {label} trace recorded", True, header)


def check_native_loading_ambient_context(lab: Lab, checks: Checks, *, name: str = "host") -> None:
    text = lab.log_text(name)
    start = text.rfind("research: ProcessEvent trace started")
    if start < 0:
        checks.skip(f"{name} loading widget generator identified", "join trace start not found")
        return
    for line in text[start:].splitlines():
        if "loading event UI_LoadingScreenWidget_C.Construct " not in line:
            continue
        match = re.search(r" ambient-tick=\[([^\]]+)\] controller=\[([^\]]+)\] connection=\[([^\]]+)\]; caller:", line)
        if match and all(value not in ("?", "null", "<stale>") for value in match.group(1, 2)):
            checks.check(f"{name} loading widget generator identified", True,
                         f"generator={match[1]}; controller={match[2]}; connection={match[3]}")
            return
    checks.skip(f"{name} loading widget generator identified",
                "no loading widget with a live ambient generator and controller was captured")


def check_native_loading_state_samples(lab: Lab, checks: Checks, name: str) -> None:
    text = lab.log_text(name)
    start = text.rfind("research: ProcessEvent trace started")
    pattern = (r"ambient loading state \+(\d+\.\d{3})s generator=\[([^\]]+)\] "
               r"stateRaw=(-?\d+) startedRaw=(\d+) sample=(tick|trace-off)")
    samples = list(re.finditer(pattern, text[start:])) if start >= 0 else []
    if samples:
        first = samples[0]
        later = [sample for sample in samples[1:]
                 if sample[2] == first[2] and float(sample[1]) > float(first[1])]
        if later:
            last = later[-1]
            matching = [first, *later]
            ticks = sum(sample[5] == "tick" for sample in matching)
            checks.check(f"{name} loading generator state sampled over time", True,
                         f"{last[2]}; stateRaw={first[3]}->{last[3]}; "
                         f"startedRaw={first[4]}->{last[4]}; {float(last[1]) - float(first[1]):.1f} s; "
                         f"{len(matching)} samples ({ticks} tick)")
            return
    checks.skip(f"{name} loading generator state sampled over time",
                "fewer than two timed samples of the same live generator")


def check_native_loading_tick_context(lab: Lab, checks: Checks, name: str) -> None:
    text = lab.log_text(name)
    start = text.rfind("research: ProcessEvent trace started")
    trace = text[start:] if start >= 0 else ""
    pattern = (r"ambient loading state \+(\d+\.\d{3})s generator=\[([^\]]+)\] "
               r"stateRaw=-?\d+ startedRaw=\d+ sample=(tick|trace-off) "
               r"world-singleton=(same|other|null|unavailable) local-generator=(same|other|null|unavailable) "
               r"world-local=(same|other|null|unavailable)(?: actor-tick=(true|false|\?))?")
    samples = list(re.finditer(pattern, trace))
    ticks = [sample for sample in samples if sample[3] == "tick"]
    if ticks:
        first = ticks[0]
        finals = [sample for sample in samples if sample[3] == "trace-off" and sample[2] == first[2]
                  and float(sample[1]) > float(first[1])]
        if (len(finals) == 1 and trace.find("research: ambient trace removed", finals[0].end()) >= 0
                and "research: ambient trace could not be removed" not in trace):
            last = finals[0]
            count = sum(sample[2] == first[2] and float(sample[1]) <= float(last[1]) for sample in ticks)
            singleton = f"{name} loading generator singleton association recorded"
            if "unavailable" in (*first.group(4, 5, 6), *last.group(4, 5, 6)):
                checks.skip(singleton, "a singleton or local generator pointer was unavailable")
            else:
                checks.check(singleton, True,
                             f"{first[2]}; world={first[4]}->{last[4]}; local={first[5]}->{last[5]}; "
                             f"world-local={first[6]}->{last[6]}; {count} tick samples")
            actor_tick = f"{name} loading generator actor tick status recorded"
            if first[7] in (None, "?") or last[7] in (None, "?"):
                checks.skip(actor_tick, "actor tick status was unavailable")
            else:
                checks.check(actor_tick, True, f"actor-tick={first[7]}->{last[7]}; {count} tick samples")
            return
    for label in ("singleton association", "actor tick status"):
        checks.skip(f"{name} loading generator {label} recorded",
                    "matching tick and final samples or a restored trace hook are unavailable")


def check_native_loading_tick_timing(lab: Lab, checks: Checks, name: str) -> None:
    label = f"{name} loading generator hooked-call timing around pin recorded"
    text = lab.log_text(name)
    start = text.rfind("research: ProcessEvent trace started")
    trace = text[start:] if start >= 0 else ""
    pins = list(re.finditer(
        r"research: trace controller singleton pin enter=\+(\d+\.\d{6})s exit=\+(\d+\.\d{6})s", trace))
    ticks = list(re.finditer(
        r"research: ambient loading tick generator=\[([^\]]+)\] call=(\d+) "
        r"enter=\+(\d+\.\d{6})s exit=\+(\d+\.\d{6})s "
        r"world-enter=(same|other|null|unavailable) world-exit=(same|other|null|unavailable) caller:([^\n]*)", trace))
    finals = list(re.finditer(
        r"research: ambient loading state \+\d+\.\d{3}s generator=\[([^\]]+)\] [^\n]*sample=trace-off "
        r"[^\n]*target=(?:loading|local\+loading) tick-calls=(\d+)", trace))
    final_lines = [line for line in trace.splitlines()
                   if "research: ambient loading state " in line and "sample=trace-off" in line]
    if (not pins or not ticks or len(finals) != 1 or len(final_lines) != 1
            or trace.count("research: trace controller singleton pin ") != len(pins)
            or trace.count("research: ambient loading tick ") != len(ticks)
            or "ambient loading tick log limit reached" in trace
            or "ambient trace could not be removed" in trace
            or trace.find("research: ambient trace removed", finals[0].end()) < 0):
        checks.skip(label, "pin, complete per-call records, final count or restored hook unavailable")
        return
    final = finals[0]
    count = int(final[2])
    if (len(ticks) != count or [int(tick[2]) for tick in ticks] != list(range(1, count + 1))
            or any(tick[1] != final[1] or not math.isfinite(float(tick[3])) or not math.isfinite(float(tick[4]))
                   or float(tick[3]) > float(tick[4])
                   or "unavailable" in tick.group(5, 6) or "exe+0x" not in tick[7] for tick in ticks)
            or any(not math.isfinite(float(pin[1])) or not math.isfinite(float(pin[2]))
                   or float(pin[1]) > float(pin[2]) for pin in pins)):
        checks.skip(label, "per-call records, dispatch, singleton association or final count are incomplete")
        return
    intervals = []
    for pin in pins:
        before = sum(float(tick[4]) < float(pin[1]) for tick in ticks)
        after = sum(float(tick[3]) > float(pin[2]) for tick in ticks)
        intervals.append(f"before={before} overlap={count - before - after} after={after}")
    checks.check(label, True, f"{final[1]}; {count} hooked calls; " + "; ".join(intervals))


def native_pause_sample(lab: Lab, checks: Checks, name: str, stage: str) -> bool | None:
    mark = len(lab.log_text(name))
    ok, detail = lab.debug(name, "time-probe", timeout=40)
    text = lab.log_text(name)[mark:]
    samples = re.findall(r"menu time: [^\n]*global=(-?\d+(?:\.\d+)?) paused=([01]) camera-tick=([01])(?:\s|$)",
                         text)
    label = f"native {stage}: {name} pause status recorded"
    if not ok or len(samples) != 1:
        checks.skip(label, detail if not ok else "no unique fresh timing sample")
        return None
    dilation, paused, camera = samples[0]
    checks.check(label, True, f"paused={paused} global={dilation} camera-tick={camera}")
    return paused == "1"


def native_loading_suppression_counts(log: str) -> tuple[int, int] | None:
    summaries = re.findall(r"research: native loading request summary calls=(\d+) suppressed=(\d+)", log)
    return tuple(map(int, summaries[-1])) if summaries else None


def native_remote_cleanup_summary(log: str) -> tuple[int, int] | None:
    summaries = re.findall(
        r"research: native lifecycle: departed controller .* generators=(\d+) destroy-requests=\d+ reaped=(\d+)", log)
    return tuple(map(int, summaries[-1])) if summaries else None


def native_positions(lab: Lab) -> tuple[dict | None, dict | None]:
    return native_remote_pawn(native_diag(lab, "host")), native_driven_pawn(native_diag(lab, "guest"))


NATIVE_HOLD_MINUTES = 10
# The native session rewrites each player's own profile (its timestamp and per-player counters); story slots
# must stay unchanged.
NATIVE_PROFILE = ("profile.sav",)


def native_revert(lab: Lab) -> tuple[bool, str]:
    """A second net-takeover returns the local player; the reply is generic, so the log line is the evidence."""
    before = len(lab.log_text("guest"))
    ok, text = lab.debug("guest", "net-takeover", timeout=40)
    line = next((line for line in lab.log_text("guest")[before:].splitlines()
                 if "net-takeover: returned the local player" in line), None)
    return ok and line is not None and "SetPlayer failed" not in line, line or text


def scenario_native_join(lab: Lab, checks: Checks, *, combat: bool = False, presentation: bool = False,
                         trace_join: bool = False, suppress_loading: bool = False,
                         disconnect_cleanup_probe: bool = False) -> None:
    """Hypothesis: the guest joins the host through SteamNetDriver with the Run G pipeline, drives its own
    pawn beside the host for 10 minutes while a host enemy's proxy has a mesh and animation and receives
    movement and death state, then returns to its title without taking the host down."""
    for name, base_config in (("host", NATIVE_HOST_CONFIG), ("guest", NATIVE_GUEST_CONFIG)):
        config = dict(base_config)
        if suppress_loading:
            config["Research.SuppressConnectedLoading"] = "1"
        lab.create(name, **config)
        if name == "guest":
            lab.sh("start", name, "--steam-home", str(SECOND_STEAM))
        else:
            lab.sh("start", name)
        entered = lab.sh("enter", name, "600", check=False)
        if not checks.check(f"{name} starts its own gameplay", entered.returncode == 0,
                            command_output(entered)):
            return
        if presentation and name == "host":
            native_presentation_stage(lab, checks, "solo")
    lab.settle_saves("host")
    lab.settle_saves("guest")
    ready, detail = distinct_steam_users(lab.log_text("host"), lab.log_text("guest"))
    if not checks.check("both games have distinct initialized Steam users", ready, detail):
        return
    lab.sh("config", "guest", f"Research.ConnectUrl=steam.{steam_identity(lab.log_text('host'))}")

    debug_started: list[str] = []
    taken_over = False
    native_connect_requested = False
    native_join_observed = False
    try:
        for name in ("host", "guest"):
            ok, text = lab.debug(name, "begin")
            if not checks.check(f"{name} opens a protected debug session", ok, text):
                return
            debug_started.append(name)
            lab.guard_saves(name, allow=NATIVE_PROFILE)
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables damage protection", ok, text):
                return

        if presentation:
            native_presentation_stage(lab, checks, "both-solo")
        ok, text = lab.debug("host", "net-listen", timeout=40)
        if not checks.check("host opens a native Steam listener", ok, text):
            return
        if presentation:
            native_presentation_stage(lab, checks, "listener")
        if trace_join:
            baseline_pause = {name: native_pause_sample(lab, checks, name, "listener")
                              for name in ("host", "guest")}
            baseline_started = (start_native_trace(lab, checks, "listener", suppress_loading=True)
                                if suppress_loading else start_native_trace(lab, checks, "listener"))
            if not baseline_started:
                return
            try:
                time.sleep(10)
            finally:
                baseline_trace = finish_native_trace(lab, checks, "listener")
            join_started = (start_native_trace(lab, checks, "join", suppress_loading=True)
                            if suppress_loading else start_native_trace(lab, checks, "join"))
            if not baseline_trace or not join_started:
                return
        join_trace = True
        guest_trace = True
        guest_trace_started = False
        try:
            if trace_join:
                guest_trace_started = (start_native_trace(
                    lab, checks, "join", name="guest", suppress_loading=True) if suppress_loading
                    else start_native_trace(lab, checks, "join", name="guest"))
                if not guest_trace_started:
                    return
            native_connect_requested = True
            ok, text = lab.debug("guest", "net-connect", timeout=60)
            if not checks.check("guest starts a native connect", ok, text):
                return
            joined = wait_log(lab, "guest", "research: LoadMap intercept done", timeout=90)
            joined_line = next((line for line in (joined or "").splitlines()
                                if "research: LoadMap intercept done" in line), "")
            if not checks.check("guest merges the host's level", joined is not None, joined_line):
                return
            native_join_observed = True
            time.sleep(30 if trace_join else 10)
        finally:
            if trace_join:
                try:
                    if guest_trace_started:
                        guest_trace = finish_native_trace(lab, checks, "join", name="guest")
                finally:
                    join_trace = finish_native_trace(lab, checks, "join")
        if not join_trace or not guest_trace:
            return
        if trace_join:
            for name in ("host", "guest"):
                check_native_loading_ambient_context(lab, checks, name=name)
                check_native_loading_state_samples(lab, checks, name)
                check_native_loading_tick_context(lab, checks, name)
                check_native_loading_tick_timing(lab, checks, name)
                if suppress_loading:
                    summary = native_loading_suppression_counts(lab.log_text(name))
                    calls, suppressed = summary if summary else (0, 0)
                    checks.check(f"{name} suppresses the connected ambient loading request",
                                 calls > 0 and suppressed > 0,
                                 f"calls={calls}, suppressed={suppressed}")
                joined_pause = native_pause_sample(lab, checks, name, "joined")
                label = f"{name} remains unpaused after native join"
                if baseline_pause[name] is None or joined_pause is None:
                    checks.skip(label, "listener or joined pause status is unavailable")
                elif baseline_pause[name]:
                    checks.skip(label, "world was already paused at the listener baseline")
                else:
                    checks.check(label, not joined_pause, f"listener=0 joined={int(joined_pause)}")
        host_probe = native_probe(lab, checks, "host", "after join")
        guest_probe = native_probe(lab, checks, "guest", "after join")
        if host_probe is None or guest_probe is None:
            return
        checks.check("host has one native client connection", native_client_connections(host_probe) == 1,
                     f"{native_client_connections(host_probe)} connections")
        server = native_server_connection(guest_probe)
        if not checks.check("guest has a native server connection", server is not None, server or ""):
            return
        checks.check("guest sees the host's Deacon as a proxy",
                     native_proxies(guest_probe, "BendDefaultPlayerPawn_C") >= 1)
        if presentation:
            native_presentation_stage(lab, checks, "joined", guest=True)
        if trace_join:
            native_presentation_host_input(lab, checks, "joined", key="s")
            return

        ok, text = lab.debug("host", "net-possess", timeout=40)
        if not checks.check("host spawns and possesses the guest's native pawn", ok, text):
            return
        if not checks.check("guest's pawn reaches it as an autonomous proxy",
                            lab_wait(lambda: native_driven_pawn(native_diag(lab, "guest")), 60) is not None):
            return
        guest_mark = len(lab.log_text("guest"))
        ok, text = lab.debug("guest", "net-takeover", timeout=40)
        taken_over = ok
        if not checks.check("guest takes over the joined controller", ok, text):
            return
        time.sleep(3)
        if not protect_native_guest_after_takeover(lab, checks, guest_mark):
            return
        if not all(check_native_save_block(lab, checks, name) for name in ("host", "guest")):
            return
        check_native_walk(lab, checks, "after the takeover")
        if presentation:
            native_presentation_stage(lab, checks, "takeover", guest=True)
        elif combat:
            check_native_combat(lab, checks)
        else:
            check_native_enemy(lab, checks)
            rounds = 0
            for minute in range(NATIVE_HOLD_MINUTES):
                started = time.monotonic()
                if not all(check_native_save_block(lab, checks, name) for name in ("host", "guest")):
                    return
                lab.sh("hold", "guest", "w" if minute % 2 == 0 else "s", "2", check=False)
                host_probe = native_probe(lab, checks, "host", f"minute {minute + 1}")
                guest_probe = native_probe(lab, checks, "guest", f"minute {minute + 1}")
                alive = all((lab.snapshot(n) or {}).get("health", 0) > 0 for n in ("host", "guest"))
                if not (host_probe and guest_probe and alive and native_client_connections(host_probe) == 1
                        and native_server_connection(guest_probe)):
                    break
                rounds += 1
                time.sleep(max(0.0, 60 - (time.monotonic() - started)))
            if not checks.check(f"the native session holds for {NATIVE_HOLD_MINUTES} minutes",
                                rounds == NATIVE_HOLD_MINUTES, f"{rounds} of {NATIVE_HOLD_MINUTES} minutes"):
                return
            check_native_walk(lab, checks, f"after {NATIVE_HOLD_MINUTES} minutes")

        ok, text = native_revert(lab)
        if ok:
            taken_over = False
        if not checks.check("guest hands control back to its own controller", ok, text):
            return
        # Days Gone's GoToMainMenu keeps the world, so the guest must close its net driver itself.
        ok, text = lab.debug("guest", "net-disconnect", timeout=40)
        if not checks.check("guest runs the engine's disconnect", ok, text):
            return
        closed = lab_wait(lambda: (lambda p: native_idle_listener(p) if p is not None else None)(
            native_probe(lab, checks, "host", "after the guest left")), 90)
        if not checks.check("host drops the guest's native connection", closed is not None):
            return
        time.sleep(15)
        settled = lab.wait_for("guest", lambda s: s.get("black") is False
                               and s.get("save", {}).get("loading") is not True,
                               timeout=240, interval=5)
        print(f"INFO guest after disconnect: pawn={(settled or {}).get('pawn')} "
              f"health={(settled or {}).get('health')}", flush=True)
        if not checks.check("guest settles after the disconnect", settled is not None):
            return
        probe = native_probe(lab, checks, "guest", "after disconnect")
        # The detached driver object stays listed until garbage collection; the game world must drop it.
        driver = native_world_driver(probe) if probe is not None else "no probe"
        if not checks.check("guest's game world has no net driver after the disconnect", driver is None, driver or ""):
            return
        native_connect_requested = False
        lab.check_saves(checks, "guest", "guest's own saves unchanged during the native session",
                        allow=NATIVE_PROFILE, retain=True)
        end_native_debug(lab, checks, "guest")
        debug_started.remove("guest")
        if (lab.snapshot("guest") or {}).get("pawn"):
            ok, text = lab.debug("guest", "main-menu")
            checks.check("guest asks to return to its title", ok, text)
        title = lab.wait_for("guest", lambda s: s.get("pawn") is False and s.get("black") is False, timeout=180,
                             interval=5)
        checks.check("guest reaches its title after the native session", title is not None)
        time.sleep(30)
        state = lab.snapshot("host") or {}
        checks.check("host's pawn remains alive 30 seconds after the guest left",
                     state.get("pawn") is True and state.get("health", 0) > 0, str(state.get("health")))
    finally:
        safe = not native_connect_requested and not taken_over
        try:
            if taken_over:
                ok, detail = native_revert(lab)
                checks.check("guest hands control back during cleanup", ok, detail)
                if ok:
                    taken_over = False
            if native_connect_requested:
                safe = not taken_over and disconnect_native_during_cleanup(
                    lab, checks, join_observed=native_join_observed)
                if safe and disconnect_cleanup_probe:
                    summary = lab_wait(lambda: native_remote_cleanup_summary(lab.log_text("host")),
                                       timeout=20, interval=1)
                    checks.check("host reaps the departed controller's ambient generator",
                                 summary is not None and summary[0] > 0 and summary[1] > 0,
                                 f"generators={summary[0]} reaped={summary[1]}" if summary else
                                 "no cleanup summary recorded")
                    guest_state = lab.snapshot("guest") or {}
                    checks.check("guest retains a world after native disconnect",
                                 guest_state.get("world", {}).get("valid") is True
                                 and guest_state.get("black") is False,
                                 f"world.valid={guest_state.get('world', {}).get('valid')} "
                                 f"black={guest_state.get('black')}")
                    if guest_state.get("world", {}).get("valid") is not True or guest_state.get("black") is True:
                        lab.quit_blocked["guest"] = (
                            "guest world is unavailable after native disconnect; retain it without retrying menu cleanup")
                    host_survived = True
                    for _ in range(10):
                        host_state = lab.snapshot("host")
                        if not host_state or host_state.get("pawn") is not True or host_state.get("health", 0) <= 0:
                            host_survived = False
                            break
                        time.sleep(5)
                    checks.check("host remains in gameplay for 50 seconds after disconnect cleanup",
                                 host_survived)
            else:
                safe = not taken_over
        finally:
            if not safe:
                reason = "native disconnect was not verified; retain the running clones rather than quit"
                for name in ("host", "guest"):
                    lab.quit_blocked[name] = reason
        for name in reversed(debug_started):
            try:
                lab.check_saves(checks, name, f"{name}'s saves unchanged during the native session",
                                allow=NATIVE_PROFILE, retain=True)
            finally:
                if safe:
                    end_native_debug(lab, checks, name)
                else:
                    checks.skip(f"{name} debug session restoration",
                                "native session retained; saving protection may expire")


def scenario_native_combat(lab: Lab, checks: Checks) -> None:
    """Test a vulnerable native guest against an ambient-spawned AI; save and visibility evidence is explicit."""
    scenario_native_join(lab, checks, combat=True)


def scenario_native_presentation(lab: Lab, checks: Checks) -> None:
    """Compare screenshots and passive AI state before listening, after joining and after takeover."""
    scenario_native_join(lab, checks, presentation=True)


def scenario_native_loading_trace(lab: Lab, checks: Checks) -> None:
    """Compare host ProcessEvent calls before and during the guest join, then probe reverse input."""
    scenario_native_join(lab, checks, presentation=True, trace_join=True)


def scenario_native_loading_suppress(lab: Lab, checks: Checks) -> None:
    """Test whether suppressing both connected generators' loading-screen requests clears loading."""
    scenario_native_join(lab, checks, presentation=True, trace_join=True, suppress_loading=True)


def scenario_native_disconnect_cleanup(lab: Lab, checks: Checks) -> None:
    """Test whether reaping a departed remote controller's ambient generator prevents the host fault."""
    scenario_native_join(lab, checks, trace_join=True, suppress_loading=True, disconnect_cleanup_probe=True)


def lab_wait(probe: Callable[[], object], timeout: float, interval: float = 5) -> object | None:
    deadline = time.monotonic() + timeout
    while True:
        value = probe()
        if value:
            return value
        if time.monotonic() >= deadline:
            return None
        time.sleep(interval)


def protect_native_guest_after_takeover(lab: Lab, checks: Checks, log_mark: int) -> bool:
    ended = lab_wait(lambda: "debug: session ended; original damage and saving state restored"
                     in lab.log_text("guest")[log_mark:], 20, interval=1)
    if not checks.check("guest's original debug session ended after takeover", ended is not None):
        return False

    def settled() -> bool:
        mark = len(lab.log_text("guest"))
        ok, _ = lab.debug("guest", "status")
        status = lab.log_text("guest")[mark:]
        return ok and re.search(r"debug: status active=0 [^\n]* settled=true(?:\s|$)", status) is not None

    if not checks.check("guest's joined pawn settles before rearming protection",
                        lab_wait(settled, 30, interval=1) is not None):
        return False
    ok, text = lab.debug("guest", "begin")
    if not checks.check("guest starts a debug session for the taken-over pawn", ok, text):
        return False
    return check_native_save_block(lab, checks, "guest")


def disconnect_native_during_cleanup(lab: Lab, checks: Checks, *, join_observed: bool) -> bool:
    probe = native_probe(lab, checks, "guest", "cleanup before disconnect")
    if probe is None:
        return False
    driver = native_world_driver(probe)
    if driver is None and not join_observed:
        checks.check("cleanup: native join can be safely closed", False,
                     "no joined-world driver was observed; the connection may still be pending")
        return False
    if driver is not None:
        if not native_server_connection(probe, driver):
            checks.check("cleanup: guest native driver can be disconnected", False, driver)
            return False
        ok, detail = lab.debug("guest", "net-disconnect", timeout=40)
        if not checks.check("cleanup: guest requests native disconnect", ok, detail):
            return False
    deadline = time.monotonic() + 90
    while True:
        guest = native_probe(lab, checks, "guest", "cleanup disconnect verification")
        host = native_probe(lab, checks, "host", "cleanup disconnect verification")
        if guest is None or host is None:
            return False
        if native_world_driver(guest) is None and native_idle_listener(host):
            checks.check("cleanup: both native connections are closed", True)
            time.sleep(30)
            return True
        if time.monotonic() >= deadline:
            checks.check("cleanup: both native connections are closed", False,
                         "the guest world or host listener still reports a connection")
            return False
        time.sleep(5)


def check_native_save_block(lab: Lab, checks: Checks, name: str) -> bool:
    mark = len(lab.log_text(name))
    ok, detail = lab.debug(name, "status")
    current = lab.log_text(name)[mark:]
    blocked = re.search(r"debug: status active=1 [^\n]* currentPawn=true savingBlocked=true(?:\s|$)", current)
    return checks.check(f"{name} debug session blocks saving for its current pawn", ok and blocked is not None,
                        blocked.group(0) if blocked else detail)


def check_native_walk(lab: Lab, checks: Checks, label: str) -> None:
    host_before, guest_before = native_positions(lab)
    if not checks.check(f"{label}: both games report the guest's native pawn",
                        host_before is not None and guest_before is not None,
                        f"host {host_before}, guest {guest_before}"):
        return
    lab.sh("hold", "guest", "w", "4", check=False)
    time.sleep(2)
    host_after, guest_after = native_positions(lab)
    if not host_after or not guest_after:
        checks.check(f"{label}: guest walks its native pawn", False, f"host {host_after}, guest {guest_after}")
        return
    walked = horizontal_meters(guest_after["at"], guest_before["at"])
    seen = horizontal_meters(host_after["at"], host_before["at"])
    gap = horizontal_meters(host_after["at"], guest_after["at"])
    checks.check(f"{label}: guest walks its native pawn", walked >= 2, f"{walked:.1f} m")
    checks.check(f"{label}: host sees the guest's walk", seen >= 2 and gap <= 3,
                 f"host saw {seen:.1f} m; copies {gap:.1f} m apart")


def check_native_enemy(lab: Lab, checks: Checks) -> None:
    before = native_probe(lab, checks, "guest", "before the enemy")
    if before is None:
        return
    proxies = sum(1 for s in native_swarmers(before) if s["role"] == 1)
    mark = len(lab.log_text("host"))
    ok, text = lab.debug("host", "spawn-single", timeout=40)
    if not checks.check("host spawns an enemy beside both players", ok, text):
        return
    names = re.findall(r"debug: spawned owned pawn=(.+?) controller=", lab.log_text("host")[mark:])
    host_name = names[0] if len(names) == 1 else None
    if host_name:
        checks.check("host identifies its spawned enemy", True, host_name)
    else:
        checks.skip("host identifies its spawned enemy", f"found {len(names)} spawn records")
    time.sleep(8)
    first = native_probe(lab, checks, "guest", "enemy spawned")
    if first is None:
        return
    known = {s["name"] for s in native_swarmers(before)}
    seen = [s for s in native_swarmers(first) if s["role"] == 1]
    checks.check("guest receives a new enemy proxy", len(seen) > proxies, f"{proxies} -> {len(seen)} proxies")
    fresh = [s for s in seen if s["name"] not in known and s["at"]]
    if len(fresh) == 1:
        checks.check("guest identifies one new enemy proxy", True, fresh[0]["name"])
        check_native_appearance(checks, "guest's new enemy proxy has a mesh and animation", fresh[0])
    else:
        checks.skip("guest identifies one new enemy proxy", f"found {len(fresh)} new proxies with positions")
        checks.skip("guest's new enemy proxy has a mesh and animation", "no unique new proxy")
        fresh = []
    checks.check("guest enemy screenshot captured", lab.shot("guest", "native-enemy"))
    checks.skip("guest visibly renders and animates the enemy",
                "mesh fields alone do not prove on-screen visibility; inspect the archived screenshot")
    # The enemy's AI may stand still (run native-join-20261204T043521); the host teleports it 4 m instead.
    ok, text = lab.debug("host", "move-owned-enemy", timeout=40)
    checks.check("host moves its enemy 4 m", ok, text)
    time.sleep(4)
    second = native_probe(lab, checks, "guest", "enemy moved")
    host = native_probe(lab, checks, "host", "enemy moved")
    if second is not None and fresh:
        after = {s["name"]: s for s in native_swarmers(second)}
        moves = [horizontal_meters(after[s["name"]]["at"], s["at"]) for s in fresh
                 if s["name"] in after and after[s["name"]]["at"]]
        checks.check("guest's new enemy proxy moves", any(m >= 3 for m in moves),
                     ", ".join(f"{m:.1f} m" for m in moves) or "no position")
        authority = next((s for s in native_swarmers(host or "")
                          if s["name"] == host_name and s["role"] == 3 and s["at"]), None)
        if authority and fresh[0]["name"] in after and after[fresh[0]["name"]]["at"]:
            gap = horizontal_meters(after[fresh[0]["name"]]["at"], authority["at"])
            checks.check("guest's enemy proxy stays with the host's spawned enemy", gap <= 2, f"{gap:.1f} m apart")
        else:
            checks.skip("guest's enemy proxy stays with the host's spawned enemy", "identified positions unavailable")
    ok, text = lab.debug("host", "kill-owned-enemy", timeout=40)
    if not checks.check("host kills its enemy", ok, text):
        return
    time.sleep(5)
    dead = native_probe(lab, checks, "guest", "enemy killed")
    if dead is not None:
        names = {s["name"] for s in fresh}
        matches = [s for s in native_swarmers(dead) if s["name"] in names]
        corpses = [s for s in matches if s["alive"] is False and s["tearOff"] is True]
        if not corpses and any(s["alive"] is None or s["tearOff"] is None for s in matches):
            checks.skip("guest receives the new enemy's death state", "the proxy's death state is unreadable")
        else:
            checks.check("guest receives the new enemy's death state", bool(corpses), str(corpses[:2]))


def active_native_swarmers(probe: str) -> list[dict]:
    return [s for s in native_swarmers(probe) if s["role"] == 3 and s["alive"] is True
            and s["hidden"] is False and s["at"]
            and s["controller"] not in ("null", "?", "<stale>")]


def capture_native_screens(lab: Lab, checks: Checks, label: str, context: str, names: tuple[str, ...]) -> None:
    for name in names:
        captured = lab.shot(name, label)
        checks.check(f"{context}: {name} screenshot captured", captured)
        if not captured:
            checks.skip(f"{context}: {name} visibly shows gameplay", "screenshot unavailable")
            continue
        try:
            text = screenshot_text(lab.out / f"{name}-{label}.png")
        except RuntimeError as error:
            checks.skip(f"{context}: {name} visibly shows gameplay", f"screenshot could not be read: {error}")
            continue
        if has_loading_tip(text):
            checks.check(f"{context}: {name} visibly shows gameplay", False, "screenshot shows a loading tip")
        else:
            checks.skip(f"{context}: {name} visibly shows gameplay",
                        "no loading tip recognized; inspect the screenshot for gameplay")


def native_presentation_diagnostics(lab: Lab, checks: Checks, stage: str, names: tuple[str, ...]) -> None:
    for name in names:
        focus = lab.sh("focus", name, check=False)
        window = re.search(r"GAMESCOPE_FOCUSED_WINDOW(?:\([^)]+\))?\s*=\s*(0x[0-9a-fA-F]+|\d+)", focus.stdout)
        app = re.search(r"GAMESCOPE_FOCUSED_APP(?:\([^)]+\))?\s*=\s*(\d+)", focus.stdout)
        input_window = re.search(r"^X_INPUT_FOCUS=(0x[0-9a-fA-F]+|\d+)$", focus.stdout, re.MULTILINE)
        focus_error = (focus.stderr or focus.stdout).strip()[-200:] or "focus command failed"
        if focus.returncode == 0 and (window or app):
            detail = f"window={window.group(1)}" if window else f"app={app.group(1)}"
            checks.check(f"presentation {stage}: {name} compositor focus recorded", True, detail)
        else:
            checks.skip(f"presentation {stage}: {name} compositor focus recorded",
                        focus_error if focus.returncode else "Gamescope focus properties unavailable")
        if focus.returncode == 0 and input_window:
            checks.check(f"presentation {stage}: {name} X input focus recorded", True,
                         f"window={input_window.group(1)}")
        else:
            checks.skip(f"presentation {stage}: {name} X input focus recorded",
                        focus_error if focus.returncode else "X input focus unavailable")

        mark = len(lab.log_text(name))
        ok, detail = lab.debug(name, "ui-probe", timeout=120)
        ui = lab.log_text(name)[mark:]
        if ok and "ui-probe: images listed=" in ui:
            (lab.out / f"{name}-ui-presentation-{stage}.txt").write_text(ui, encoding="utf-8")
            checks.check(f"presentation {stage}: {name} UI probe recorded", True)
        else:
            reason = "probe returned without a completion marker" if ok else detail or "UI probe unavailable"
            checks.skip(f"presentation {stage}: {name} UI probe recorded", reason)


def native_presentation_host_input(lab: Lab, checks: Checks, stage: str, *, key: str = "w") -> None:
    if not check_native_save_block(lab, checks, "host"):
        return

    label = f"presentation {stage}: host moves under {key.upper()} input"

    def local_pawn() -> dict | None:
        local = [pawn for pawn in native_diag(lab, "host") if pawn["role"] == 3 and pawn["local"] is True]
        return local[0] if len(local) == 1 else None

    before = local_pawn()
    if before is None:
        checks.skip(label, "host's local pawn was not identified")
        return
    result = lab.sh("hold", "host", key, "4", check=False)
    if not checks.check(f"presentation {stage}: host {key.upper()} input sent", result.returncode == 0,
                        (result.stderr or result.stdout).strip()[-200:]):
        return
    time.sleep(2)
    after = local_pawn()
    if after is None or after["name"] != before["name"]:
        checks.skip(label, "the same local pawn was not identified")
    else:
        moved = horizontal_meters(before["at"], after["at"])
        if moved >= 2:
            checks.check(label, True, f"{moved:.1f} m")
        else:
            checks.skip(label, f"{moved:.1f} m; an obstacle or input focus may prevent movement")
    capture_native_screens(lab, checks, f"native-presentation-{stage}-after-input",
                           f"presentation {stage} after input", ("host",))


def native_presentation_stage(lab: Lab, checks: Checks, stage: str, *, guest: bool = False) -> None:
    names = ("host", "guest") if guest else ("host",)
    for sample in (1, 2):
        if sample == 2:
            time.sleep(5)
        capture_native_screens(lab, checks, f"native-presentation-{stage}-{sample}",
                               f"presentation {stage} {sample}", names)
    state = lab.snapshot("host") or {}
    checks.check(f"presentation {stage}: host has a live in-world pawn",
                 state.get("pawn") is True and state.get("health", 0) > 0,
                 f"black={state.get('black')} loading={state.get('save', {}).get('loading')}")
    probe = native_probe(lab, checks, "host", f"presentation {stage}")
    if probe is not None:
        print(f"INFO presentation {stage}: {len(active_native_swarmers(probe))} active of "
              f"{len(native_swarmers(probe))} parsed swarmers", flush=True)
    if stage in ("listener", "joined", "takeover"):
        native_presentation_diagnostics(lab, checks, stage, names)
    if stage in ("listener", "takeover"):
        native_presentation_host_input(lab, checks, stage)


def capture_native_combat_screenshots(lab: Lab, checks: Checks) -> None:
    capture_native_screens(lab, checks, "native-combat", "combat", ("host", "guest"))
    checks.skip("combat: the guest visibly renders and animates the enemy",
                "mesh fields alone do not prove on-screen visibility; inspect the archived screenshots")


def check_native_combat(lab: Lab, checks: Checks) -> None:
    """Observe a requested ambient AI, its target and an attributed hit, without substituting debug damage."""
    host_pawns, guest_pawns = native_diag(lab, "host"), native_diag(lab, "guest")
    remote, driven = native_remote_pawn(host_pawns), native_driven_pawn(guest_pawns)
    if not checks.check("combat: both games identify the guest's pawn",
                        remote is not None and driven is not None, f"host {remote}, guest {driven}"):
        return
    if not checks.check("combat: the host's guest pawn is damageable",
                        remote["damageable"] is True, f"damageable={remote['damageable']}"):
        return
    if remote["health"] is None or driven["health"] is None:
        checks.skip("combat: guest health is readable on both games", f"host {remote}, guest {driven}")
        return
    checks.check("combat: guest health initially matches the host",
                 abs(remote["health"] - driven["health"]) <= 1,
                 f"host {remote['health']}, guest {driven['health']}")
    if not all(check_native_save_block(lab, checks, name) for name in ("host", "guest")):
        return

    before = native_probe(lab, checks, "host", "combat before ambient spawn")
    if before is None:
        return
    known = {s["name"] for s in active_native_swarmers(before)}
    mark = len(lab.log_text("host"))
    ok, text = lab.debug("host", "spawn-horde", "arcade SwarmerPawn 10", timeout=40)
    request = next((line for line in reversed(lab.log_text("host")[mark:].splitlines())
                    if "research: spawn-horde:" in line), "")
    if not checks.check("combat: ambient generator accepts the spawn request",
                        ok and spawn_horde_accepted(request, 10), request or text):
        return

    local = next((p for p in host_pawns if p["role"] == 3 and p["local"] is True), None)
    spawned: dict[str, dict] = {}
    targeted: dict | None = None
    target_known = False
    hits: list[dict] = []
    host_probe = ""
    retreated = False
    deadline, sample = time.monotonic() + 75, 0
    while time.monotonic() < deadline:
        sample += 1
        host_probe = native_probe(lab, checks, "host", f"combat sample {sample}")
        if host_probe is None:
            break
        current = [s for s in active_native_swarmers(host_probe) if s["name"] not in known]
        spawned.update({s["name"]: s for s in current})
        target_known = target_known or any(s["target"] not in (None, "?", "<stale>") for s in current)
        targeted = next((s for s in current if s["target"] == remote["name"]), targeted)
        hits = native_combat_damage(lab.log_text("host")[mark:], remote["name"], list(spawned.values()))
        if hits:
            break
        if current and not retreated:
            retreated = True
            if local:
                dx, dy = local["at"][0] - remote["at"][0], local["at"][1] - remote["at"][1]
                distance = math.hypot(dx, dy)
                if distance >= 100:
                    ok, detail = walk(lab, "host", round(30 * dx / distance), round(30 * dy / distance))
                    checks.check("combat: host moves away from the guest", ok, detail)
                else:
                    checks.skip("combat: host moves away from the guest", "players' starting positions overlap")
            else:
                checks.skip("combat: host moves away from the guest", "host's local pawn was not identified")
        time.sleep(3)

    if not spawned:
        checks.skip("combat: a new AI is active after the ambient spawn request", "no new active AI was observed")
        for name in ("a newly active AI targets the guest", "a newly active AI damages the guest pawn",
                     "damage changes authoritative and guest health", "the nearby proxy candidate has a mesh and animation"):
            checks.skip(f"combat: {name}", "no new active AI was identified")
        capture_native_combat_screenshots(lab, checks)
        return
    checks.check("combat: a new AI is active after the ambient spawn request", True,
                 ", ".join(f"{s['name']} controller={s['controller']}" for s in spawned.values()))
    if targeted:
        checks.check("combat: a newly active AI targets the guest", True, targeted["name"])
    elif target_known:
        checks.check("combat: a newly active AI targets the guest", False, "no guest target observed during the sample")
    else:
        checks.skip("combat: a newly active AI targets the guest", "AI targets could not be read")

    if hits:
        hit = hits[0]
        checks.check("combat: a newly active AI damages the guest pawn", True, str(hit))
        time.sleep(3)
        host_after, guest_after = native_positions(lab)
        if not host_after or not guest_after or host_after["health"] is None or guest_after["health"] is None:
            checks.skip("combat: damage changes authoritative and guest health", "post-hit health is unavailable")
        else:
            same = host_after["name"] == remote["name"] and guest_after["name"] == driven["name"]
            changed = host_after["health"] < remote["health"] and guest_after["health"] < driven["health"]
            checks.check("combat: damage changes authoritative and guest health",
                         same and changed and abs(host_after["health"] - guest_after["health"]) <= 1,
                         f"host {remote['health']} -> {host_after['health']}; "
                         f"guest {driven['health']} -> {guest_after['health']}")
        enemy_name = hit["enemy"]
    else:
        checks.skip("combat: a newly active AI damages the guest pawn", "no attributable positive damage event observed")
        checks.skip("combat: damage changes authoritative and guest health", "no attributable hit")
        enemy_name = targeted["name"] if targeted else next(iter(spawned))

    latest = native_probe(lab, checks, "host", "combat appearance host")
    guest_probe = native_probe(lab, checks, "guest", "combat appearance guest")
    if latest is not None and guest_probe is not None:
        host_swarmers, guest_swarmers = native_swarmers(latest), native_swarmers(guest_probe)
        enemy = next((s for s in host_swarmers if s["name"] == enemy_name), None)
        proxy = native_unique_enemy_proxy(enemy, host_swarmers, guest_swarmers) if enemy else None
        if proxy:
            check_native_appearance(checks, "combat: the nearby proxy candidate has a mesh and animation", proxy)
        else:
            checks.skip("combat: the nearby proxy candidate has a mesh and animation",
                        "no unambiguous nearby host/proxy pair")
    capture_native_combat_screenshots(lab, checks)


def check_warning_screenshot(lab: Lab, checks: Checks, label: str, description: str,
                             reason: str = "SANDBOX FAILED", headline: str = "JOIN BLOCKED", *,
                             name: str = "guest") -> bool:
    detail = "screenshot capture failed"
    for attempt in range(5):
        if lab.shot(name, label):
            try:
                text = screenshot_text(lab.out / f"{name}-{label}.png")
            except RuntimeError as error:
                checks.skip(description, str(error))
                return False
            detail = f"expected {headline} and {reason}"
            if has_join_warning(text, reason, headline):
                return checks.check(description, True, detail)
        if attempt < 4:
            time.sleep(2)
    return checks.check(description, False, detail)


def scenario_saveguard(lab: Lab, checks: Checks) -> None:
    """A forced sandbox failure blocks the join and shows a persistent title warning."""
    if not start_host(lab, checks):
        return
    if not start_guest_from_title(lab, checks, fail_guard=True):
        return
    blocked = wait_log(lab, "guest", "save guard: sandbox unavailable; leaving the session", timeout=300)
    if not checks.check("unprotected guest join is blocked", blocked is not None):
        return
    deadline = time.monotonic() + 180
    title = None
    while time.monotonic() < deadline:
        title = lab.snapshot("guest")
        if title and (title.get("titleMenu") or title.get("pawn")):
            break
        time.sleep(5)
    if not checks.check("guest reaches the title without entering gameplay",
                        bool(title and title.get("titleMenu") is True and title.get("pawn") is False)):
        lab.shot("guest", "sandbox-title-failed")
        return
    warning = lab.wait_for("guest", lambda s: s.get("titleWarningActive") is True
                           and s.get("titleWarningWidget") is True, timeout=30, interval=2)
    if not checks.check("the save failure warning widget is visible", warning is not None):
        return
    time.sleep(12)
    state = lab.snapshot("guest") or {}
    save = state.get("save", {})
    checks.check("the warning widget remains visible without a retry",
                 state.get("titleWarningActive") is True and state.get("titleWarningWidget") is True)
    check_warning_screenshot(lab, checks, "sandbox-warning", "the persistent warning text is visible")
    checks.check("no shared session or host save was adopted",
                 state.get("kind") == "none" and state.get("connected") is False
                 and save.get("guard") is False and save.get("adopted") is False
                 and save.get("pinned") is False,
                 f"kind {state.get('kind')} save {save}")
    checks.check("the guest never requested the host's save",
                 "save transfer: requesting the host's save" not in lab.log_text("guest"))
    if not lab.check_saves(checks, "guest", "guest's own saves unchanged after the blocked join"):
        return
    if not open_title_coop(lab, checks, "guest"):
        return
    warning = lab.wait_for("guest", lambda s: s.get("titleWarningActive") is True
                           and s.get("titleWarningWidget") is True, timeout=20, interval=2)
    checks.check("the warning remains visible inside the CO-OP menu", warning is not None)
    check_warning_screenshot(lab, checks, "sandbox-warning-coop", "the CO-OP menu shows the warning text")
    lab.sh("hold", "guest", "Escape", "0.6")
    closed = wait_log(lab, "guest", "native ui: CO-OP menu closed", timeout=20)
    if not checks.check("guest closes the title CO-OP menu", closed is not None):
        return
    entered = lab.sh("enter", "guest", "600", check=False)
    if checks.check("guest can continue its own save", entered.returncode == 0, command_output(entered)):
        state = lab.snapshot("guest") or {}
        checks.check("the warning clears in solo gameplay",
                     state.get("pawn") is True and state.get("titleWarningActive") is False
                     and state.get("titleWarningWidget") is False
                     and state.get("connected") is False and state.get("save", {}).get("guard") is False)


def queue_host_state(sock: socket.socket, session: int, share_save: bool, *,
                     strikes: int = 0, timeout: float = 30) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        sock.settimeout(max(0.01, deadline - time.monotonic()))
        try:
            data, address = sock.recvfrom(1500)
        except socket.timeout:
            return False
        guest = fake_peer.decode(data)
        if (address != ("127.0.0.1", HOST_PORT + 1) or not guest or not guest["session"]
                or not guest["flags"] & fake_peer.HAS_PAWN or guest["extra"] & fake_peer.LEAVING):
            continue
        flags = fake_peer.HAS_PAWN | fake_peer.ALIVE | (fake_peer.HOST_SAVE if share_save else 0)
        state = fake_peer.encode(1, 0, guest["pos"], 0, 0, (0, 0, 0),
                                 "GuardBlocked" if share_save else "GuardControl", flags=flags,
                                 session=session, target_session=guest["session"], consent=1)
        sock.sendto(state, address)
        strike = fake_peer.encode_partner_strike(session, 1, 10.0)
        for _ in range(strikes):
            sock.sendto(strike, address)
        return True
    return False


def partner_strike_reduced_health(log: str) -> bool:
    hits = re.findall(r"enemies: partner enemy hit you for [\d.]+: health "
                      r"(-?\d+(?:\.\d+)?) -> (-?\d+(?:\.\d+)?)", log)
    return any(float(before) > float(after) for before, after in hits)


def scenario_guard_burst(lab: Lab, checks: Checks) -> None:
    """A first host state and an enemy strike arrive together while the save guard fails."""
    lab.create("guest", Transport="udp", PeerHost="", Port=str(HOST_PORT + 1), PeerPort=str(HOST_PORT),
               PlayerName="Guest", DebugFailSaveGuard="1")
    lab.sh("start", "guest", "--steam-home", str(SECOND_STEAM))
    entered = lab.sh("enter", "guest", "600", check=False)
    if not checks.check("guest starts its own save", entered.returncode == 0, command_output(entered)):
        return
    lab.settle_saves("guest")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as peer:
        peer.bind(("127.0.0.1", HOST_PORT))
        mark = len(lab.log_text("guest"))
        ok, detail = lab.debug("guest", "join-lan", lan_host(lab, "guest"))
        if not checks.check("guest joins the separate-save control", ok, detail):
            return
        if not checks.check("control sends a state and strike together",
                            queue_host_state(peer, 61001, False, strikes=24)):
            return
        hit = wait_log(lab, "guest", "enemies: partner enemy hit you", timeout=30)
        if not checks.check("control applies the valid enemy strike",
                            bool(hit and partner_strike_reduced_health(hit[mark:]))):
            return
        ok, detail = lab.debug("guest", "leave-session")
        if not checks.check("guest leaves the separate-save control", ok, detail):
            return
        alone = lab.wait_for("guest", lambda s: s.get("kind") == "none" and s.get("connected") is False,
                             timeout=30, interval=2)
        if not checks.check("guest is alone before the guarded attempt", alone is not None):
            return
        peer.setblocking(False)
        while True:
            try:
                peer.recvfrom(1500)
            except BlockingIOError:
                break
        lab.settle_saves("guest")
        lab.guard_saves("guest")
        mark = len(lab.log_text("guest"))
        ok, detail = lab.debug("guest", "join-lan", lan_host(lab, "guest"))
        if not checks.check("guest attempts to join the shared-save host", ok, detail):
            return
        if not checks.check("shared-save host sends a state and strike together",
                            queue_host_state(peer, 61002, True, strikes=24)):
            return
        blocked = wait_log(lab, "guest", "save guard: sandbox unavailable; leaving the session", timeout=30)
        tail = blocked[mark:] if blocked else ""
        if not checks.check("shared-save state reaches the guest and the unprotected join is blocked",
                            "save guard: sandbox unavailable" in tail):
            return
        time.sleep(2)
        tail = lab.log_text("guest")[mark:]
        checks.check("the blocked join does not apply the queued enemy strike",
                     "enemies: partner enemy hit you" not in tail)
        state = lab.snapshot("guest") or {}
        checks.check("guest remains in its own game outside the blocked session",
                     state.get("pawn") is True and state.get("kind") == "none"
                     and state.get("connected") is False and state.get("save", {}).get("guard") is False)
        lab.check_saves(checks, "guest", "guest's own saves unchanged by the blocked burst")


@contextmanager
def deny_cleanup(directory: Path):
    directory.mkdir(exist_ok=True)
    if directory.is_symlink() or not directory.is_dir():
        raise RuntimeError("cleanup probe is not a regular directory")
    sentinel = directory / "guard-cleanup-probe.tmp"
    with sentinel.open("xb") as stream:
        stream.write(b"isolated lab cleanup probe")
    mode = directory.stat().st_mode & 0o7777
    try:
        directory.chmod(mode & ~0o222)
        try:
            sentinel.unlink()
        except PermissionError:
            yield sentinel
        else:
            yield None
    finally:
        directory.chmod(mode)


def scenario_guard_filesystem(lab: Lab, checks: Checks) -> None:
    """A real sandbox cleanup failure must block a shared-save join."""
    lab.create("guest", Transport="menu", PeerHost="", Port=str(HOST_PORT + 1), PeerPort=str(HOST_PORT),
               PlayerName="Guest")
    sandbox = lab.win64("guest") / "TheysGone-guest-saves"
    with deny_cleanup(sandbox) as sentinel:
        if sentinel is None:
            checks.skip("sandbox cleanup failure can be induced",
                        "the lab user can still delete files in the read-only sandbox")
            return
        lab.sh("start", "guest", "--steam-home", str(SECOND_STEAM))
        entered = lab.sh("enter", "guest", "600", check=False)
        if not checks.check("guest starts its own save", entered.returncode == 0, command_output(entered)):
            return
        lab.settle_saves("guest")
        lab.guard_saves("guest")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as peer:
            peer.bind(("127.0.0.1", HOST_PORT))
            mark = len(lab.log_text("guest"))
            ok, detail = lab.debug("guest", "join-lan", lan_host(lab, "guest"))
            if not checks.check("guest attempts to join the shared-save host", ok, detail):
                return
            if not checks.check("shared-save host sends its state", queue_host_state(peer, 61003, True)):
                return
            blocked = wait_log(lab, "guest", "save guard: sandbox unavailable; leaving the session", timeout=30)
            tail = (blocked or lab.log_text("guest"))[mark:]
            checks.check("the test file resisted sandbox cleanup", sentinel.is_file())
            if not checks.check("sandbox cleanup failure blocks the join",
                                "save guard: cannot prepare sandbox" in tail
                                and "save guard: sandbox unavailable" in tail,
                                "sandbox activated despite failed cleanup" if
                                "guest save sandbox active" in tail else ""):
                return
            state = lab.snapshot("guest") or {}
            checks.check("guest remains unguarded in its own game",
                         state.get("pawn") is True and state.get("kind") == "none"
                         and state.get("connected") is False and state.get("save", {}).get("guard") is False)
            checks.check("the guest never requested the host's save",
                         "save transfer: requesting the host's save" not in tail)
            lab.check_saves(checks, "guest", "guest's own saves unchanged after the cleanup failure")


def check_failed_adoption(lab: Lab, checks: Checks, *, hotjoin: bool, guest: str = "guest",
                          host: str | None = "host", original: tuple[int, int, int, int] | None = None) -> None:
    active = wait_log(lab, guest, "save guard: guest save sandbox active", timeout=120, interval=0.1)
    if not checks.check("guest enables the sandbox before adopting", active is not None):
        return
    if "save transfer: host save installed" in active:
        checks.skip("host save cleanup failure can be induced", "the host save was already installed")
        return
    sandbox = lab.win64(guest) / "TheysGone-guest-saves"
    if not checks.check("guest sandbox exists", sandbox.is_dir() and not sandbox.is_symlink()):
        return
    with deny_cleanup(sandbox / "guard-cleanup-probe") as sentinel:
        if sentinel is None:
            checks.skip("host save cleanup failure can be induced",
                        "the lab user can still delete files in the read-only sandbox")
            return
        deadline = time.monotonic() + 300
        while time.monotonic() < deadline:
            log = lab.log_text(guest)
            if "save transfer: cannot install the host save" in log or "save transfer: host save installed" in log:
                break
            time.sleep(0.1)
        checks.check("the test file resisted host save cleanup", sentinel.is_file())
        failed = "save transfer: cannot install the host save" in log
        installed = "save transfer: host save installed" in log
        if not checks.check("host save cleanup failure is reported without installing the bundle",
                            failed and not installed and "save guard: FAILED to adopt" in log
                            and "recovery sandbox active; own saves readable, writes protected" in log,
                            "host save reported installed despite failed cleanup" if installed else ""):
            return
        if hotjoin:
            guarded = lab.wait_for(guest, lambda s: s.get("kind") == "none"
                                   and s.get("connected") is False and s.get("pawn") is True
                                   and s.get("save", {}).get("guard") is True
                                   and s.get("save", {}).get("adopted") is False
                                   and s.get("save", {}).get("pinned") is False, timeout=8, interval=0.2)
            checks.check("guest disconnects but keeps the sandbox while returning to title", guarded is not None)
            if guarded is not None:
                check_warning_screenshot(lab, checks, "hotjoin-adoption-warning",
                                         "the in-game host-save failure notice is visible",
                                         "HOST SAVE FAILED", "SESSION HAS ENDED", name=guest)
        else:
            title = lab.wait_for(guest, lambda s: s.get("kind") == "none"
                                 and s.get("connected") is False and s.get("pawn") is False
                                 and s.get("save", {}).get("guard") is False
                                 and s.get("save", {}).get("adopted") is False
                                 and s.get("save", {}).get("pinned") is False
                                 and s.get("titleWarningActive") is True
                                 and s.get("titleWarningWidget") is True, timeout=60, interval=1)
            if not checks.check("guest cancels the join and enables the host-save warning widget", title is not None):
                return
            visible = check_warning_screenshot(lab, checks, "adoption-warning",
                                               "the host-save warning text is visible", "HOST SAVE FAILED", name=guest)
            time.sleep(10)
            still = lab.snapshot(guest) or {}
            checks.check("the host-save warning widget remains visible without a retry",
                         still.get("titleWarningActive") is True and still.get("titleWarningWidget") is True)
            remains_visible = check_warning_screenshot(lab, checks, "adoption-warning-later",
                                                       "the host-save warning text remains visible",
                                                       "HOST SAVE FAILED", name=guest)
            if not visible or not remains_visible:
                ok, detail = lab.debug(guest, "ui-probe")
                checks.check("warning visibility diagnostics captured", ok, detail)
                lab.sh("hold", guest, "Down", "0.6")
                check_warning_screenshot(lab, checks, "adoption-warning-after-input",
                                         "the warning is visible after navigation", "HOST SAVE FAILED", name=guest)
        changes = lab.observe_saves(guest, "during failed host save adoption", lab.guarded[guest])
        checks.check("guest's own saves unchanged by the failed adoption", not changes, ", ".join(changes[:5]))
        if hotjoin:
            returned = lab.wait_for(guest, lambda s: s.get("kind") == "none"
                                    and s.get("connected") is False and s.get("pawn") is False,
                                    timeout=180, interval=3)
            if not checks.check("guest leaves gameplay after the failed hot-join",
                                returned is not None):
                return
            title, detail = lab.reveal_title(guest, timeout=120, allow_splash_menu=True)
            if not checks.check("guest safely returns to its title menu after the failed hot-join",
                                title is not None, detail):
                return
            checks.check("guest releases the sandbox at the title after the failed hot-join",
                         title.get("save", {}).get("guard") is False)
        if host is not None:
            departed = lab.wait_for(host, lambda s: s.get("connected") is False, timeout=30, interval=1)
            checks.check("host sees the guest leave after the failed transfer", departed is not None)
        if lab.check_saves(checks, guest, "guest's own saves remain unchanged before solo play"):
            entered = lab.sh("enter", guest, "600", check=False)
            if checks.check("guest can continue its own save after the failure", entered.returncode == 0,
                            command_output(entered)):
                own = lab.wait_for(guest, solo_gameplay, timeout=120, interval=3)
                if checks.check("guest continues alone without the sandbox", own is not None) and original is not None:
                    check_recovered_story(lab, checks, guest, original)


def scenario_guard_adopt_filesystem(lab: Lab, checks: Checks) -> None:
    """A title-screen join must fail safely when host-save adoption cannot clean the sandbox."""
    if start_host(lab, checks) and start_guest_from_title(lab, checks):
        check_failed_adoption(lab, checks, hotjoin=False)


def scenario_guard_adopt_hotjoin(lab: Lab, checks: Checks) -> None:
    """An in-game join must return safely to the guest's own save after adoption fails."""
    if not start_host(lab, checks):
        return
    lab.create("guest", Transport="menu", PeerHost="", Port=str(HOST_PORT + 1), PeerPort=str(HOST_PORT),
               PlayerName="Guest")
    lab.sh("start", "guest", "--steam-home", str(SECOND_STEAM))
    entered = lab.sh("enter", "guest", "600", check=False)
    if not checks.check("guest starts its own save before hot-joining", entered.returncode == 0,
                        command_output(entered)):
        return
    lab.settle_saves("guest")
    initial = lab.wait_for("guest", lambda s: solo_gameplay(s) and story_identity(s) is not None, timeout=60)
    original = story_identity(initial or {})
    if not checks.check("guest's original solo story is readable", original is not None):
        return
    lab.guard_saves("guest")
    ok, detail = lab.debug("guest", "join-lan", lan_host(lab, "guest"))
    if checks.check("guest attempts to hot-join the shared-save host", ok, detail):
        check_failed_adoption(lab, checks, hotjoin=True, original=original)


def check_successful_solo_adoption(lab: Lab, checks: Checks, guest: str,
                                   original: tuple[int, int, int, int], *, later_story: bool = False) -> None:
    joined = lab.wait_for(guest, lambda s: settled_guest(s) and s.get("guest") is True
                          and s.get("black") is False, timeout=420, interval=6)
    if not checks.check("guest loads the fake host's save with the sandbox active", joined is not None):
        return
    if later_story:
        def loaded_later_story(state: dict) -> bool:
            identity = story_identity(state)
            return (settled_guest(state) and state.get("guest") is True and state.get("black") is False
                    and identity is not None and identity[0] != original[0] and identity[1] > original[1])

        later = lab.wait_for(guest, loaded_later_story, timeout=90, interval=3)
        if not checks.check("guest loads the fake host's later story", later is not None,
                            f"before {original}, joined {story_identity(later or joined)}"):
            return
    changes = lab.observe_saves(guest, "during successful fake-host adoption", lab.guarded[guest])
    if not checks.check("guest's own saves unchanged during the shared session", not changes, ", ".join(changes[:5])):
        return
    ok, detail = lab.debug(guest, "leave-session")
    if not checks.check("guest leaves the fake-host session", ok, detail):
        return
    returned = lab.wait_for(guest, lambda s: s.get("kind") == "none" and s.get("connected") is False
                            and s.get("pawn") is False, timeout=180, interval=3)
    if not checks.check("guest leaves gameplay after the fake-host session", returned is not None):
        return
    title, detail = lab.reveal_title(guest, timeout=120, allow_splash_menu=True)
    if not checks.check("guest returns to its title menu and releases the sandbox", title is not None, detail):
        return
    if not lab.check_saves(checks, guest, "guest's own saves remain unchanged before solo play"):
        return
    entered = lab.sh("enter", guest, "600", check=False)
    if not checks.check("guest can continue its own save after leaving", entered.returncode == 0,
                        command_output(entered)):
        return
    check_recovered_story(lab, checks, guest, original)


def run_guard_solo(lab: Lab, checks: Checks, *, fail_adoption: bool, later_story: bool = False) -> None:
    if later_story and not LATE_SAVE.is_file():
        checks.skip("fake host serves a later save", f"no save at {LATE_SAVE}")
        return
    guest, host_port, guest_port = f"recovery-{uuid4().hex[:12]}", 27851, 27852
    lab.create(guest, Transport="menu", PeerHost="", Port=str(guest_port), PeerPort=str(host_port),
               PlayerName="Recovery")
    lab.sh("start", guest)
    entered = lab.sh("enter", guest, "600", check=False)
    if not checks.check("guest starts its own save before hot-joining", entered.returncode == 0,
                        command_output(entered)):
        return
    lab.settle_saves(guest)
    initial = lab.wait_for(guest, lambda s: solo_gameplay(s) and story_identity(s) is not None, timeout=60)
    original = story_identity(initial or {})
    if original is None:
        checks.check("guest's original solo story is readable", False)
        return
    checks.check("guest's original solo story is readable", True)
    lab.guard_saves(guest)
    folders = [folder for folder in lab.saves(guest).glob("*/SaveGames") if (folder / "profile.sav").is_file()]
    if not checks.check("a disposable save folder is available for the fake host", bool(folders)):
        return
    folder = max(folders, key=lambda path: (path / "profile.sav").stat().st_mtime_ns)
    if later_story:
        host_folder = lab.win64(guest) / "TheysGone-lab-host-saves"
        host_folder.mkdir()
        shutil.copyfile(folder / "profile.sav", host_folder / "profile.sav")
        shutil.copyfile(LATE_SAVE, host_folder / "slot01.sav")
        folder = host_folder
    peer_log = lab.out / "fake-host.log"
    with peer_log.open("w", encoding="utf-8") as output:
        peer = subprocess.Popen([sys.executable, "-u", str(HERE.parent / "fake_peer.py"),
                                 "--game", f"127.0.0.1:{guest_port}", "--port", str(host_port),
                                 "--speed", "0", "--duration", "900", "--serve-save", str(folder)],
                                stdout=output, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline and peer.poll() is None:
                if "byte save bundle" in peer_log.read_text(encoding="utf-8", errors="replace"):
                    break
                time.sleep(0.2)
            ready = peer.poll() is None and "byte save bundle" in peer_log.read_text(encoding="utf-8", errors="replace")
            if not checks.check("fake host is running and serving the disposable save", ready):
                return
            ok, detail = lab.debug(guest, "join-lan", lan_host(lab, guest, host_port))
            if checks.check("guest attempts to hot-join the fake host", ok, detail):
                if fail_adoption:
                    check_failed_adoption(lab, checks, hotjoin=True, guest=guest, host=None, original=original)
                else:
                    check_successful_solo_adoption(lab, checks, guest, original, later_story=later_story)
            checks.check("fake host remained available during the probe", peer.poll() is None)
        finally:
            if peer.poll() is None:
                stopped = subprocess.run(["kill", "-TERM", str(peer.pid)], capture_output=True, text=True, timeout=10)
                if stopped.returncode and peer.poll() is None:
                    checks.check("fake host stops", False, stopped.stderr.strip())
                else:
                    peer.wait(timeout=30)


def scenario_guard_adopt_solo(lab: Lab, checks: Checks) -> None:
    """A single disposable game hot-joins a fake save host and tests failed-adoption recovery."""
    run_guard_solo(lab, checks, fail_adoption=True)


def scenario_guard_join_solo(lab: Lab, checks: Checks) -> None:
    """A single disposable game joins a fake save host, leaves and recovers its own save."""
    run_guard_solo(lab, checks, fail_adoption=False)


def scenario_guard_join_divergent(lab: Lab, checks: Checks) -> None:
    """A disposable game joins a fake host's later save, then recovers its own story."""
    run_guard_solo(lab, checks, fail_adoption=False, later_story=True)


def leave_to_own_save(lab: Lab, checks: Checks, guest: str = "guest") -> dict:
    """The guest leaves; a guest on the host's save returns to the title, then continues its own save."""
    ok, text = lab.debug(guest, "leave-session")
    checks.check("guest leaves through the session menu action", ok, text)
    gone = lab.wait_for("host", lambda s: s.get("connected") is False, timeout=15, interval=2)
    checks.check("host sees the goodbye within 15 s", gone is not None)
    checks.check("host keeps playing after the guest leaves", bool(gone and gone.get("health", 0) > 0))
    time.sleep(3)
    host = lab.snapshot("host")
    checks.check("host removes the departed guest's avatar",
                 bool(host and host.get("avatar", {}).get("live") is False))
    return return_to_own_save(lab, checks, guest)


def return_to_own_save(lab: Lab, checks: Checks, guest: str = "guest", why: str = "", timeout: float = 60) -> dict:
    """A guest playing on the host's save returns to the title, then continues its own save."""
    title = lab.wait_for(guest, lambda s: s.get("pawn") is False and without_partner(s) and s.get("guest") is not True,
                         timeout=timeout, interval=3)
    if not checks.check(f"guest returns to the title menu{why}", title is not None):
        return {}
    back, detail = lab.reveal_title(guest, allow_splash_menu=True)
    if not checks.check(f"guest drops the host's save after leaving{why}", back is not None, detail):
        return {}
    row = lab.title_row_position(guest, "CONTINUE")
    if not checks.check(f"guest's own save has a verified Continue row{why}", row is not None and row[1] == 0):
        return {}
    if not lab.check_saves(checks, guest, f"guest's own saves untouched by the session{why}"):
        return {}
    entered = lab.sh("enter", guest, "600", check=False)
    if not checks.check(f"guest continues its own save{why}", entered.returncode == 0, command_output(entered)):
        return {}
    own = lab.wait_for(guest, solo_gameplay, timeout=120, interval=3)
    if not checks.check(f"guest plays its own save outside the session{why}",
                        own is not None):
        return {}
    return own


def wait_exit_report(name: str, timeout: float = 60) -> tuple[int | None, str]:
    deadline = time.monotonic() + timeout
    while True:
        code, evidence = game_exit_report(name, 0)
        if code is not None or time.monotonic() >= deadline:
            return code, evidence
        time.sleep(2)


def crash_and_recover(lab: Lab, checks: Checks, guest: str = "guest") -> bool:
    """Kills the joined guest's game outright, then restarts it to its own save and rejoins."""
    killed = lab.sh("crash", guest, check=False)
    if not checks.check("the lab kills the joined guest's game", killed.returncode == 0,
                        (killed.stdout + killed.stderr).strip()[-200:]):
        return False
    gone = lab.wait_for("host", lambda s: s.get("connected") is False, timeout=15, interval=1)
    checks.check("host notices a crashed guest within 15 s", gone is not None)
    checks.check("host keeps playing after the guest crashes",
                 bool(gone and gone.get("pawn") is True and gone.get("health", 0) > 0))
    time.sleep(3)
    host = lab.snapshot("host") or {}
    checks.check("host removes the crashed guest's avatar", host.get("avatar", {}).get("live") is False)
    if lab.transport == "steam":
        alone = lab.wait_for("host", lambda s: steam_state(s).get("members") == 1 and hosts_public_lobby(s),
                             timeout=120, interval=5)
        checks.check("host's public lobby drops the crashed guest", alone is not None,
                     str(steam_state(alone or lab.snapshot("host") or {})))
    code, evidence = wait_exit_report(guest)
    print(f"INFO crashed {guest}: {evidence}", flush=True)
    stopped = lab.sh("stop", guest, check=False)
    if not checks.check("crashed guest's lab service stops", stopped.returncode == 0,
                        (stopped.stdout + stopped.stderr).strip()[-200:]):
        return False
    if not lab.check_saves(checks, guest, "guest's own saves untouched by the crash"):
        return False
    lab.sh("start", guest, "--steam-home", str(SECOND_STEAM))
    title, detail = lab.reveal_title(guest, timeout=300)
    if not checks.check("crashed guest restarts to its own title", bool(
            title and without_partner(title) and title.get("guest") is not True), detail):
        return False
    row = lab.title_row_position(guest, "CONTINUE")
    checks.check("crashed guest's own save has a verified Continue row", row is not None and row[1] == 0)
    lab.settle_saves(guest)
    lab.guard_saves(guest)
    ok, text = join_host(lab, guest)
    checks.check("crashed guest joins again from the title", ok, text)
    entered, failure = wait_for_join(lab, guest, timeout=900)
    return (checks.check("crashed guest reaches gameplay again", entered is not None, failure)
            and check_joined(lab, checks, "host", guest, "after crash"))


def crash_host_and_recover(lab: Lab, checks: Checks, guest: str = "guest") -> None:
    """Kills the host's game; the guest goes back to its own save, the host resumes and the guest rejoins."""
    story = ((lab.snapshot("host") or {}).get("story") or {}).get("hash")
    killed = lab.sh("crash", "host", check=False)
    if not checks.check("the lab kills the host's game", killed.returncode == 0,
                        (killed.stdout + killed.stderr).strip()[-200:]):
        return
    if not return_to_own_save(lab, checks, guest, " after the host crashes", timeout=120):
        return
    print(f"INFO crashed host: {wait_exit_report('host')[1]}", flush=True)
    stopped = lab.sh("stop", "host", check=False)
    if not checks.check("crashed host's lab service stops", stopped.returncode == 0,
                        (stopped.stdout + stopped.stderr).strip()[-200:]):
        return
    lab.sh("start", "host")
    entered = lab.sh("enter", "host", "600", check=False)
    if not checks.check("crashed host continues its own save", entered.returncode == 0,
                        command_output(entered)):
        return
    resumed = lab.wait_for("host", lambda s: s.get("pawn") is True and (s.get("story") or {}).get("valid") is True,
                           timeout=120, interval=3)
    checks.check("crashed host resumes its story progress", bool(resumed and resumed["story"]["hash"] == story),
                 f"before {story}, after {(resumed or {}).get('story')}")
    if lab.transport == "steam":
        lab.lobby = open_steam_lobby(lab, checks, "host")
        if not lab.lobby:
            return
    lab.settle_saves(guest)
    lab.guard_saves(guest)
    ok, text = join_host(lab, guest)
    checks.check("guest hot-joins the restarted host", ok, text)
    check_joined(lab, checks, "host", guest, "after host crash")


def scenario_dropinout(lab: Lab, checks: Checks) -> None:
    """Join, leave cleanly, rejoin from the guest's own world, then crash each game in turn and recover."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "join"):
        return
    if not leave_to_own_save(lab, checks):
        return
    lab.settle_saves("guest")  # its own play autosaves just after loading
    lab.guard_saves("guest")  # its own play above wrote them; the second session must not
    ok, text = join_host(lab, "guest")
    checks.check("guest hot-joins again from its own world", ok, text)
    if not check_joined(lab, checks, "host", "guest", "rejoin"):
        return
    if crash_and_recover(lab, checks):
        crash_host_and_recover(lab, checks)


def scenario_save_recovery(lab: Lab, checks: Checks) -> None:
    """A guest with different progress joins from gameplay, leaves and reloads its own story."""
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    host = lab.wait_for("host", lambda s: s.get("story", {}).get("valid")
                        and s.get("story", {}).get("completed", 0) > 0, timeout=60)
    if not checks.check("host starts with later story progress", host is not None):
        return
    lab.create("guest", Transport="menu", PeerHost="", Port=str(HOST_PORT + 1), PeerPort=str(HOST_PORT),
               PlayerName="Guest")
    lab.sh("start", "guest", "--steam-home", str(SECOND_STEAM))
    entered = lab.sh("enter", "guest", "600", check=False)
    if not checks.check("guest starts its own save before joining", entered.returncode == 0,
                        command_output(entered)):
        return
    lab.settle_saves("guest")
    original = lab.wait_for("guest", lambda s: solo_gameplay(s) and story_identity(s) is not None, timeout=60)
    identity = story_identity(original or {})
    story = (original or {}).get("story", {})
    host_story = host["story"]
    if not checks.check("host and guest start with different story progress",
                        identity is not None and story.get("hash") != host_story.get("hash"),
                        f"guest {story.get('hash', 0):08x}/{story.get('completed')} "
                        f"host {host_story.get('hash', 0):08x}/{host_story.get('completed')}"):
        return
    lab.guard_saves("guest")
    ok, detail = lab.debug("guest", "join-lan", lan_host(lab, "guest"))
    if not checks.check("guest joins the host from its own game", ok, detail):
        return
    if not check_joined(lab, checks, "host", "guest", "recovery join"):
        return
    if not leave_to_own_save(lab, checks):
        return
    check_recovered_story(lab, checks, "guest", identity)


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
        # The idle host has no input to escape a swarmer grab, which kills it (coop-20261201T105606).
        ok, text = lab.debug("host", "god-on")
        checks.check("host turns on god mode", ok, text)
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
    time.sleep(5)
    host = lab.snapshot("host") or {}
    checks.check("host survives the enemy pack", host.get("pawn") is True and host.get("health", 0) > 0,
                 f"pawn {host.get('pawn')}, health {host.get('health')}")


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


def partial_human_replica_rebuilds(log: str) -> int:
    return len(re.findall(
        r"enemies: replica \d+ [mf]_mod_head_morph with \d+ bones and \d+ parts; "
        r"rebuilt once the rest has loaded",
        log,
    ))


def spawn_horde_accepted(log: str, count: int) -> bool:
    return re.search(rf"research: spawn-horde: requested {count} from .+, returned true\s*$", log, re.MULTILINE) is not None


def selected_marauder_count(log: str) -> int:
    return sum(int(count) for count in re.findall(
        r"crowd-probe: AI pawn [^:\n]*Marauder[^:\n]*: selected x(\d+)",
        log,
    ))


def host_survives_replica_rebuilds(lab: Lab, log_offset: int, duration: float = 20) -> dict | None:
    deadline = time.monotonic() + duration
    latest = None
    while True:
        log = lab.log_text("host")[log_offset:]
        if "fault:" in log:
            return None
        latest = lab.snapshot("host")
        if latest is None or latest.get("pawn") is not True or latest.get("health", 0) <= 0 or not connected(latest):
            return None
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return latest
        time.sleep(min(2, remaining))


def scenario_replica_rebuild(lab: Lab, checks: Checks) -> None:
    """Recreate the far-region human-NPC replica rebuilds that preceded a host fault."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "replica rebuild"):
        return

    debug_started: set[str] = set()
    try:
        for who in ("host", "guest"):
            ok, text = lab.debug(who, "begin")
            if not checks.check(f"{who} opens a protected debug session", ok, text):
                return
            debug_started.add(who)
            ok, text = lab.debug(who, "god-on")
            if not checks.check(f"{who} enables god mode for the replica test", ok, text):
                return

        # Match the co-op run's distant guest region while keeping the host in its original cells.
        for east in (100, 300, 400):
            before = peer_meters(lab.snapshot("host") or {})
            ok, text = walk_east(lab, "guest", east)
            if not checks.check(f"guest walks {east} m toward the replica test region", ok, text):
                return
            moved = lab.wait_for("host", lambda s: s.get("connected") and peer_meters(s) > before + east * 0.8,
                                 timeout=60, interval=3)
            checks.check(f"host tracks guest after the {east} m step", moved is not None)
            if moved is None:
                return

        ok, text = walk_out(lab, "guest", 1, 0, 800)
        if not checks.check("guest checkpoint-reloads beyond the play area", not ok and "pawn lost" in text, text):
            return
        guest_state = lab.wait_for("guest", lambda s: s.get("pawn") and s.get("health", 0) > 0,
                                   timeout=120, interval=3)
        if not checks.check("guest respawns after the checkpoint reload", guest_state is not None):
            return
        if peer_meters(guest_state) < 400:
            ok, text = walk_east(lab, "guest", 800)
            if not checks.check("guest returns to the far-region test area", ok, text):
                return

        guest_mark = len(lab.log_text("guest"))
        host_mark = len(lab.log_text("host"))
        lab.debug("guest", "spawn-types")
        ok, text = lab.debug("guest", "spawn-horde", "arcade MarauderPawn 14")
        if not ok or not spawn_horde_accepted(lab.log_text("guest")[guest_mark:], 14):
            checks.skip("guest spawns 14 ambient Marauder AI pawns",
                        lab.log_text("guest")[guest_mark:][-240:] or text)
            return
        time.sleep(5)
        ok, text = lab.debug("guest", "crowd-probe")
        probe_log = lab.log_text("guest")[guest_mark:]
        marauders = selected_marauder_count(probe_log)
        if not checks.check("guest has at least 8 selected Marauder AI pawns", ok and marauders >= 8,
                            f"{marauders} selected"):
            return

        rebuilt = lab.wait_for("host", lambda _: partial_human_replica_rebuilds(
                                   lab.log_text("host")[host_mark:]) > 0,
                               timeout=60, interval=2)
        rebuild_count = partial_human_replica_rebuilds(lab.log_text("host")[host_mark:])
        if rebuilt is None:
            checks.skip("host rebuilds partial human-NPC replicas",
                        "the guest spawner did not produce the target m_mod_head_morph/f_mod_head_morph replicas")
            return
        checks.check("host rebuilds partial human-NPC replicas", True,
                     f"{rebuild_count} partial rebuild(s)")

        # The earlier access violation followed the last rebuild by about 1.2 s.
        stable = host_survives_replica_rebuilds(lab, len(lab.log_text("host")), duration=20)
        checks.check("host survives 20 s after the partial replica rebuilds", stable is not None,
                     f"{rebuild_count} rebuild(s), {marauders} selected Marauders; guest spawn output: "
                     f"{lab.log_text('guest')[guest_mark:][-240:]}")
    finally:
        for who in ("guest", "host"):
            if who not in debug_started:
                continue
            lab.debug(who, "god-off")
            ok, text = lab.debug(who, "end", timeout=40)
            checks.check(f"{who} debug session ends and saving is restored", ok, text)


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


def scenario_save_recovery_autolan(lab: Lab, checks: Checks) -> None:
    """An automatic LAN guest recovers its own story after the host ends the session."""
    if not LATE_SAVE.is_file():
        checks.skip("host plays a later save", f"no save at {LATE_SAVE}")
        return
    suffix = uuid4().hex[:12]
    host, guest = f"auto-host-{suffix}", f"auto-guest-{suffix}"
    lab.create(guest, Transport="udp", PeerHost=SANDBOX_GATEWAY, Port=str(HOST_PORT + 1),
               PeerPort=str(HOST_PORT), PlayerName="Guest")
    lab.sh("start", guest, "--steam-home", str(SECOND_STEAM))
    entered = lab.sh("enter", guest, "600", check=False)
    if not checks.check("automatic LAN guest starts its own save while the host is offline",
                        entered.returncode == 0, command_output(entered)):
        return
    lab.settle_saves(guest)
    initial = lab.wait_for(guest, lambda s: s.get("kind") == "lan-join" and s.get("connected") is False
                           and s.get("pawn") is True and s.get("black") is False
                           and s.get("save", {}).get("guard") is False and story_identity(s) is not None, timeout=60)
    original = story_identity(initial or {})
    if not checks.check("automatic LAN guest's original story is readable", original is not None):
        return
    lab.guard_saves(guest)
    if not start_host(lab, checks, name=host, save=LATE_SAVE):
        return
    host_state = lab.wait_for(host, lambda s: story_identity(s) is not None, timeout=60)
    host_story = story_identity(host_state or {})
    if not checks.check("host and automatic LAN guest start with different story progress",
                        host_story is not None and host_story[0] != original[0],
                        f"guest {original}, host {host_story}"):
        return
    if not check_joined(lab, checks, host, guest, "automatic LAN recovery"):
        return
    adopted = lab.wait_for(guest, lambda s: settled_guest(s) and s.get("black") is False
                           and story_identity(s) == host_story, timeout=90)
    if not checks.check("automatic LAN guest loads the host's later story", adopted is not None):
        return
    changes = lab.observe_saves(guest, "during automatic LAN session", lab.guarded[guest])
    if not checks.check("automatic LAN guest's own saves unchanged during the session",
                        not changes, ", ".join(changes[:5])):
        return
    ok, detail = lab.debug(host, "leave-session")
    if not checks.check("host ends the automatic LAN session", ok, detail):
        return
    goodbye = wait_log(lab, guest, "session: guest session ended (host ended", timeout=30)
    if not checks.check("automatic LAN guest receives the host goodbye", goodbye is not None):
        return
    left = lab.wait_for(guest, lambda s: s.get("kind") == "none" and s.get("connected") is False, timeout=30)
    if not checks.check("automatic LAN guest leaves after the host goodbye", left is not None):
        return
    returned = lab.wait_for(guest, lambda s: s.get("kind") == "none" and s.get("connected") is False
                            and s.get("pawn") is False,
                            timeout=180, interval=3)
    if not checks.check("automatic LAN guest leaves the borrowed game", returned is not None):
        return
    title, detail = lab.reveal_title(guest, timeout=120, allow_splash_menu=True)
    if not checks.check("automatic LAN guest reaches the title and releases the sandbox", title is not None, detail):
        return
    if not lab.check_saves(checks, guest, "automatic LAN guest's own saves unchanged before solo play"):
        return
    entered = lab.sh("enter", guest, "600", check=False)
    if not checks.check("automatic LAN guest continues its own save", entered.returncode == 0,
                        command_output(entered)):
        return
    check_recovered_story(lab, checks, guest, original)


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
        check_companion_resource_trace(lab, checks)
        capture_companion_reflection_dump(lab, checks)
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
    check_companion_resource_trace(lab, checks)
    capture_companion_reflection_dump(lab, checks)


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


def tutorial_display_calls(log: str) -> list[str]:
    return re.findall(
        r"^.*mission call [^\n]*\.DisplayTutorial(?:Multi|Simple)(?:ByName)? on [^\n]*$",
        log, re.MULTILINE,
    )


def scenario_objective_text(lab: Lab, checks: Checks) -> None:
    """The guest runs no copy of the host's mission: it must be shown the host's tracked objective as text."""
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "objective"):
        return
    # Titles contain apostrophes ("Don't Get Caught"), so the title ends at the last quote before the colon.
    host_pattern = r"objectives: tracked objective '(.*?)': (.+)"
    guest_pattern = r"objectives: showing the host's objective '(.*?)': (.+) \((objective tracker|objective callout|notice)\)"

    def last(name: str, pattern: str) -> tuple | None:
        found = re.findall(pattern, lab.log_text(name))
        return found[-1] if found else None

    def shown_matches(label: str, shot: str) -> None:
        deadline = time.time() + 40
        host = guest = None
        while time.time() < deadline:
            host, guest = last("host", host_pattern), last("guest", guest_pattern)
            if host and guest and guest[1] == host[1]:
                break
            time.sleep(1)
        lab.shot("guest", shot)
        lab.shot("host", shot)
        checks.check(f"{label}: host reports its tracked objective", bool(host) and host[1] != "(none)", f"{host}")
        checks.check(f"{label}: guest shows the same text", bool(host and guest) and guest[1] == host[1] and
                     (guest[0] == host[0] or not host[0]), f"host {host} guest {guest}")
        checks.check(f"{label}: guest uses the game's objective tracker", bool(guest) and guest[2] == "objective tracker",
                     f"{guest[2] if guest else None}")

    before = last("host", host_pattern)
    lab.debug("host", "mission-watch-on")
    lab.debug("host", "mission-act",
              f"BendGameMission.StartMissionFromID - MissionID={LATE_SAVE_MISSION} OnlyLoadIfUnlocked=0")
    started = lab.wait_for("host", lambda s: bool(s.get("mission", {}).get("code")), timeout=90)
    if not checks.check("host starts the mission", started is not None, f"{(started or {}).get('mission')}"):
        return
    time.sleep(12)
    lab.shot("guest", "objective-during-cutscene")
    changed = None
    deadline = time.time() + 120
    while time.time() < deadline and changed is None:
        now = last("host", host_pattern)
        if now and now != before and now[1] != "(none)":
            changed = now
        time.sleep(1)
    checks.check("host's tracked objective changes in the mission", changed is not None, f"{before} -> {changed}")
    shown_matches("in the mission", "objective-mission")
    # Two PCs, 2026-12-15: 7 s after a change the tracker showed the previous text again.
    time.sleep(6)
    lab.shot("guest", "objective-7s")
    # Cutscenes: the host announces each mission cinematic; what the guest does with it is logged.
    time.sleep(14)
    host_cuts = re.findall(r"cutscene: host cutscene '(\S+)' started", lab.log_text("host"))
    guest_cuts = [line.split("cutscene: ", 1)[1] for line in lab.log_text("guest").splitlines() if "cutscene: " in line]
    if host_cuts:
        checks.check("guest is told about the host's cutscene",
                     any("told the player (objective tracker)" in line for line in guest_cuts),
                     f"host {host_cuts}; guest {guest_cuts[:6]}")
    else:
        checks.skip("guest is told about the host's cutscene", "the host played no cutscene in this window")
    lab.shot("guest", "objective-later")
    faults = [line for line in (lab.log_text("host") + lab.log_text("guest")).splitlines() if "fault:" in line]
    checks.check("no fault on either game", not faults, faults[0] if faults else "none")
    guest = lab.snapshot("guest") or {}
    checks.check("guest stays connected", connected(guest), f"{guest.get('connected')}")


def scenario_job_recon(lab: Lab, checks: Checks) -> None:
    """Read-only: list the late save's jobs, objectives, map icons and fast-travel points for mission planning."""
    if not start_host(lab, checks, save=LATE_SAVE):
        return
    for command in ("mission-state", "story-probe", "fast-travel", "minimap-probe"):
        ok, text = lab.debug("host", command, timeout=60)
        checks.check(f"host runs {command}", ok, text)
    for name in ("TheysGone-missions.txt", "TheysGone-minimap.txt"):
        source = lab.win64("host") / name
        if checks.check(f"{name} exists", source.is_file()):
            shutil.copy2(source, lab.out / f"host-{name}")


# An uncleared ambush camp 774 m from the late save's start (job-recon, 2026-12-14); world centimetres.
AMBUSH_CAMP = {"job": "IB_AZ_05-JobData", "spot": (-109410, -181692), "bunker": (-103048, -189012)}


def walk_to(lab: Lab, who: str, target: tuple[float, float]) -> tuple[bool, str]:
    pos = (lab.snapshot(who) or {}).get("pos")
    if not pos:
        return False, "no pawn position"
    return walk(lab, who, round((target[0] - pos[0]) / 100), round((target[1] - pos[1]) / 100))


def scenario_ambush_camp(lab: Lab, checks: Checks) -> None:
    """Exploration: host and guest clear an ambush camp; records what the guest sees and what completes the job."""
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "camp"):
        return
    job = AMBUSH_CAMP["job"]
    before = (lab.snapshot("host") or {}).get("story", {})
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session", ok, text):
        return
    host_debug, guest_debug = True, False
    try:
        lab.debug("host", "god-on")
        guest_debug, text = lab.debug("guest", "begin")
        checks.check("guest opens a debug session", guest_debug, text)
        lab.debug("guest", "god-on")
        lab.debug("host", "mission-watch-on")
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        ok, text = walk_to(lab, "host", AMBUSH_CAMP["spot"])
        checks.check("host reaches the camp's edge", ok, text)
        ok, text = walk_to(lab, "host", AMBUSH_CAMP["bunker"])
        checks.check("host reaches the camp's bunker", ok, text)
        ok, text = lab.debug("guest", "teleport", timeout=30)
        checks.check("guest teleports to the host", ok, text)
        arrived = lab.wait_for("guest", lambda s: settled_guest(s) and 0 <= peer_meters(s) < 50, timeout=60, interval=3)
        checks.check("guest stands beside the host at the camp", arrived is not None,
                     f"{peer_meters(lab.snapshot('guest') or {}):.0f} m")
        lab.debug("host", "story-probe")
        shown = lab.wait_for("guest", lambda s: s.get("enemies", {}).get("replicas", 0) >= 1, timeout=60, interval=3)
        checks.check("guest shows camp enemies", shown is not None,
                     f"replicas {(lab.snapshot('guest') or {}).get('enemies', {}).get('replicas')}")
        lab.shot("guest", "camp-arrival")
        lab.shot("host", "camp-arrival")
        # The guest fights with its debug hit (25 damage to the nearest replica) until none is left.
        hits, quiet = 0, 0
        while hits < 150 and quiet < 4:
            ok, _ = lab.debug("guest", "hit-enemy")
            if ok:
                hits, quiet = hits + 1, 0
            else:
                quiet += 1
                time.sleep(5)
        lab.shot("guest", "camp-after-fight")
        lab.shot("host", "camp-after-fight")
        host_log, guest_log = lab.log_text("host")[host_mark:], lab.log_text("guest")[guest_mark:]
        classes = sorted(set(re.findall(r"enemies: stand-in \d+ is a (\S+)", guest_log)))
        died = len(re.findall(r"enemies: stand-in \d+ died", guest_log))
        checks.check("guest's hits kill camp enemies", died >= 1, f"{hits} hits sent, {died} stand-ins died; "
                     f"classes {', '.join(classes) or 'none'}")
        ranged = re.findall(r"partner stand-in took [\d.]+ ([^;]*); (forwarded to the owner|not forwarded)", host_log)
        checks.check("host logs how camp enemies hurt the guest's stand-in", True,
                     f"{len(ranged)} health-loss events: " + ", ".join(sorted({f'{who} / {what}' for who, what in ranged})))
        lab.debug("host", "story-probe")
        lab.debug("host", "mission-state")
        source = lab.win64("host") / "TheysGone-missions.txt"
        if source.is_file():
            shutil.copy2(source, lab.out / "host-missions-after-fight.txt")
        # Saving must work for the completion, so the host's debug session ends before the bunker.
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        host_debug = False
        checks.check("host debug session ends before the bunker", ok, text)
        for attempt in range(3):
            ok, text = lab.debug("host", "interact", "Bunker", timeout=30)
            checks.check(f"host uses the bunker, call {attempt + 1}", ok, text)
            time.sleep(6)
        lab.shot("host", "camp-bunker")
        lab.debug("host", "story-probe")
        done = lab.wait_for("host", lambda s: s.get("story", {}).get("completed", 0) > before.get("completed", 0),
                            timeout=60, interval=5)
        after = (lab.snapshot("host") or {}).get("story", {})
        if checks.check(f"host completes {job}", done is not None,
                        f"{before.get('hash', 0):08x}/{before.get('completed')} -> "
                        f"{after.get('hash', 0):08x}/{after.get('completed')}"):
            check_catch_up(lab, checks, "after the camp", before.get("hash", 0))
        faults = [line for line in (lab.log_text("host") + lab.log_text("guest")).splitlines() if "fault:" in line]
        checks.check("no fault on either game", not faults, faults[0] if faults else "none")
    finally:
        lab.debug("host", "mission-watch-off")
        if host_debug:
            lab.debug("host", "god-off")
            lab.debug("host", "end", timeout=40)
        if guest_debug:
            lab.debug("guest", "god-off")
            lab.debug("guest", "end", timeout=40)


def scenario_tutorial_census(lab: Lab, checks: Checks) -> None:
    """List loaded tutorial objects without displaying or mutating a tutorial."""
    if not start_host(lab, checks):
        return
    ok, text = lab.debug("host", "dump-objects", timeout=60)
    if not checks.check("host writes an object census", ok, text):
        return
    source = lab.win64("host") / "TheysGone-objects.txt"
    if not checks.check("object census exists", source.is_file()):
        return
    shutil.copy2(source, lab.out / "host-objects.txt")
    census = source.read_text(encoding="utf-8", errors="replace")
    assets = re.findall(r"^OBJ BendTutorialMultiData ([^\n]+)$", census, re.MULTILINE)
    if assets:
        checks.check("loaded multi-page tutorial assets identified", True, f"{len(assets)} listed")
    else:
        checks.skip("loaded multi-page tutorial assets identified", "none listed in the bounded object census")
    checks.skip("tutorial display and pause", "read-only census; no popup invoked")


def check_tutorial_pause(checks: Checks, label: str, actual: dict[str, bool | None],
                         expected: dict[str, bool]) -> bool:
    detail = f"host={actual['host']} guest={actual['guest']}"
    if any(value is None for value in actual.values()):
        checks.skip(label, f"pause status unavailable; {detail}")
        return False
    return checks.check(label, actual == expected, detail)


def scenario_tutorial_trace(lab: Lab, checks: Checks, trigger: str = "spawn-pack") -> None:
    """Observe a host tutorial's native invocation and both games' pause states."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "tutorial trace"):
        return
    attempted = []
    watch_attempted = False
    try:
        for name in ("host", "guest"):
            attempted.append(name)
            ok, text = lab.debug(name, "begin")
            if not checks.check(f"{name} opens a protected debug session", ok, text):
                return
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables debug protection", ok, text):
                return
        baseline = {name: native_pause_sample(lab, checks, name, "tutorial baseline") for name in ("host", "guest")}
        if not check_tutorial_pause(checks, "both games start unpaused", baseline, {"host": False, "guest": False}):
            return
        watch_attempted = True
        ok, text = lab.debug("host", "mission-watch-on")
        if not checks.check("host starts tutorial event tracing", ok, text):
            return
        mark = len(lab.log_text("host"))
        ok, text = lab.debug("host", trigger)
        label = "host spawns a protected test pack" if trigger == "spawn-pack" else "host opens a native tutorial"
        if not checks.check(label, ok, text):
            return
        time.sleep(10)
        calls = tutorial_display_calls(lab.log_text("host")[mark:])
        if trigger == "spawn-pack":
            checks.check("host records a tutorial display invocation", bool(calls),
                         calls[-1] if calls else "no matching display invocation")
        else:
            checks.skip("natural tutorial display invocation", "the diagnostic invokes the native UI directly")
        during = {name: native_pause_sample(lab, checks, name, "after tutorial trigger") for name in ("host", "guest")}
        for name in ("host", "guest"):
            checks.check(f"{name} tutorial screenshot captured", lab.shot(name, "tutorial-trace"))
        mark = len(lab.log_text("host"))
        ok, text = lab.debug("host", "close-tutorial")
        closed = re.findall(r"close-tutorial: (\d+) of \d+ tutorial panels closed", lab.log_text("host")[mark:])
        dismissed = checks.check("host dismisses a visible tutorial", ok and len(closed) == 1 and int(closed[0]) > 0,
                                 text if not closed else f"{closed[0]} panel(s) closed")
        if dismissed:
            check_tutorial_pause(checks, "both games pause for the host tutorial", during, {"host": True, "guest": True})
        else:
            checks.skip("both games pause for the host tutorial", "no visible tutorial dismissal was observed")
        time.sleep(2)
        after = {name: native_pause_sample(lab, checks, name, "after dismissal attempt") for name in ("host", "guest")}
        if dismissed:
            check_tutorial_pause(checks, "both games resume after host dismissal", after, {"host": False, "guest": False})
        else:
            checks.skip("both games resume after host dismissal", "no visible tutorial dismissal was observed")
        checks.skip("both players see and dismiss the tutorial", "trace-only; no mirrored guest tutorial")
    finally:
        if attempted:
            ok, text = lab.debug("host", "close-tutorial")
            checks.check("cleanup: host closes any open tutorial", ok, text)
        if watch_attempted:
            ok, text = lab.debug("host", "mission-watch-off")
            checks.check("host stops tutorial event tracing", ok, text)
        for name in attempted:
            ok, text = lab.debug(name, "end", timeout=40)
            checks.check(f"{name} debug session ends and saving is restored", ok, text)


def scenario_tutorial_display(lab: Lab, checks: Checks) -> None:
    scenario_tutorial_trace(lab, checks, trigger="show-tutorial")


def scenario_tutorial_pair(lab: Lab, checks: Checks, show_command: str = "show-tutorial") -> None:
    """Test host-to-guest tutorial mirroring and both shared-dismissal orders."""
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "tutorial pair"):
        return
    attempted = []
    try:
        for name in ("host", "guest"):
            attempted.append(name)
            ok, text = lab.debug(name, "begin")
            if not checks.check(f"{name} opens a protected debug session", ok, text):
                return
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables debug protection", ok, text):
                return
        baseline = {name: native_pause_sample(lab, checks, name, "tutorial pair baseline")
                    for name in ("host", "guest")}
        if not check_tutorial_pause(checks, "both games start unpaused", baseline, {"host": False, "guest": False}):
            return
        for first, second in (("guest", "host"), ("host", "guest")):
            order = f"{first} first"
            mark = len(lab.log_text("host"))
            guest_mark = len(lab.log_text("guest"))
            ok, text = lab.debug("host", show_command)
            if not checks.check(f"{order}: host opens a native tutorial", ok, text):
                return
            opened = wait_log(lab, "host", "tutorial sync: local opened ", timeout=20, start=mark)
            if not checks.check(f"{order}: host tutorial state is synchronized", opened is not None):
                return
            mirrored = wait_log(lab, "guest", "tutorial sync: mirrored ", timeout=20, start=guest_mark)
            if not checks.check(f"{order}: guest mirrors the host tutorial", mirrored is not None):
                return
            time.sleep(2)
            for name in ("host", "guest"):
                checks.check(f"{order}: {name} tutorial screenshot captured", lab.shot(name, f"tutorial-{first}-first"))
            both = {name: native_pause_sample(lab, checks, name, f"{order} both open") for name in ("host", "guest")}
            check_tutorial_pause(checks, f"{order}: both games pause with both tutorials open",
                                 both, {"host": True, "guest": True})
            for index, name in enumerate((first, second)):
                mark = len(lab.log_text(name))
                ok, text = lab.debug(name, "close-tutorial")
                closed = re.findall(r"close-tutorial: (\d+) of \d+ tutorial panels closed", lab.log_text(name)[mark:])
                if not checks.check(f"{order}: {name} dismisses a visible tutorial",
                                    ok and len(closed) == 1 and int(closed[0]) > 0,
                                    text if not closed else f"{closed[0]} panel(s) closed"):
                    return
                time.sleep(2)
                state = {side: native_pause_sample(lab, checks, side, f"{order} after {name} dismissal")
                         for side in ("host", "guest")}
                expected = {"host": index == 0, "guest": index == 0}
                label = (f"{order}: both games remain paused until second dismissal" if index == 0 else
                         f"{order}: both games resume after second dismissal")
                check_tutorial_pause(checks, label, state, expected)
    finally:
        for name in attempted:
            ok, text = lab.debug(name, "close-tutorial")
            checks.check(f"cleanup: {name} closes any open tutorial", ok, text)
            ok, text = lab.debug(name, "end", timeout=40)
            checks.check(f"{name} debug session ends and saving is restored", ok, text)


def scenario_tutorial_simple_pair(lab: Lab, checks: Checks) -> None:
    if not start_host(lab, checks) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "simple tutorial pair"):
        return
    attempted = []
    try:
        for name in ("host", "guest"):
            attempted.append(name)
            ok, text = lab.debug(name, "begin")
            if not checks.check(f"{name} opens a protected debug session", ok, text):
                return
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables debug protection", ok, text):
                return
        baseline = {name: native_pause_sample(lab, checks, name, "simple tutorial baseline")
                    for name in ("host", "guest")}
        if not check_tutorial_pause(checks, "both games start unpaused", baseline, {"host": False, "guest": False}):
            return
        host_mark = len(lab.log_text("host"))
        guest_mark = len(lab.log_text("guest"))
        ok, text = lab.debug("host", "show-simple-tutorial")
        if not checks.check("host opens a simple tutorial hint", ok, text):
            return
        opened = wait_log(lab, "host", "tutorial sync: local opened ", timeout=20, start=host_mark)
        if not checks.check("host simple tutorial state is synchronized", opened is not None):
            return
        mirrored = wait_log(lab, "guest", "tutorial sync: mirrored ", timeout=20, start=guest_mark)
        if not checks.check("guest mirrors the simple tutorial hint", mirrored is not None):
            return
        time.sleep(2)
        for name in ("host", "guest"):
            checks.check(f"{name} simple tutorial screenshot captured", lab.shot(name, "tutorial-simple"))
        after = {name: native_pause_sample(lab, checks, name, "simple tutorial visible")
                 for name in ("host", "guest")}
        check_tutorial_pause(checks, "both games remain unpaused for a simple tutorial hint",
                             after, {"host": False, "guest": False})
    finally:
        for name in attempted:
            ok, text = lab.debug(name, "end", timeout=40)
            checks.check(f"{name} debug session ends and saving is restored", ok, text)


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


def scenario_pool_enemies(lab: Lab, checks: Checks) -> None:
    """Enemies from the game's own spawn pool are shown whole on the guest; the screenshots need a human look."""
    stand_ins = "Research.PawnEnemies=0" not in EXTRA_CONFIG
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
        # Two-PC session 2026-12-13: a guest that joined through the menu did not react to gameplay keys.
        for name in ("host", "guest"):
            before = (lab.snapshot(name) or {}).get("pos", [0, 0])[:2]
            lab.sh("hold", name, "w", "1.5", check=False)
            time.sleep(1)
            after = (lab.snapshot(name) or {}).get("pos", [0, 0])[:2]
            moved = math.dist(before, after)
            checks.check(f"{name} walks with its own W key", moved > 100, f"moved {moved:.0f} cm")
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        guest_debug, _ = lab.debug("guest", "begin")
        if guest_debug:
            lab.debug("guest", "god-on")
            # Injected keys do not reach a joined guest on one test PC; this is the walk that needs no keys.
            before = (lab.snapshot("guest") or {}).get("pos", [0, 0])[:2]
            walk_ok, walk_text = lab.debug("guest", "net-walk")
            time.sleep(4)
            after = (lab.snapshot("guest") or {}).get("pos", [0, 0])[:2]
            moved = math.dist(before, after)
            checks.check("guest walks by debug command", walk_ok and moved > 100, f"moved {moved:.0f} cm; {walk_text}")
        ok, text = lab.debug("host", "spawn-horde", "arcade SwarmerPawn 10", timeout=40)
        checks.check("the spawn pool accepts ten Swarmers",
                     ok and spawn_horde_accepted(lab.log_text("host")[host_mark:], 10), text)
        # Unprovoked pool Swarmers go back to the pool within seconds (lab, 2026-12-14); escalation keeps them.
        lab.debug("host", "spawn-horde", "escalate", timeout=40)
        shown = lab.wait_for("guest", lambda s: s.get("enemies", {}).get("replicas", 0) >= 8, timeout=40, interval=2)
        checks.check("guest shows at least eight of them", shown is not None,
                     f"replicas {(lab.snapshot('guest') or {}).get('enemies', {}).get('replicas')}")
        # The guest regroups with the host, where escalated Swarmers gather. The lab camera still showed no
        # enemy afterwards (2026-12-14), so these shots are not a visual check; the logs are.
        ok, text = lab.debug("guest", "teleport", timeout=20)
        checks.check("guest teleports to the host", ok, text)
        time.sleep(6)
        lab.shot("guest", "pool-enemies")
        lab.shot("host", "pool-enemies")
        time.sleep(10)
        lab.shot("guest", "pool-enemies-late")
        host_log, guest_log = lab.log_text("host")[host_mark:], lab.log_text("guest")[guest_mark:]
        if stand_ins:
            spawned = len(re.findall(r"enemies: stand-in \d+ is a SwarmerPawn_C", guest_log))
            looks = len(re.findall(r"enemies: stand-in \d+ look \S+ set", guest_log))
            checks.check("guest spawns Swarmer stand-ins", spawned >= 8, f"{spawned} stand-ins")
            checks.check("every Swarmer stand-in gets the owner's look", spawned > 0 and looks >= spawned,
                         f"{looks} looks for {spawned} stand-ins")
            dressed = len(re.findall(r"enemies: enemy stand-in materials applied", guest_log))
            checks.check("guest applies the owner's materials to stand-ins", dressed >= 8, f"{dressed} stand-ins")
        else:
            applied = len(re.findall(r"enemies: enemy replica materials applied", guest_log))
            checks.check("guest applies the owner's materials to enemy replicas", applied >= 8, f"{applied} replicas")
        faults = [line for line in (host_log + guest_log).splitlines() if "fault:" in line]
        checks.check("no fault on either game", not faults, faults[0] if faults else "none")
        guest = lab.snapshot("guest") or {}
        checks.check("guest stays connected", connected(guest), f"health {guest.get('health')}")
    finally:
        lab.debug("guest", "god-off")
        lab.debug("guest", "end", timeout=40)
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)


def scenario_horde_pawns(lab: Lab, checks: Checks) -> None:
    """A guest without god mode stands in a woken horde: every hit it takes must come from an enemy it shows."""
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "horde-pawns"):
        return
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session", ok, text):
        return
    guest_debug = False
    try:
        guest_debug, text = lab.debug("guest", "begin")
        if not checks.check("guest opens a debug session", guest_debug, text):
            return
        ok, text = lab.debug("host", "god-on")
        checks.check("host turns on god mode", ok, text)
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(3)
        lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(3)
        lab.debug("host", "wake-horde", "members")
        count = crowd_member_count(lab.log_text("host")[host_mark:])
        checks.check("host wakes a 100+ natural horde", count >= 100, f"{count} crowd members")
        start_health = (lab.snapshot("guest") or {}).get("health")
        ok, text = lab.debug("guest", "teleport", timeout=20)
        checks.check("guest teleports to the host", ok, text)
        # The guest keeps god mode off until it has lost about five hits, then is protected so the run can end.
        deadline, low = time.time() + 90, None
        shots = 0
        while time.time() < deadline:
            time.sleep(3)
            state = lab.snapshot("guest") or {}
            health = state.get("health")
            if shots < 2 and state.get("enemies", {}).get("replicas", 0) >= 3:
                lab.shot("guest", f"horde-pawns-{shots}")
                lab.shot("host", f"horde-pawns-{shots}")
                shots += 1
            if isinstance(health, (int, float)) and isinstance(start_health, (int, float)) and \
                    health <= start_health - 55:
                low = health
                break
        lab.debug("guest", "god-on")
        host_log, guest_log = lab.log_text("host")[host_mark:], lab.log_text("guest")[guest_mark:]
        guest_lines = guest_log.splitlines()
        stand_ins = {int(m[1]): i for i, line in enumerate(guest_lines)
                     if (m := re.search(r"enemies: stand-in (\d+) is a (\S+)", line))}
        classes = sorted({m[1] for m in re.finditer(r"enemies: stand-in \d+ is a (\S+?)(?:_\d+)?$", guest_log, re.M)})
        # Run 20261214T163854: a woken horde is crowd members only; no pawn joined the stream.
        if stand_ins:
            checks.check("guest shows the pawns near it as stand-ins", True,
                         f"{len(stand_ins)} stand-ins; classes {', '.join(classes)}")
        else:
            checks.skip("guest shows the pawns near it as stand-ins", "the horde produced no pawn enemy")
        forwarded = [int(m[1]) for m in re.finditer(r"\(enemy (\d+)\) swung at the partner from \d+ cm; forwarded",
                                                    host_log)]
        hits = [i for i, line in enumerate(guest_lines) if "enemies: partner enemy hit you for " in line]
        first_shown: dict[int, int] = {}
        for i, line in enumerate(guest_lines):
            if (m := re.search(r"enemies: stand-in (\d+) is a ", line)):
                first_shown.setdefault(int(m[1]), i)
        unshown = [entity for entity in forwarded if entity not in first_shown or
                   (hits and first_shown[entity] > hits[0])]
        unnamed = re.findall(r"partner stand-in took [\d.]+ attacker not recorded; forwarded", host_log)
        if forwarded or unnamed:
            checks.check("every hit on the guest comes from an enemy it already shows",
                         bool(forwarded) and not unshown and not unnamed and len(hits) == len(forwarded),
                         f"{len(forwarded)} forwarded swings, {len(unnamed)} forwarded hits without an attacker, "
                         f"{len(hits)} hits on the guest, {len(unshown)} from an enemy without a stand-in")
        else:
            checks.skip("every hit on the guest comes from an enemy it already shows", "no swing was forwarded")
        ignored = re.findall(r"enemies: (\S+) swung (?:at the partner; not forwarded \(not in the enemy stream\)|"
                             r"without a controller (\d+) cm from the partner)", host_log)
        near = [name for name, distance in ignored if not distance or int(distance) <= 260]
        checks.check("no enemy outside the stream swings at the guest within reach", not near,
                     f"{len(ignored)} unforwarded swings logged, {len(near)} within reach: {sorted(set(near))[:5]}")
        proxy = re.findall(r"partner stand-in took [\d.]+ ([^;]*); (forwarded|not forwarded)", host_log)
        unstreamed = [who for who, _ in proxy if "UNSTREAMED" in who]
        checks.check("no health loss on the partner stand-in from an unstreamed enemy", not unstreamed,
                     f"{len(proxy)} health-loss events; unstreamed: {sorted(set(unstreamed))[:5]}")
        end_health = (lab.snapshot("guest") or {}).get("health")
        if forwarded:
            checks.check("guest lost health only to the swings it was sent",
                         isinstance(start_health, (int, float)) and isinstance(end_health, (int, float))
                         and end_health > 0 and len(hits) == len(forwarded),
                         f"health {start_health} -> {end_health}; {len(hits)} hits")
        else:
            checks.check("hits by crowd members the guest cannot see do not reach it",
                         bool(proxy) and end_health == start_health,
                         f"{len(proxy)} hits on the partner stand-in; guest health {start_health} -> {end_health}")
        faults = [line for line in (host_log + guest_log).splitlines() if "fault:" in line]
        checks.check("no fault on either game", not faults, faults[0] if faults else "none")
        guest = lab.snapshot("guest") or {}
        checks.check("guest stays connected", connected(guest), f"health {guest.get('health')}")
    finally:
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)
        if guest_debug:
            lab.debug("guest", "god-off")
            lab.debug("guest", "end", timeout=40)


def scenario_marauders(lab: Lab, checks: Checks) -> None:
    """Armed humans near a guest without god mode: which of their attacks reach the guest, and are they shown."""
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "marauders"):
        return
    ok, text = lab.debug("host", "begin")
    if not checks.check("host opens a debug session", ok, text):
        return
    guest_debug = False
    try:
        guest_debug, text = lab.debug("guest", "begin")
        if not checks.check("guest opens a debug session", guest_debug, text):
            return
        lab.debug("host", "god-on")
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        start_health = (lab.snapshot("guest") or {}).get("health")
        ok, text = lab.debug("host", "spawn-horde", "arcade MarauderPawn 6", timeout=40)
        line = next((entry for entry in reversed(lab.log_text("host")[host_mark:].splitlines())
                     if "research: spawn-horde:" in entry), text)
        if not checks.check("host spawns ambient Marauders", ok and "returned true" in line, line[-160:]):
            return
        shots = 0
        for step in range(30):
            time.sleep(3)
            # Run 20261214T235811: with the host beside the guest, five of six Marauders targeted the host
            # and none hurt the guest's stand-in. The host steps 70 m away so the stand-in is the near target.
            if step == 6:
                ok, text = lab.debug("host", "move-by", "70 0", timeout=40)
                checks.check("host moves 70 m away from the guest", ok, text)
            state = lab.snapshot("guest") or {}
            if shots < 2 and state.get("enemies", {}).get("replicas", 0) >= 2:
                lab.shot("guest", f"marauders-{shots}")
                lab.shot("host", f"marauders-{shots}")
                shots += 1
            health = state.get("health")
            if isinstance(health, (int, float)) and isinstance(start_health, (int, float)) and \
                    health <= start_health - 60:
                break
        lab.debug("guest", "god-on")
        host_log, guest_log = lab.log_text("host")[host_mark:], lab.log_text("guest")[guest_mark:]
        classes = sorted({m[1] for m in re.finditer(r"enemies: stand-in \d+ is a (\S+?)(?:_\d+)?$", guest_log, re.M)})
        checks.check("guest shows the Marauders as stand-ins", any("Marauder" in name for name in classes),
                     f"classes {', '.join(classes) or 'none'}")
        proxy = re.findall(r"partner stand-in took ([\d.]+) ([^;]*); (forwarded|not forwarded)", host_log)
        swings = re.findall(r"\(enemy \d+\) swung at the partner from \d+ cm; forwarded", host_log)
        hits = re.findall(r"enemies: partner enemy hit you for ([\d.]+)", guest_log)
        sent = [entry for entry in proxy if entry[2] == "forwarded"]
        kinds = sorted({f"{who} ({verdict})" for _, who, verdict in proxy})
        end_health = (lab.snapshot("guest") or {}).get("health")
        if proxy or swings:
            checks.check("Marauder attacks on the guest's stand-in reach the guest",
                         bool(hits) and len(hits) == len(sent) + len(swings),
                         f"{len(proxy)} health-loss events ({len(sent)} forwarded), {len(swings)} swings, "
                         f"{len(hits)} guest hits {sorted(set(hits))[:6]}; health {start_health} -> {end_health}; "
                         f"{kinds[:6]}")
        else:
            checks.skip("Marauder attacks on the guest's stand-in reach the guest",
                        "no Marauder hurt the guest's stand-in")
        faults = [entry for entry in (host_log + guest_log).splitlines() if "fault:" in entry]
        checks.check("no fault on either game", not faults, faults[0] if faults else "none")
        checks.check("guest stays connected", connected(lab.snapshot("guest") or {}), "")
    finally:
        lab.debug("host", "cleanup", timeout=40)
        lab.debug("host", "god-off")
        ok, text = lab.debug("host", "end", timeout=40)
        checks.check("host debug session ends and saving is restored", ok, text)
        if guest_debug:
            lab.debug("guest", "god-off")
            lab.debug("guest", "end", timeout=40)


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


def crowd_spawn_placement(readback: tuple[int, float, float, float] | None) -> bool:
    return bool(readback and readback[0] != 0x7fff and readback[1] > 500 and
                0 <= readback[2] <= 500 and 0 <= readback[3] <= 250)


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


def crowd_display_match(host_log: str, guest_log: str) -> tuple[int, int, float] | None:
    pattern = (r"horde-display: (source|replica) sequence=(\d+) handle=(\d+) "
               r"pos=(-?\d+) (-?\d+) (-?\d+)")

    def samples(text: str, kind: str) -> dict[int, dict[int, tuple[int, int, int]]]:
        result: dict[int, dict[int, tuple[int, int, int]]] = {}
        duplicates: set[int] = set()
        for match in re.finditer(pattern, text):
            if match[1] != kind:
                continue
            sequence, handle = int(match[2]), int(match[3])
            rows = result.setdefault(sequence, {})
            if handle in rows:
                duplicates.add(sequence)
            rows[handle] = tuple(map(int, match.group(4, 5, 6)))
        return {sequence: rows for sequence, rows in result.items() if sequence not in duplicates}

    source, displayed = samples(host_log, "source"), samples(guest_log, "replica")
    candidates = []
    for sequence in source.keys() & displayed.keys():
        common = source[sequence].keys() & displayed[sequence].keys()
        if common:
            worst = max(math.dist(source[sequence][handle], displayed[sequence][handle]) for handle in common)
            candidates.append((len(common), sequence, worst))
    return max(candidates, default=None, key=lambda item: (item[0], -item[2]))


def crowd_display_assets(host_log: str) -> list[tuple[str, str]]:
    return re.findall(r"research: crowd display assets mesh=(\S+) animation=(\S+)", host_log)


def crowd_display_assets_stable(before: str, during: str) -> tuple[bool, int]:
    previous, changes = crowd_display_assets(before), crowd_display_assets(during)
    if previous and all(asset != "unavailable" for asset in previous[-1]):
        changes.insert(0, previous[-1])
    return bool(changes) and all("unavailable" not in pair for pair in changes) and len(set(changes)) == 1, len(changes)


def scenario_horde_display(lab: Lab, checks: Checks) -> None:
    """Measure the experimental display stream without asserting combat or two-PC behavior."""
    if "Research.CrowdDisplay=1" not in EXTRA_CONFIG:
        checks.check("experimental crowd display enabled on both games", False,
                     "run with --config Research.CrowdDisplay=1")
        return
    if not start_host(lab, checks, save=LATE_SAVE) or not start_guest(lab, checks):
        return
    if not check_joined(lab, checks, "host", "guest", "horde display"):
        return
    host_debug = guest_debug = False
    try:
        host_debug, text = lab.debug("host", "begin")
        if not checks.check("host opens a debug session", host_debug, text):
            return
        guest_debug, text = lab.debug("guest", "begin")
        if not checks.check("guest opens a debug session", guest_debug, text):
            return
        for name in ("host", "guest"):
            ok, text = lab.debug(name, "god-on")
            if not checks.check(f"{name} enables god mode", ok, text):
                return
        host_mark, guest_mark = len(lab.log_text("host")), len(lab.log_text("guest"))
        first, _ = lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(3)
        second, _ = lab.debug("host", "wake-horde", "hibernate 60")
        time.sleep(12)
        lab.debug("host", "wake-horde", "members")
        host_count = crowd_member_count(lab.log_text("host")[host_mark:])
        checks.check("host wakes a 100+ natural horde", first and second and host_count >= 100,
                     f"{host_count} visible nearby crowd components")
        time.sleep(15)
        match = crowd_display_match(lab.log_text("host")[host_mark:], lab.log_text("guest")[guest_mark:])
        checks.check("100+ guest actor positions match host samples within 2 m",
                     match is not None and match[0] >= 100 and match[2] <= 200,
                     f"{match[0]} matched handles, sequence {match[1]}, maximum sample-relative error {match[2]:.1f} cm"
                     if match else "no matching source and replica samples")
        host_log = lab.log_text("host")
        stable, selections = crowd_display_assets_stable(host_log[:host_mark], host_log[host_mark:])
        checks.check("crowd mesh and animation remain stable", stable, f"{selections} asset selections recorded")
        for name in ("host", "guest"):
            checks.check(f"{name} horde screenshot captured", lab.shot(name, "horde-display"))
        checks.skip("horde animation and visibility", "screenshots require visual inspection")
        checks.skip("horde combat and unseen-enemy damage", "display-only experiment; no crowd hits are forwarded")
    finally:
        for name, opened in (("host", host_debug), ("guest", guest_debug)):
            if opened:
                lab.debug(name, "god-off")
                ok, text = lab.debug(name, "end", timeout=40)
                checks.check(f"{name} debug session ends and saving is restored", ok, text)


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
                poi_ok, poi_text = lab.debug("guest", "wake-horde", "poi-info")
                checks.check("guest inspects the local horde's POIs", poi_ok, poi_text)
                checks.skip("guest group-level POI steering is reversible and moves the crowd",
                            "disabled until controller state can be restored and verified")
                spawn_mark = len(lab.log_text("guest"))
                placed, text = lab.debug("guest", "wake-horde", "place-ground")
                checks.check("guest asks the manager to place a member on collision-supported ground", placed, text)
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
                        and spawn_readback[2] >= 0
                    )
                    detail = (
                        f"handle {spawn_readback[0]}, baseline {spawn_readback[1]:.0f} cm, "
                        f"API distance {spawn_readback[2]:.0f} cm, visible match {spawn_readback[3]:.0f} cm"
                        if spawned else "no new live member handle observed"
                    )
                    checks.check("manager spawn appears at the requested transform",
                                 crowd_spawn_placement(spawn_readback), detail)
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
            r"partner stand-in took [\d.]+[^;]*; not forwarded \(no streamed enemy targeting it\)", host_probe_log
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
    "shutdown": scenario_shutdown,
    "horde": scenario_horde,
    "horde-display": scenario_horde_display,
    "horde-pawns": scenario_horde_pawns,
    "marauders": scenario_marauders,
    "standin": scenario_standin,
    "pool-enemies": scenario_pool_enemies,
    "pair": scenario_pair,
    "passenger-pair": scenario_passenger_pair,
    "steam-pair": scenario_steam_pair,
    "native-readiness": scenario_native_readiness,
    "native-listener": scenario_native_listener,
    "native-listener-drops": scenario_native_listener_drops,
    "native-join": scenario_native_join,
    "native-combat": scenario_native_combat,
    "native-presentation": scenario_native_presentation,
    "native-loading-trace": scenario_native_loading_trace,
    "native-loading-suppress": scenario_native_loading_suppress,
    "native-disconnect-cleanup": scenario_native_disconnect_cleanup,
    "saveguard": scenario_saveguard,
    "guard-burst": scenario_guard_burst,
    "guard-filesystem": scenario_guard_filesystem,
    "guard-adopt-filesystem": scenario_guard_adopt_filesystem,
    "guard-adopt-hotjoin": scenario_guard_adopt_hotjoin,
    "guard-adopt-solo": scenario_guard_adopt_solo,
    "guard-join-solo": scenario_guard_join_solo,
    "guard-join-divergent": scenario_guard_join_divergent,
    "save-recovery": scenario_save_recovery,
    "save-recovery-autolan": scenario_save_recovery_autolan,
    "story": scenario_story,
    "catchup": scenario_catchup,
    "midjoin": scenario_midjoin,
    "dropinout": scenario_dropinout,
    "coop": scenario_coop,
    "objective-text": scenario_objective_text,
    "job-recon": scenario_job_recon,
    "ambush-camp": scenario_ambush_camp,
    "tutorial-census": scenario_tutorial_census,
    "tutorial-display": scenario_tutorial_display,
    "tutorial-pair": scenario_tutorial_pair,
    "tutorial-simple-pair": scenario_tutorial_simple_pair,
    "tutorial-trace": scenario_tutorial_trace,
    "replica-rebuild": scenario_replica_rebuild,
    "edges": scenario_edges,
    "edges-late": scenario_edges_late,
    "travel": scenario_travel,
    "sleep": scenario_sleep,
}


def over_steam(scenario: Callable[[Lab, Checks], None]) -> Callable[[Lab, Checks], None]:
    def run_over_steam(lab: Lab, checks: Checks) -> None:
        lab.transport = "steam"
        scenario(lab, checks)
    run_over_steam.__doc__ = f"Over Steam between two accounts: {(scenario.__doc__ or '').strip()}"
    return run_over_steam


SCENARIOS.update({f"steam-{key}": over_steam(SCENARIOS[key]) for key in
                  ("dropinout", "catchup", "midjoin", "coop", "tutorial-pair", "tutorial-simple-pair")})


def run(name: str, asi: Path, archive: Path) -> int:
    out = archive / f"{name}-{time.strftime('%Y%m%dT%H%M%S')}"
    lab, checks = Lab(out, asi), Checks(strict_shutdown=name == "shutdown")
    (archive / "latest").write_text(str(out) + "\n", encoding="utf-8")
    base_saves = BASE / SAVED
    before = hash_tree(base_saves)
    lab.base_hashes = before
    lab.record_baselines()
    started = time.time()
    preflight_blocked = False
    try:
        if not base_saves.is_dir():
            raise RuntimeError("base copy save directory is missing")
        if not any(Path(path).suffix.lower() == ".sav" for path in before):
            raise RuntimeError("base copy save directory contains no saves")
        idle, detail = lab_idle()
        if idle:
            SCENARIOS[name](lab, checks)
        else:
            preflight_blocked = True
            checks.skip("lab preflight", detail)
    except Exception as error:  # a crashed scenario must still archive and clean up
        checks.check("scenario completes without errors", False, repr(error))
    finally:
        for instance in lab.instances:
            try:
                log = (lab.win64(instance) / "TheysGone.log").read_text(encoding="utf-8", errors="replace")
            except OSError as error:
                checks.skip(f"{instance} gameplay exception log readable", str(error))
                continue
            fault = next((line for line in log.splitlines() if "fault: exception " in line), "")
            if fault:
                checks.check(f"{instance} recorded no gameplay exception", False, fault)
        stopped = lab.stop_all(checks)
        crashed = set()
        if lab.instances:
            time.sleep(5)
        for instance in lab.instances:
            records, detail = game_coredumps(instance, started)
            code, evidence = game_exit_report(instance, started)
            check_name = f"{instance} clean shutdown"
            if records:
                crashed.add(instance)
                reason = "; ".join(f"OS recorded PID {pid}, signal {sig} on thread {thread or '?'}"
                                   for pid, sig, thread in records)
                if detail:
                    reason += f"; additional journal errors: {detail}"
                if code is not None:
                    reason += f"; {evidence}"
                if (not detail and code in (None, 0)
                        and all((sig, thread) == KNOWN_SHUTDOWN_CRASH for _, sig, thread in records)):
                    checks.known(check_name, f"{reason}; matches the known lab shutdown crash, clone retained")
                else:
                    checks.check(check_name, False, reason, kind="shutdown")
            elif code is not None and code != 0:
                crashed.add(instance)
                checks.check(check_name, False, evidence, kind="shutdown")
            else:
                reason = "clean process exit is not verified"
                reason += f"; {evidence}"
                if code == 0:
                    reason += "; Windows zero exit does not rule out a native teardown crash"
                if detail:
                    reason += f"; {detail}"
                else:
                    reason += "; no OS crash record found"
                checks.skip(check_name, reason, kind="shutdown")
        for instance, hashes in lab.guarded.items():
            label = f"{instance}'s own saves unchanged after exit"
            changes = lab.observe_saves(instance, label, hashes)
            allowed = [change for change in changes if Path(change).name in lab.guarded_allow.get(instance, ())]
            unexpected = [change for change in changes if change not in allowed]
            if allowed:
                print(f"INFO {label}: allowed changes {', '.join(allowed)}", flush=True)
            if unexpected or stopped.get(instance):
                checks.check(label, not unexpected, ", ".join(unexpected[:5]))
            else:
                checks.skip(label, "game exit or lab cleanup was not verified")
        lab.archive_and_retain(stopped, checks, crashed)
        changes = tree_changes(before, hash_tree(base_saves))
        base_check = ("base copy saves unchanged (no scenario games started)" if preflight_blocked
                      else "base copy saves unchanged after exit")
        if not base_saves.is_dir():
            checks.check("base copy save directory exists", False)
        elif changes or all(stopped.values()):
            checks.check(base_check, not changes, ", ".join(changes[:5]))
        else:
            checks.skip(base_check, "at least one game exit or lab cleanup was not verified")
        lab.commands.close()
    verdict = checks.verdict()
    gameplay, shutdown = checks.gameplay_verdict(), checks.shutdown_verdict()
    (out / "results.json").write_text(json.dumps({
        "scenario": name, "verdict": verdict, "gameplay": gameplay, "shutdown": shutdown,
        "asi_sha256": hashlib.sha256(asi.read_bytes()).hexdigest(),
        "started": started, "seconds": round(time.time() - started),
        "checks": [vars(item) for item in checks.items]}, indent=2) + "\n", encoding="utf-8")
    print(f"{verdict}: {name} (gameplay {gameplay}, shutdown {shutdown}) ({out})", flush=True)
    return {"PASS": 0, "FAIL": 1}.get(verdict, 2)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("list")
    sub.add_parser("preflight")
    runner = sub.add_parser("run")
    runner.add_argument("scenario", choices=sorted(SCENARIOS))
    runner.add_argument("--asi", type=Path, required=True)
    runner.add_argument("--archive", type=Path, default=LAB / "archive")
    args = parser.parse_args(argv)
    if args.command == "list":
        for key, function in SCENARIOS.items():
            print(f"{key:12} {(function.__doc__ or '').strip()}")
        return 0
    if args.command == "preflight":
        idle, detail = lab_idle()
        print(f"{'IDLE' if idle else 'BLOCKED'}: {detail}")
        return 0 if idle else 2
    if not args.asi.is_file():
        parser.error(f"no file {args.asi}")
    return run(args.scenario, args.asi.resolve(), args.archive)


if __name__ == "__main__":
    sys.exit(main())
