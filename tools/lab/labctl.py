#!/usr/bin/env python3
"""Drives the one-PC lab on a remote Linux PC over SSH from the development machine.

The SSH command comes from THEYS_GONE_LAB_SSH (default "ssh"); THEYS_GONE_LAB_HOST names the host
(omit it when the SSH command is a wrapper that already targets the lab PC). Files travel through the
SSH connection's stdin and stdout. See the lab README for the remote host's requirements.

  labctl.py sync                         copy lab scripts, debug_control.py and fake_peer.py to the lab PC
  labctl.py preflight                    check for running games or lab services
  labctl.py run <scenario> [--asi F]     sync, upload the build and start the scenario as a user unit
  labctl.py status | wait [--timeout S]  the running scenario's progress
  labctl.py fetch [--dest DIR] [RUN]     copy an archived run (default: the latest) here
  labctl.py lab <lab.sh args...>         run lab.sh on the lab PC
  labctl.py shot <instance> <out.png>    screenshot an instance into a local file
  labctl.py snapshot <instance>          print an instance's state JSON
"""
from __future__ import annotations

import argparse
import io
import os
import re
import shlex
import subprocess
import sys
import tarfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TOOLS = "~/TheysGone-lab-tools"
ARCHIVE = "~/TheysGone-lab/archive"
UNIT = "theys-gone-scenario"
SYNCED = {"lab/lab.sh": "tools/lab/lab.sh", "lab/scenario.py": "tools/lab/scenario.py",
          "debug_control.py": "tools/debug_control.py", "fake_peer.py": "tools/fake_peer.py"}


def ssh_command() -> list[str]:
    command = shlex.split(os.environ.get("THEYS_GONE_LAB_SSH", "ssh"))
    host = os.environ.get("THEYS_GONE_LAB_HOST", "")
    return command + ([host] if host else [])


def remote(script: str, *, data: bytes | None = None, capture: bool = False,
           check: bool = True) -> subprocess.CompletedProcess:
    """Runs a bash script on the lab PC; `data` becomes its stdin."""
    return subprocess.run(ssh_command() + [f"bash -lc {shlex.quote(script)}"], input=data,
                          capture_output=capture, check=check)


def upload(files: dict[str, bytes], *, after: str = "") -> None:
    """Deploys tools only while no scenario is active, then optionally starts one under the same lock."""
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w") as archive:
        for name, content in files.items():
            info = tarfile.TarInfo(name)
            info.size, info.mode, info.mtime = len(content), 0o755, int(time.time())
            archive.addfile(info, io.BytesIO(content))
    script = (f"set -eu; tools={TOOLS}; mkdir -p \"$tools\"; "
              "exec 9>\"$tools/.deploy.lock\"; "
              "command -v flock >/dev/null || { echo 'flock is required' >&2; exit 1; }; "
              "flock -n 9 || { echo 'a lab deployment is already running' >&2; exit 1; }; "
              f"state=$(systemctl --user show {UNIT} --property=ActiveState --value) || "
              "{ echo 'cannot check the scenario service' >&2; exit 1; }; "
              "case \"$state\" in inactive|failed) ;; "
              "active|activating|deactivating|reloading|refreshing) "
              "echo 'a scenario is already running' >&2; exit 1 ;; "
              "*) echo \"unknown scenario service state: $state\" >&2; exit 1 ;; esac; "
              "tar -xf - -C \"$tools\"")
    if after:
        script += f"; {after}"
    remote(script, data=buffer.getvalue())


def cmd_sync(_args) -> None:
    upload({target: (REPO / source).read_bytes() for target, source in SYNCED.items()})
    print(f"synced {', '.join(SYNCED)}")


def cmd_preflight(_args) -> None:
    sys.exit(remote(f"python3 {TOOLS}/lab/scenario.py preflight", check=False).returncode)


def cmd_run(args) -> None:
    name = scenario_name(args.scenario)
    if args.build:
        subprocess.run(["make", "-C", str(REPO), "build"], check=True)
    asi = Path(args.asi)
    files = {target: (REPO / source).read_bytes() for target, source in SYNCED.items()}
    files["TheysGone-current.asi"] = asi.read_bytes()
    supervisor = ""
    if args.exit_supervisor:
        files["lab/exit-supervisor.exe"] = args.exit_supervisor.read_bytes()
        supervisor = '-E THEYS_GONE_LAB_EXIT_SUPERVISOR="$tools/lab/exit-supervisor.exe" '
    out = f'"$HOME/TheysGone-lab/scenario-{name}.out"'
    config = f"-E THEYS_GONE_LAB_CONFIG={shlex.quote(' '.join(args.config))} " if args.config else ""
    launch = (f"python3 {TOOLS}/lab/scenario.py preflight; "
              f"systemctl --user reset-failed {UNIT} 2>/dev/null || true; "
              f"systemd-run --user --unit={UNIT} --collect {config}{supervisor}-p StandardOutput=truncate:{out} "
              f"-p StandardError=append:{out} python3 {TOOLS}/lab/scenario.py run {shlex.quote(name)} "
              f"--asi {TOOLS}/TheysGone-current.asi; echo started {shlex.quote(name)}: {out}")
    try:
        upload(files, after=launch)
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)


def scenario_name(value: str) -> str:
    if not re.fullmatch(r"[a-z][a-z0-9-]{0,31}", value):
        raise argparse.ArgumentTypeError("scenario names use lowercase letters, digits and dashes")
    return value


def cmd_status(_args) -> None:
    script = (f"set -eu; state=$(systemctl --user show {UNIT} --property=ActiveState --value); "
              "case \"$state\" in active|activating|deactivating|reloading|refreshing|inactive|failed) ;; "
              "*) echo \"cannot determine scenario state: $state\" >&2; exit 1 ;; esac; "
              "printf '%s\\n' \"$state\"; "
              "out=$(ls -t \"$HOME\"/TheysGone-lab/scenario-*.out 2>/dev/null | head -1); "
              "[ -n \"$out\" ] || { echo 'no scenario output found' >&2; exit 1; }; "
              "tail -n 30 -- \"$out\"")
    sys.exit(remote(script, check=False).returncode)


def cmd_wait(args) -> None:
    deadline = time.monotonic() + args.timeout
    seen = 0
    while True:
        script = (f"set -eu; state=$(systemctl --user show {UNIT} --property=ActiveState --value); "
                  "printf '%s\\n' \"$state\"; "
                  "out=$(ls -t \"$HOME\"/TheysGone-lab/scenario-*.out 2>/dev/null | head -1); "
                  "[ -n \"$out\" ] || { echo 'no scenario output found' >&2; exit 1; }; "
                  "cat -- \"$out\"")
        try:
            result = remote(script, capture=True)
        except subprocess.CalledProcessError as error:
            detail = (error.stderr or b"").decode(errors="replace").strip()
            sys.exit(f"cannot read scenario state: {detail or f'SSH exited {error.returncode}'}")
        head, separator, body = result.stdout.decode(errors="replace").partition("\n")
        state = head.strip()
        if not separator or state not in ("active", "activating", "deactivating", "reloading",
                                           "refreshing", "inactive", "failed"):
            sys.exit(f"cannot determine scenario state: {state!r}")
        lines = body.splitlines()
        for line in lines[seen:]:
            print(line, flush=True)
        seen = len(lines)
        if state in ("inactive", "failed"):
            verdict = re.fullmatch(r"(PASS|FAIL|INCOMPLETE): [a-z][a-z0-9-]* \(.+\)", lines[-1]) if lines else None
            if not verdict:
                sys.exit("scenario stopped without a final verdict")
            if verdict[1] == "FAIL":
                sys.exit(1)
            if verdict[1] == "INCOMPLETE":
                sys.exit(2)
            if state == "failed":
                sys.exit("scenario service failed after reporting PASS")
            return
        if time.monotonic() >= deadline:
            sys.exit("still running")
        time.sleep(20)


def cmd_fetch(args) -> None:
    run = args.run or remote(f"cat {ARCHIVE}/latest", capture=True).stdout.decode().strip()
    directory, name = os.path.split(run)
    if name in ("", ".", ".."):
        sys.exit("invalid archived run")
    directory = (shlex.quote(directory) if run.startswith("/") else
                 f"{ARCHIVE}/{shlex.quote(directory or '.')}")
    dest = Path(args.dest)
    dest.mkdir(parents=True, exist_ok=True)
    data = remote(f"tar -cf - -C {directory} -- {shlex.quote(name)}", capture=True).stdout
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        archive.extractall(dest, filter="data")
    print(dest / name)


def cmd_lab(args) -> None:
    sys.exit(remote(f"{TOOLS}/lab/lab.sh {shlex.join(args.args)}", check=False).returncode)


def cmd_shot(args) -> None:
    script = ("shot=$(mktemp -t theys-gone-lab-shot.XXXXXXXX) || exit 1; "
              "trap 'rm -f -- \"$shot\"' EXIT; "
              f"{TOOLS}/lab/lab.sh shot {shlex.quote(args.instance)} \"$shot\" >/dev/null && cat \"$shot\"")
    Path(args.out).write_bytes(remote(script, capture=True).stdout)
    print(args.out)


def cmd_snapshot(args) -> None:
    name = shlex.quote(args.instance)
    remote(f"{TOOLS}/lab/lab.sh debug {name} snapshot >/dev/null && "
           f"cat ~/TheysGone-lab/{name}/game/BendGame/Binaries/Win64/TheysGone-snapshot.json")


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("sync")
    sub.add_parser("preflight")
    run = sub.add_parser("run")
    run.add_argument("scenario", type=scenario_name)
    run.add_argument("--asi", default=str(REPO / "package" / "TheysGone.asi"))
    run.add_argument("--build", action="store_true", help="make build first")
    run.add_argument("--exit-supervisor", type=Path,
                     help="opt-in Windows exit supervisor built by make lab-exit-supervisor-build")
    run.add_argument("--config", nargs="*", default=[], metavar="KEY=VALUE",
                     help="extra TheysGone.ini keys for every instance (THEYS_GONE_LAB_CONFIG)")
    sub.add_parser("status")
    wait = sub.add_parser("wait")
    wait.add_argument("--timeout", type=float, default=3600)
    fetch = sub.add_parser("fetch")
    fetch.add_argument("run", nargs="?")
    fetch.add_argument("--dest", default="lab-runs")
    lab = sub.add_parser("lab")
    lab.add_argument("args", nargs=argparse.REMAINDER)
    shot = sub.add_parser("shot")
    shot.add_argument("instance")
    shot.add_argument("out")
    snap = sub.add_parser("snapshot")
    snap.add_argument("instance")
    args = parser.parse_args(argv)
    globals()[f"cmd_{args.command}"](args)


if __name__ == "__main__":
    main()
