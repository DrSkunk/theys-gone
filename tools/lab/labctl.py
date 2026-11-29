#!/usr/bin/env python3
"""Drives the one-PC lab on a remote Linux PC over SSH from the development machine.

The SSH command comes from THEYS_GONE_LAB_SSH (default "ssh"); THEYS_GONE_LAB_HOST names the host
(omit it when the SSH command is a wrapper that already targets the lab PC). Files travel through the
SSH connection's stdin and stdout, so nothing but ssh, tar and Python is needed on either side.

  labctl.py sync                         copy lab.sh, scenario.py and debug_control.py to the lab PC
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
          "debug_control.py": "tools/debug_control.py"}


def ssh_command() -> list[str]:
    command = shlex.split(os.environ.get("THEYS_GONE_LAB_SSH", "ssh"))
    host = os.environ.get("THEYS_GONE_LAB_HOST", "")
    return command + ([host] if host else [])


def remote(script: str, *, data: bytes | None = None, capture: bool = False,
           check: bool = True) -> subprocess.CompletedProcess:
    """Runs a bash script on the lab PC; `data` becomes its stdin."""
    return subprocess.run(ssh_command() + [f"bash -lc {shlex.quote(script)}"], input=data,
                          capture_output=capture, check=check)


def upload(files: dict[str, bytes]) -> None:
    """Writes files (paths relative to the tools directory) on the lab PC through one tar stream."""
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w") as archive:
        for name, content in files.items():
            info = tarfile.TarInfo(name)
            info.size, info.mode, info.mtime = len(content), 0o755, int(time.time())
            archive.addfile(info, io.BytesIO(content))
    remote(f"mkdir -p {TOOLS} && tar -xf - -C {TOOLS}", data=buffer.getvalue())


def cmd_sync(_args) -> None:
    upload({target: (REPO / source).read_bytes() for target, source in SYNCED.items()})
    print(f"synced {', '.join(SYNCED)}")


def cmd_run(args) -> None:
    if args.build:
        subprocess.run(["make", "-C", str(REPO), "build"], check=True)
    asi = Path(args.asi)
    files = {target: (REPO / source).read_bytes() for target, source in SYNCED.items()}
    files["TheysGone-current.asi"] = asi.read_bytes()
    upload(files)
    out = f"$HOME/TheysGone-lab/scenario-{args.scenario}.out"
    config = f"-E THEYS_GONE_LAB_CONFIG={shlex.quote(' '.join(args.config))} " if args.config else ""
    remote(f"systemctl --user reset-failed {UNIT} 2>/dev/null; "
           f"systemctl --user is-active --quiet {UNIT} && {{ echo 'a scenario is already running' >&2; exit 1; }}; "
           f"systemd-run --user --unit={UNIT} --collect {config}-p StandardOutput=truncate:{out} "
           f"-p StandardError=append:{out} python3 {TOOLS}/lab/scenario.py run {shlex.quote(args.scenario)} "
           f"--asi {TOOLS}/TheysGone-current.asi && echo started {args.scenario}: {out}")


def cmd_status(_args) -> None:
    remote(f"systemctl --user is-active {UNIT} || true; tail -n 30 $(ls -t ~/TheysGone-lab/scenario-*.out | head -1)",
           check=False)


def cmd_wait(args) -> None:
    deadline = time.monotonic() + args.timeout
    seen = 0
    while True:
        result = remote(f"systemctl --user is-active --quiet {UNIT}; echo $?; "
                        f"cat $(ls -t ~/TheysGone-lab/scenario-*.out | head -1)", capture=True, check=False)
        head, _, body = result.stdout.decode(errors="replace").partition("\n")
        lines = body.splitlines()
        for line in lines[seen:]:
            print(line, flush=True)
        seen = len(lines)
        if head.strip() != "0":
            return
        if time.monotonic() >= deadline:
            sys.exit("still running")
        time.sleep(20)


def cmd_fetch(args) -> None:
    run = args.run or remote(f"cat {ARCHIVE}/latest", capture=True).stdout.decode().strip()
    run = run if run.startswith("/") else f"{ARCHIVE}/{run}"
    dest = Path(args.dest)
    dest.mkdir(parents=True, exist_ok=True)
    data = remote(f"tar -cf - -C {shlex.quote(os.path.dirname(run))} {shlex.quote(os.path.basename(run))}",
                  capture=True).stdout
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        archive.extractall(dest, filter="data")
    print(dest / os.path.basename(run))


def cmd_lab(args) -> None:
    sys.exit(remote(f"{TOOLS}/lab/lab.sh {shlex.join(args.args)}", check=False).returncode)


def cmd_shot(args) -> None:
    remote(f"{TOOLS}/lab/lab.sh shot {shlex.quote(args.instance)} /tmp/labctl-shot.png >/dev/null")
    Path(args.out).write_bytes(remote("cat /tmp/labctl-shot.png && rm -f /tmp/labctl-shot.png", capture=True).stdout)
    print(args.out)


def cmd_snapshot(args) -> None:
    name = shlex.quote(args.instance)
    remote(f"{TOOLS}/lab/lab.sh debug {name} snapshot >/dev/null && "
           f"cat ~/TheysGone-lab/{name}/game/BendGame/Binaries/Win64/TheysGone-snapshot.json")


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("sync")
    run = sub.add_parser("run")
    run.add_argument("scenario")
    run.add_argument("--asi", default=str(REPO / "package" / "TheysGone.asi"))
    run.add_argument("--build", action="store_true", help="make build first")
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
