import argparse
import importlib.util
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

spec = importlib.util.spec_from_file_location("scenario", Path(__file__).parent / "lab" / "scenario.py")
scenario = importlib.util.module_from_spec(spec)
# Python 3.12 dataclasses resolve string annotations through sys.modules.
sys.modules[spec.name] = scenario
spec.loader.exec_module(scenario)
labctl_spec = importlib.util.spec_from_file_location("labctl", Path(__file__).parent / "lab" / "labctl.py")
labctl = importlib.util.module_from_spec(labctl_spec)
sys.modules[labctl_spec.name] = labctl
labctl_spec.loader.exec_module(labctl)


class VerdictTests(unittest.TestCase):
    def test_skip_or_no_checks_is_not_a_pass(self):
        checks = scenario.Checks()
        self.assertEqual(checks.verdict(), "INCOMPLETE")
        checks.check("ran", True)
        self.assertEqual(checks.verdict(), "PASS")
        checks.skip("never ran", "no partner")
        self.assertEqual(checks.verdict(), "INCOMPLETE")
        checks.check("broke", False)
        self.assertEqual(checks.verdict(), "FAIL")

    def test_shutdown_is_scored_separately_from_gameplay(self):
        checks = scenario.Checks()
        checks.check("gameplay", True)
        checks.known("host clean shutdown", "SIGSEGV on IPC:CSteamEngin")
        checks.skip("host clone destroyed", "retained", kind="shutdown")
        self.assertEqual((checks.verdict(), checks.gameplay_verdict(), checks.shutdown_verdict()),
                         ("PASS", "PASS", "KNOWN"))
        checks.check("guest clean shutdown", False, "signal 6", kind="shutdown")
        self.assertEqual((checks.verdict(), checks.shutdown_verdict()), ("FAIL", "FAIL"))

    def test_real_gameplay_failure_still_fails_beside_a_known_crash(self):
        checks = scenario.Checks()
        checks.check("guest sees host", False)
        checks.known("host clean shutdown", "SIGSEGV on IPC:CSteamEngin")
        self.assertEqual(checks.verdict(), "FAIL")

    def test_shutdown_scenario_fails_on_a_known_crash(self):
        checks = scenario.Checks(strict_shutdown=True)
        checks.check("game reaches its native title", True)
        checks.skip("shutdown clean shutdown", "unverified", kind="shutdown")
        self.assertEqual(checks.verdict(), "INCOMPLETE")
        checks.known("shutdown clean shutdown", "SIGSEGV on IPC:CSteamEngin")
        self.assertEqual(checks.verdict(), "FAIL")


class CompanionResourceTraceTests(unittest.TestCase):
    def test_trace_checks_require_ownership_and_component_records_when_enabled(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "logged r.SkinCaching=0")
        lab.log_text.return_value = (
            "research: companion-resource entity=1 stage=resolve asset-owner=asset async-global=idle gpu-ready=unknown\n"
            "research: companion-resource entity=1 stage=component component-owner=component "
            "asset-loaded=yes assigned-asset=yes component-vtable-rva=0x4000000 set-mesh-virtual-rva=0x27f88f0 "
            "async-global=idle gpu-ready=unknown\n"
        )
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        lab.debug.assert_called_once_with("guest", "skin-cache-state")
        self.assertEqual([item.state for item in checks.items], ["PASS", "PASS", "PASS", "PASS", "PASS", "PASS", "PASS"])

    def test_trace_check_fails_if_resource_readiness_is_mislabeled(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "logged r.SkinCaching=0")
        lab.log_text.return_value = (
            "research: companion-resource entity=1 stage=resolve asset-owner=asset "
            "async-global=idle gpu-ready=ready\n"
            "research: companion-resource entity=1 stage=component component-owner=component "
            "asset-loaded=yes assigned-asset=yes component-vtable-rva=0x4000000 set-mesh-virtual-rva=0x27f88f0 "
            "async-global=idle gpu-ready=ready\n"
        )
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        self.assertEqual([item.state for item in checks.items], ["PASS", "PASS", "PASS", "PASS", "PASS", "FAIL", "PASS"])

    def test_trace_check_fails_when_set_mesh_target_is_missing(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "logged r.SkinCaching=0")
        lab.log_text.return_value = (
            "research: companion-resource entity=1 stage=resolve asset-owner=asset "
            "async-global=idle gpu-ready=unknown\n"
            "research: companion-resource entity=1 stage=component component-owner=component "
            "asset-loaded=yes assigned-asset=yes component-vtable-rva=0x4000000 async-global=idle gpu-ready=unknown\n"
        )
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        self.assertEqual([item.state for item in checks.items], ["PASS", "PASS", "PASS", "FAIL", "PASS", "PASS", "PASS"])

    def test_trace_check_fails_when_component_vtable_is_missing_or_unusable(self):
        for vtable in ("", "component-vtable-rva=unavailable", "component-vtable-rva=outside-exe",
                       "component-vtable-rva=0x"):
            with self.subTest(vtable=vtable):
                lab = mock.Mock()
                lab.debug.return_value = (True, "logged r.SkinCaching=0")
                lab.log_text.return_value = (
                    "research: companion-resource stage=resolve asset-owner=asset async-global=idle gpu-ready=unknown\n"
                    "research: companion-resource stage=component component-owner=component "
                    f"asset-loaded=yes assigned-asset=yes {vtable} set-mesh-virtual-rva=0x27f88f0 "
                    "async-global=idle gpu-ready=unknown\n"
                )
                checks = scenario.Checks()
                with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
                    scenario.check_companion_resource_trace(lab, checks)
                self.assertEqual([item.state for item in checks.items], ["PASS", "PASS", "PASS", "PASS", "FAIL", "PASS", "PASS"])

    def test_trace_check_fails_when_no_companion_records_were_captured(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "logged r.SkinCaching=0")
        lab.log_text.return_value = ""
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        self.assertEqual([item.state for item in checks.items], ["PASS", "FAIL", "FAIL", "FAIL", "FAIL", "FAIL", "FAIL"])

    def test_trace_check_fails_when_a_mesh_was_assigned_before_post_load(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "logged r.SkinCaching=0")
        lab.log_text.return_value = (
            "research: companion-resource entity=1 stage=loading asset-loaded=no asset-owner=asset "
            "async-global=active gpu-ready=unknown\n"
            "research: companion-resource entity=1 stage=component component-owner=component "
            "asset-loaded=no assigned-asset=yes component-vtable-rva=0x4000000 set-mesh-virtual-rva=0x27f88f0 "
            "async-global=active gpu-ready=unknown\n"
        )
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        self.assertEqual(checks.items[-1].state, "FAIL")

    def test_trace_check_fails_if_skin_cache_state_cannot_be_read(self):
        lab = mock.Mock()
        lab.debug.return_value = (False, "r.SkinCaching storage is unreadable")
        lab.log_text.return_value = (
            "research: companion-resource entity=1 stage=resolve asset-owner=asset async-global=idle gpu-ready=unknown\n"
            "research: companion-resource entity=1 stage=component component-owner=component "
            "asset-loaded=yes assigned-asset=yes component-vtable-rva=0x4000000 set-mesh-virtual-rva=0x27f88f0 "
            "async-global=idle gpu-ready=unknown\n"
        )
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
            scenario.check_companion_resource_trace(lab, checks)
        self.assertEqual(checks.items[0].state, "FAIL")

    def test_trace_check_is_inactive_without_opt_in(self):
        lab = mock.Mock()
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=0"]):
            scenario.check_companion_resource_trace(lab, checks)
        lab.debug.assert_not_called()
        lab.log_text.assert_not_called()
        self.assertEqual(checks.items, [])

    def test_reflection_dump_is_generated_and_archived_when_enabled(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            win64 = root / "win64"
            out = root / "out"
            win64.mkdir()
            out.mkdir()
            (win64 / "TheysGone-reflection.txt").write_text(
                "CLASS Class /Script/Engine.SkeletalMesh\nCLASS Class /Script/Engine.SkeletalMeshComponent\n",
                encoding="utf-8",
            )
            lab = mock.Mock()
            lab.debug.return_value = (True, "2 classes")
            lab.win64.return_value = win64
            lab.out = out
            checks = scenario.Checks()
            with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
                scenario.capture_companion_reflection_dump(lab, checks)
            lab.debug.assert_called_once_with("guest", "dump-reflection", timeout=60)
            self.assertEqual([item.state for item in checks.items], ["PASS", "PASS"])
            self.assertTrue((out / "guest-reflection.txt").is_file())
            self.assertEqual(
                (out / "guest-reflection.txt").read_text(encoding="utf-8"),
                (win64 / "TheysGone-reflection.txt").read_text(encoding="utf-8"),
            )

    def test_reflection_dump_reports_missing_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            win64 = root / "win64"
            out = root / "out"
            win64.mkdir()
            out.mkdir()
            lab = mock.Mock()
            lab.debug.return_value = (True, "2 classes")
            lab.win64.return_value = win64
            lab.out = out
            checks = scenario.Checks()
            with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=1"]):
                scenario.capture_companion_reflection_dump(lab, checks)
            self.assertEqual([item.state for item in checks.items], ["PASS", "FAIL"])
            self.assertFalse((out / "guest-reflection.txt").exists())

    def test_reflection_dump_is_inactive_without_opt_in(self):
        lab = mock.Mock()
        checks = scenario.Checks()
        with mock.patch.object(scenario, "EXTRA_CONFIG", ["Research.CompanionResourceTrace=0"]):
            scenario.capture_companion_reflection_dump(lab, checks)
        lab.debug.assert_not_called()
        self.assertEqual(checks.items, [])


class CrashRecordTests(unittest.TestCase):
    def test_reads_matching_crash_records_without_claiming_clean_exit(self):
        response = subprocess.CompletedProcess(
            [], 0, stdout='{"COREDUMP_PID":"6532","COREDUMP_SIGNAL":"11","COREDUMP_TIMESTAMP":"1235000000",'
                   '"COREDUMP_THREAD_NAME":"IPC:CSteamEngin"}\n',
            stderr=""
        )
        with mock.patch.object(scenario.subprocess, "run", return_value=response) as run:
            records, detail = scenario.game_coredumps("host", 1234.5)
        self.assertEqual(records, [(6532, 11, "IPC:CSteamEngin")])
        self.assertEqual(detail, "")
        args = run.call_args.args[0]
        self.assertIn("--boot", args)
        self.assertIn("--since=@1234", args)
        self.assertIn("COREDUMP_COMM=DaysGone.exe", args)
        self.assertIn("COREDUMP_USER_UNIT=theys-gone-lab-host.service", args)

    def test_missing_unavailable_or_malformed_crash_records_are_not_clean_exit_proof(self):
        responses = [
            subprocess.CompletedProcess([], 0, stdout="", stderr=""),
            subprocess.CompletedProcess([], 1, stdout="", stderr="journal unavailable"),
            subprocess.CompletedProcess([], 0, stdout='{"COREDUMP_PID":"6532"}\n', stderr=""),
        ]
        with mock.patch.object(scenario.subprocess, "run", side_effect=responses):
            self.assertEqual(scenario.game_coredumps("host", 1), ([], ""))
            for _ in range(2):
                records, detail = scenario.game_coredumps("host", 1)
                self.assertIsNone(records)
                self.assertTrue(detail)

    def test_report_for_crash_before_run_started_is_ignored(self):
        response = subprocess.CompletedProcess(
            [], 0, stdout='{"COREDUMP_PID":"99","COREDUMP_SIGNAL":"11","COREDUMP_TIMESTAMP":"1233000000"}\n',
            stderr=""
        )
        with mock.patch.object(scenario.subprocess, "run", return_value=response):
            self.assertEqual(scenario.game_coredumps("host", 1234.5), ([], ""))

    def test_bad_record_does_not_hide_a_reported_crash(self):
        response = subprocess.CompletedProcess(
            [], 1,
            stdout='not json\n{"COREDUMP_PID":"6532","COREDUMP_SIGNAL":"11","COREDUMP_TIMESTAMP":"2000000"}\n',
            stderr="error"
        )
        with mock.patch.object(scenario.subprocess, "run", return_value=response):
            records, detail = scenario.game_coredumps("host", 1)
        self.assertEqual(records, [(6532, 11, "")])
        self.assertTrue(detail)


class ExitReportTests(unittest.TestCase):
    def test_only_complete_fresh_matching_reports_prove_an_exit(self):
        token = "12345678-1234-1234-1234-123456789abc"
        with tempfile.TemporaryDirectory() as temp, mock.patch.object(scenario, "LAB", Path(temp)):
            directory = Path(temp) / "host"
            directory.mkdir()
            token_path = directory / "exit-token"
            report_path = directory / f"exit-{token}.txt"
            self.assertIsNone(scenario.game_exit_report("host", 0)[0])
            token_path.write_text(token + "\n", encoding="ascii")
            for content, expected in (
                (f"theys-gone-exit-v1 {token} 123 0\n", 0),
                (f"theys-gone-exit-v1 {token} 123 3221225477\n", 3221225477),
                (f"theys-gone-exit-v1 {token} 123 0", None),
                ("theys-gone-exit-v1 wrong-token 123 0\n", None),
                (f"theys-gone-exit-v1 {token} 0 0\n", None),
                (f"theys-gone-exit-v1 {token} 123 4294967296\n", None),
                (f"theys-gone-exit-v1 {token} 123 " + "9" * 5000 + "\n", None),
            ):
                with self.subTest(content=content[:100]):
                    report_path.write_text(content, encoding="ascii")
                    code, detail = scenario.game_exit_report("host", 0)
                    self.assertEqual(code, expected)
                    self.assertTrue(detail)
            report_path.write_text(f"theys-gone-exit-v1 {token} 123 0\n", encoding="ascii")
            os.utime(token_path, (1, 1))
            self.assertIsNone(scenario.game_exit_report("host", 2)[0])


class GuardBurstTests(unittest.TestCase):
    def test_control_requires_actual_health_loss(self):
        prefix = "enemies: partner enemy hit you for 10.0: health "
        self.assertTrue(scenario.partner_strike_reduced_health(prefix + "120.0 -> 110.0"))
        self.assertFalse(scenario.partner_strike_reduced_health(prefix + "120.0 -> 120.0"))
        self.assertFalse(scenario.partner_strike_reduced_health("no strike was applied"))


class CrowdTransformTests(unittest.TestCase):
    def test_display_assets_require_a_single_complete_selection(self):
        log = "research: crowd display assets mesh=/Game/Mesh animation=/Game/Run\n"
        self.assertEqual(scenario.crowd_display_assets(log), [("/Game/Mesh", "/Game/Run")])
        self.assertFalse(scenario.crowd_display_assets_stable("", "")[0])
        self.assertTrue(scenario.crowd_display_assets_stable("", log)[0])
        self.assertTrue(scenario.crowd_display_assets_stable(log, "")[0])
        self.assertFalse(scenario.crowd_display_assets_stable(log, log.replace("Mesh", "Other"))[0])
        self.assertFalse(scenario.crowd_display_assets_stable(log, log.replace("/Game/Run", "unavailable"))[0])

    def test_display_matches_same_sequence_and_handle_and_measures_error(self):
        source = "\n".join(f"horde-display: source sequence=5 handle={i} pos={i} 0 0" for i in range(120))
        replicas = "\n".join(f"horde-display: replica sequence=5 handle={i} pos={i + 3} 4 0" for i in range(120))
        self.assertEqual(scenario.crowd_display_match(source, replicas), (120, 5, 5.0))
        self.assertIsNone(scenario.crowd_display_match(source, replicas.replace("sequence=5", "sequence=10")))
        duplicate = replicas + "\nhorde-display: replica sequence=5 handle=0 pos=0 0 0"
        self.assertIsNone(scenario.crowd_display_match(source, duplicate))
        partial = "\n".join(replicas.splitlines()[:99])
        self.assertEqual(scenario.crowd_display_match(source, partial), (99, 5, 5.0))

    def test_reads_manager_spawn_position_and_component_match(self):
        log = (
            "horde-spawn-probe: target 1 2 3; baseline 4000 cm; handle 32888 API 25 cm; "
            "visible match 10 cm"
        )
        self.assertEqual(scenario.crowd_spawn_probe_readback(log), (32888, 4000.0, 25.0, 10.0))

    def test_manager_placement_requires_a_new_mapped_handle_near_an_isolated_target(self):
        self.assertTrue(scenario.crowd_spawn_placement((32888, 501.0, 500.0, 250.0)))
        for readback in (
            None,
            (0x7fff, 4000.0, 0.0, 0.0),
            (32888, 500.0, 0.0, 0.0),
            (32888, 4000.0, -1.0, 0.0),
            (32888, 4000.0, 501.0, 0.0),
            (32888, 4000.0, 0.0, -1.0),
            (32888, 4000.0, 0.0, 251.0),
        ):
            with self.subTest(readback=readback):
                self.assertFalse(scenario.crowd_spawn_placement(readback))

    def test_reads_target_and_observed_component_position(self):
        log = (
            "horde-transform-probe: CrowdSkeletalMeshComponent_0 target 100 200 300, "
            "observed 110 220 330"
        )
        self.assertEqual(
            scenario.crowd_transform_readback(log),
            ("CrowdSkeletalMeshComponent_0", (100.0, 200.0, 300.0), (110.0, 220.0, 330.0)),
        )

    def test_resumed_movement_requires_same_component_and_position_change(self):
        before = ("CrowdSkeletalMeshComponent_0", (0.0, 0.0, 0.0), (2937.0, 0.0, 0.0))
        unchanged = ("CrowdSkeletalMeshComponent_0", (0.0, 0.0, 0.0), (2937.0, 0.0, 0.0))
        moved = ("CrowdSkeletalMeshComponent_0", (0.0, 0.0, 0.0), (3147.0, 0.0, 0.0))
        different_component = ("CrowdSkeletalMeshComponent_1", (0.0, 0.0, 0.0), (3147.0, 0.0, 0.0))

        self.assertEqual(scenario.crowd_transform_displacement(before, unchanged), 0.0)
        self.assertEqual(scenario.crowd_transform_displacement(before, moved), 210.0)
        self.assertIsNone(scenario.crowd_transform_displacement(before, different_component))
        self.assertIsNone(scenario.crowd_transform_displacement(before, None))

    def test_horde_scenario_skips_poi_mutation_even_with_old_opt_in(self):
        for config in ([], ["Research.HordePoiControl=1"], ["Research.HordePoiControl=2"]):
            with self.subTest(config=config):
                lab = mock.Mock()
                lab.log_text.return_value = ""
                lab.debug.side_effect = lambda *args, **kwargs: (
                    (False, "not available") if args[-1] in ("place-ground", "move") else (True, "")
                )
                checks = scenario.Checks()
                with (
                    mock.patch.object(scenario, "EXTRA_CONFIG", config),
                    mock.patch.object(scenario, "start_host", return_value=True),
                    mock.patch.object(scenario, "start_guest", return_value=True),
                    mock.patch.object(scenario, "check_joined", return_value=True),
                    mock.patch.object(scenario, "crowd_member_count", side_effect=[120, 0, 120]),
                    mock.patch.object(scenario.time, "sleep"),
                ):
                    scenario.scenario_horde(lab, checks)
                arguments = [call.args for call in lab.debug.call_args_list]
                self.assertIn(("guest", "wake-horde", "poi-info"), arguments)
                self.assertIn(("guest", "wake-horde", "place-ground"), arguments)
                self.assertFalse(any(args[-1] in ("poi-set", "poi-set-actor", "poi-restore") for args in arguments))
                poi_checks = [item for item in checks.items if "POI steering" in item.name]
                self.assertEqual([item.state for item in poi_checks], ["SKIP"])


class TutorialTraceTests(unittest.TestCase):
    def test_census_requires_a_named_loaded_multi_page_asset(self):
        for census, expected in (("COUNT      2 BendTutorialMultiData\n", "SKIP"),
                                 ("OBJ BendTutorialMultiData /Game/Tutorial.Asset\n", "PASS")):
            with self.subTest(census=census), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                (root / "TheysGone-objects.txt").write_text(census, encoding="utf-8")
                lab = mock.Mock()
                lab.win64.return_value = root
                lab.out = root / "archive"
                lab.out.mkdir()
                lab.debug.return_value = (True, "written")
                checks = scenario.Checks()
                with mock.patch.object(scenario, "start_host", return_value=True):
                    scenario.scenario_tutorial_census(lab, checks)
                states = {item.name: item.state for item in checks.items}
                self.assertEqual(states["loaded multi-page tutorial assets identified"], expected)
                self.assertEqual(states["tutorial display and pause"], "SKIP")
                self.assertEqual(checks.gameplay_verdict(), "INCOMPLETE")

    def test_display_calls_require_a_recorded_tutorial_display_event(self):
        log = (
            "mission call +1.25s TutorialLibrary.DisplayTutorialMultiByName on Default "
            "(TutorialName='FightOrFlight', HiddenTutorial=false)\n"
            "mission call +1.30s UI_TutorialPanel_C.OnTutorialClosedPressed on Panel ()\n"
            "other DisplayTutorialMultiByName\n"
        )
        self.assertEqual(len(scenario.tutorial_display_calls(log)), 1)
        self.assertIn("TutorialName='FightOrFlight'", scenario.tutorial_display_calls(log)[0])
        self.assertEqual(scenario.tutorial_display_calls(""), [])
        self.assertEqual(scenario.tutorial_display_calls("mission call +1s X.DisplayTutorialMultiExtra on X ()\n"), [])

    def test_pause_comparison_distinguishes_failures_from_missing_samples(self):
        checks = scenario.Checks()
        expected = {"host": True, "guest": True}
        self.assertTrue(scenario.check_tutorial_pause(checks, "pause", expected, expected))
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertFalse(scenario.check_tutorial_pause(checks, "pause", {"host": True, "guest": False}, expected))
        self.assertEqual(checks.items[-1].state, "FAIL")
        self.assertFalse(scenario.check_tutorial_pause(checks, "pause", {"host": True, "guest": None}, expected))
        self.assertEqual(checks.items[-1].state, "SKIP")

    def test_failed_begin_still_attempts_to_restore_both_debug_sessions(self):
        lab = mock.Mock()
        lab.debug.side_effect = [(True, "begun"), (True, "protected"), (False, "begin failed"),
                                 (True, "closed"), (True, "host restored"), (True, "guest restored")]
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True)):
            scenario.scenario_tutorial_trace(lab, checks)
        self.assertIn(mock.call("host", "end", timeout=40), lab.debug.call_args_list)
        self.assertIn(mock.call("guest", "end", timeout=40), lab.debug.call_args_list)
        self.assertEqual(checks.gameplay_verdict(), "FAIL")

    def test_failed_watch_start_is_followed_by_watch_stop_and_restore(self):
        lab = mock.Mock()
        lab.debug.side_effect = [(True, "begun"), (True, "protected"), (True, "begun"), (True, "protected"),
                                 (False, "watch timed out"), (True, "closed"), (True, "watch stopped"),
                                 (True, "host restored"), (True, "guest restored")]
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", return_value=False)):
            scenario.scenario_tutorial_trace(lab, checks)
        self.assertIn(mock.call("host", "mission-watch-off"), lab.debug.call_args_list)
        self.assertIn(mock.call("host", "end", timeout=40), lab.debug.call_args_list)
        self.assertIn(mock.call("guest", "end", timeout=40), lab.debug.call_args_list)
        self.assertEqual(checks.gameplay_verdict(), "FAIL")

    def test_missing_popup_cannot_pass_pause_or_resume_checks(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = ""
        lab.shot.return_value = True
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", return_value=False),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_tutorial_trace(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["host dismisses a visible tutorial"], "FAIL")
        self.assertEqual(states["both games pause for the host tutorial"], "SKIP")
        self.assertEqual(states["both games resume after host dismissal"], "SKIP")
        self.assertEqual(checks.gameplay_verdict(), "FAIL")

    def test_direct_display_does_not_claim_a_natural_invocation(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = ""
        lab.shot.return_value = True
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", return_value=False),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_tutorial_display(lab, checks)
        lab.debug.assert_any_call("host", "show-tutorial")
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["natural tutorial display invocation"], "SKIP")
        self.assertEqual(states["host dismisses a visible tutorial"], "FAIL")

    def test_pair_detects_resume_after_either_first_dismissal(self):
        lab = mock.Mock()
        logs = {"host": "", "guest": ""}

        def debug(name, command, **_kwargs):
            if command in ("show-tutorial", "show-simple-tutorial"):
                logs["host"] += "tutorial sync: local opened /Game/Tutorials/T.T\n"
                logs["guest"] += "tutorial sync: mirrored /Game/Tutorials/T.T\n"
            if command == "close-tutorial":
                logs[name] += "close-tutorial: 1 of 1 tutorial panels closed\n"
            return True, "ok"

        lab.debug.side_effect = debug
        lab.log_text.side_effect = lambda name: logs[name]
        lab.shot.return_value = True
        checks = scenario.Checks()
        pauses = [False, False, True, True, True, True, False, False,
                  True, True, True, True, False, False]
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", side_effect=pauses),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_tutorial_pair(lab, checks)
        lab.debug.assert_any_call("host", "show-tutorial")
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["guest first: guest mirrors the host tutorial"], "PASS")
        self.assertEqual(states["host first: guest mirrors the host tutorial"], "PASS")
        self.assertEqual(states["guest first: both games remain paused until second dismissal"], "PASS")
        self.assertEqual(states["host first: both games remain paused until second dismissal"], "PASS")
        self.assertEqual(states["guest first: both games resume after second dismissal"], "PASS")
        self.assertEqual(states["host first: both games resume after second dismissal"], "PASS")

    def test_simple_tutorial_pair_uses_the_simple_display_diagnostic(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = ""
        lab.shot.return_value = True
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", return_value=False),
              mock.patch.object(scenario, "wait_log", return_value="tutorial sync: observed"),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_tutorial_simple_pair(lab, checks)
        lab.debug.assert_any_call("host", "show-simple-tutorial")
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["guest mirrors the simple tutorial hint"], "PASS")
        self.assertEqual(states["both games remain unpaused for a simple tutorial hint"], "PASS")


class PassengerPairScenarioTests(unittest.TestCase):
    def test_pair_checks_both_prompts_and_restores_guest_after_dismount(self):
        lab = mock.Mock(transport="lan", out=Path("/tmp"))
        lab.log_text.return_value = (
            "[time] vehicles: BP_bike04Drifter_C /Game/Vehicles/Bikes/BP_bike04Drifter "
            "1 m, driver none, chassis /Game/Vehicles/Bikes/Models/Bike"
        )
        lab.debug.return_value = (True, "ok")
        lab.shot.return_value = True
        lab.sh.return_value.returncode = 0
        lab.wait_for.side_effect = [
            {"connected": True, "peer": {"flags": scenario.STATE_IN_VEHICLE |
                                                     scenario.STATE_ACCEPT_PASSENGERS | scenario.STATE_ALIVE}},
            {"connected": True, "peer": {"flags": scenario.STATE_PASSENGER}},
            {"connected": True, "peer": {"flags": 0}},
        ]
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "start_host", return_value=True) as start_host,
              mock.patch.object(scenario, "start_guest", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "LATE_SAVE", Path(__file__)),
              mock.patch.object(scenario, "wait_log", return_value="passenger event observed"),
              mock.patch.object(scenario, "screenshot_text", side_effect=["RIDE WITH HOST", "GET OFF"]),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_passenger_pair(lab, checks)
            start_host.assert_called_once_with(lab, checks, save=Path(__file__))
        lab.debug.assert_any_call("host", "vehicle-enter")

        inputs = [call.args[:3] for call in lab.sh.call_args_list]
        self.assertEqual(inputs, [
            ("hold", "guest", "F9"),
            ("hold", "guest", "F9"),
        ])
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["host has a nearby bike actor to mount"], "PASS")
        self.assertEqual(states["host captures the nearby bike before mounting"], "PASS")
        self.assertEqual(states["host enters the bike through its native driver seat"], "PASS")
        self.assertEqual(states["host captures the bike after native entry"], "PASS")
        self.assertEqual(states["guest observes the host riding and offering the passenger seat"], "PASS")
        self.assertEqual(states["guest sees the Ride with Host prompt"], "PASS")
        self.assertEqual(states["guest boards the host's passenger seat"], "PASS")
        self.assertEqual(states["guest sees the Get off prompt"], "PASS")
        self.assertEqual(states["guest dismounts and restores native state"], "PASS")

    def test_pair_skips_when_nearby_bike_is_unknown_or_has_no_mount_range(self):
        lab = mock.Mock(transport="lan", out=Path("/tmp"))
        lab.log_text.return_value = "\n".join((
            "[time] vehicles: BP_bike04Drifter_C /Game/Vehicles/Bikes/BP_bike04Drifter "
            "1 m, driver unknown, chassis /Game/Vehicles/Bikes/Models/Bike",
            "[time] vehicles: BP_bike04Drifter_C /Game/Vehicles/Bikes/BP_bike04Drifter "
            "20 m, driver none, chassis /Game/Vehicles/Bikes/Models/Bike",
        ))
        lab.debug.return_value = (True, "ok")
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "LATE_SAVE", Path(__file__)),
              mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "start_guest") as start_guest):
            scenario.scenario_passenger_pair(lab, checks)

        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["host has a nearby bike actor to mount"], "SKIP")
        start_guest.assert_not_called()
        lab.shot.assert_not_called()


class SteamPairTests(unittest.TestCase):
    def test_public_lobby_needs_an_owned_settled_public_lobby(self):
        hosting = {"kind": "steam", "steam": {"owner": True, "visibility": "public", "lobby": "109775241058543776",
                                              "busy": False}}
        self.assertTrue(scenario.hosts_public_lobby(hosting))
        self.assertEqual(scenario.steam_lobby(hosting), 109775241058543776)
        for change in ({"visibility": "private"}, {"owner": False}, {"lobby": "0"}, {"busy": True}):
            with self.subTest(change=change):
                state = {"kind": "steam", "steam": {**hosting["steam"], **change}}
                self.assertFalse(scenario.hosts_public_lobby(state))
        self.assertEqual(scenario.steam_lobby({"steam": {"lobby": "x"}}), 0)
        self.assertEqual(scenario.steam_lobby({}), 0)

    def test_join_wait_stops_on_a_join_error_or_a_dead_game(self):
        def lab_with(log_after: str, alive: bool, states: list):
            lab = mock.Mock()
            lab.log_text.side_effect = ["start\n", "start\n" + log_after] * 3
            lab.snapshot.side_effect = states
            lab.alive.return_value = alive
            return lab

        with mock.patch.object(scenario.time, "sleep"):
            lab = lab_with("[1] session event: Could not join: unexpected error\n", True, [{"pawn": False}])
            self.assertEqual(scenario.wait_for_join(lab, "guest", 60), (None, "Could not join: unexpected error"))
            lab = lab_with("[1] fault: exception 0xc0000005 at DaysGone.exe+0x1\n", False, [None])
            state, failure = scenario.wait_for_join(lab, "guest", 60)
            self.assertIsNone(state)
            self.assertIn("the game exited", failure)
            self.assertIn("DaysGone.exe+0x1", failure)
            lab = lab_with("", True, [{"pawn": False}, {"pawn": True}])
            self.assertEqual(scenario.wait_for_join(lab, "guest", 60), ({"pawn": True}, ""))

    def test_retries_only_while_steam_is_busy(self):
        lab = mock.Mock()
        lab.debug.side_effect = [(False, "Steam is busy; retry"), (True, "ok")]
        with mock.patch.object(scenario.time, "sleep"):
            self.assertEqual(scenario.retry_debug(lab, "guest", "join-steam", "1"), (True, "ok"))
        lab = mock.Mock()
        lab.debug.return_value = (False, "join-steam needs a Steam lobby ID")
        self.assertFalse(scenario.retry_debug(lab, "guest", "join-steam", "x")[0])
        self.assertEqual(lab.debug.call_count, 1)

    def test_joins_follow_the_lab_transport(self):
        lab = mock.Mock(transport="lan", lobby=0, sandboxed=set())
        lab.debug.return_value = (True, "ok")
        scenario.join_host(lab, "guest")
        lab.debug.assert_called_with("guest", "join-lan", f"127.0.0.1:{scenario.HOST_PORT}")
        lab.sandboxed.add("guest")
        scenario.join_host(lab, "guest")
        lab.debug.assert_called_with("guest", "join-lan", f"{scenario.SANDBOX_GATEWAY}:{scenario.HOST_PORT}")
        lab.transport, lab.lobby = "steam", 109775241058543776
        scenario.join_host(lab, "guest")
        lab.debug.assert_called_with("guest", "join-steam", "109775241058543776")

    def test_steam_variants_switch_the_transport_before_running(self):
        seen = []
        variant = scenario.over_steam(lambda lab, checks: seen.append(lab.transport))
        variant(mock.Mock(transport="lan"), None)
        self.assertEqual(seen, ["steam"])
        self.assertIn("steam-coop", scenario.SCENARIOS)
        self.assertIn("steam-tutorial-pair", scenario.SCENARIOS)
        self.assertIn("steam-tutorial-simple-pair", scenario.SCENARIOS)


class NativeReadinessTests(unittest.TestCase):
    def test_requires_distinct_initialized_users_not_only_client_startup(self):
        host = "network: Steam ready as 11111111111111111 on Days Gone using SteamNetworkingMessages"
        guest = "steam: Steam ready as 22222222222222222 on Days Gone using SteamNetworkingMessages"
        waiting = "steam: Steam is not initialized (no Steam user)"
        self.assertTrue(scenario.distinct_steam_users(host, guest)[0])
        self.assertFalse(scenario.distinct_steam_users(host, waiting)[0])
        self.assertFalse(scenario.distinct_steam_users(waiting, guest)[0])
        self.assertFalse(scenario.distinct_steam_users(host, host)[0])

    def test_checks_users_without_starting_native_networking(self):
        host = "network: Steam ready as 11111111111111111 on Days Gone using SteamNetworkingMessages"
        ready = "steam: Steam ready as 22222222222222222 on Days Gone using SteamNetworkingMessages"
        missing = "steam: Steam is not initialized (no Steam user)"
        for guest, verdict in ((ready, "PASS"), (missing, "INCOMPLETE")):
            with self.subTest(guest_ready=guest == ready), tempfile.TemporaryDirectory() as temp:
                lab = mock.Mock(out=Path(temp))
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                lab.debug.return_value = (True, "ok")
                lab.log_text.side_effect = lambda name: host if name == "host" else guest
                lab.snapshot.return_value = {
                    "pawn": True, "guest": False, "connected": False, "black": False, "health": 100,
                    "save": {"guard": False, "loading": False, "verifying": False},
                }
                checks = scenario.Checks()
                scenario.scenario_native_readiness(lab, checks)
                self.assertEqual(checks.gameplay_verdict(), verdict)
                if guest == missing:
                    self.assertTrue(any(item.state == "SKIP" and "guest has no initialized" in item.detail
                                        for item in checks.items))
                commands = [call.args[1] for call in lab.debug.call_args_list]
                self.assertNotIn("net-listen", commands)
                self.assertNotIn("net-connect", commands)
                checked = mock.call.check_saves(checks, "guest", "guest's own saves unchanged during the protected probe")
                ended = mock.call.debug("guest", "end", timeout=40)
                self.assertLess(lab.method_calls.index(checked), lab.method_calls.index(ended))

    def test_save_check_error_still_ends_both_debug_sessions(self):
        lab = mock.Mock()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = ""
        lab.snapshot.return_value = {
            "pawn": True, "guest": False, "connected": False, "black": False, "health": 100,
            "save": {"guard": False, "loading": False, "verifying": False},
        }
        lab.check_saves.side_effect = OSError("cannot read saves")
        with self.assertRaisesRegex(OSError, "cannot read saves"):
            scenario.scenario_native_readiness(lab, scenario.Checks())
        self.assertIn(mock.call.debug("guest", "end", timeout=40), lab.method_calls)
        self.assertIn(mock.call.debug("host", "end", timeout=40), lab.method_calls)

    def test_guest_cleanup_error_still_attempts_both_debug_ends(self):
        lab = mock.Mock()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")

        def debug(name, command, **_kwargs):
            if name == "guest" and command == "god-off":
                raise subprocess.TimeoutExpired(command, 1)
            return True, "ok"

        lab.debug.side_effect = debug
        lab.log_text.return_value = ""
        lab.snapshot.return_value = {
            "pawn": True, "guest": False, "connected": False, "black": False, "health": 100,
            "save": {"guard": False, "loading": False, "verifying": False},
        }
        with self.assertRaises(subprocess.TimeoutExpired):
            scenario.scenario_native_readiness(lab, scenario.Checks())
        self.assertIn(mock.call.debug("guest", "end", timeout=40), lab.method_calls)
        self.assertIn(mock.call.debug("host", "end", timeout=40), lab.method_calls)


class NativeJoinProbeTests(unittest.TestCase):
    PROBE = "\n".join([
        "NETDRIVER SteamNetDriver /Engine/Transient.SteamNetDriver_1 ServerConnection=SteamNetConnection "
        "/Engine/Transient.SteamNetConnection_0 ClientConnections=0",
        "NETDRIVER SteamNetDriver /Engine/Transient.SteamNetDriver_0 ServerConnection=null ClientConnections=1",
        "SWARMER: SwarmerPawn_C /Game/ORWorld.ORWorld:PersistentLevel.SwarmerPawn_C_60 vtable=0x3b1 "
        "class=SwarmerPawn_C Role=1 RemoteRole=3 bReplicates=true bReplicateMovement=true bNetStartup=false "
        "bNetTemporary=false NetUpdateFrequency=100 NetDriverName=GameNetDriver Owner=null",
        "  Health=-320 bReplicateHealthToAll=true Controller=null Location=(1.0 2.0 3.0)",
        "  IsAlive=false bIsDying=false bTearOff=true bHidden=false Mesh=null SkeletalMesh=? AnimInstance=?",
        "SWARMER: SwarmerPawn_C /Game/ORWorld.ORWorld:PersistentLevel.SwarmerPawn_C_2 vtable=0x3b1 "
        "class=SwarmerPawn_C Role=3 RemoteRole=1 bReplicates=true bReplicateMovement=true bNetStartup=true "
        "bNetTemporary=false NetUpdateFrequency=100 NetDriverName=GameNetDriver Owner=null",
        "  Health=? bReplicateHealthToAll=true Controller=null Location=unavailable",
        "  IsAlive=? bIsDying=false bTearOff=false bHidden=false Mesh=null SkeletalMesh=? AnimInstance=?",
        "PROXY      2 BendDefaultPlayerPawn_C role=1",
        "PROXY      1 BendDefaultPlayerPawn_C role=2",
        "PROXY      4 BendDefaultPlayerPawn_C_Child role=1",
    ])

    def test_connections_are_read_per_driver(self):
        self.assertEqual(scenario.native_client_connections(self.PROBE), 1)
        self.assertEqual(scenario.native_server_connection(self.PROBE),
                         "SteamNetConnection /Engine/Transient.SteamNetConnection_0")
        idle = "NETDRIVER SteamNetDriver /Engine/SteamNetDriver_0 ServerConnection=null ClientConnections=0"
        self.assertEqual(scenario.native_client_connections(idle), 0)
        self.assertIsNone(scenario.native_server_connection(idle))
        self.assertIsNone(scenario.native_server_connection(idle.replace("null", "<stale>")))
        self.assertIsNone(scenario.native_server_connection(idle.replace("null", "?")))

    def test_world_driver_ignores_detached_drivers(self):
        world = ("WORLD World /Game/Maps/ORWorld/ORWorld.ORWorld NetDriver={} DemoNetDriver=null "
                 "NetworkManager=null NavigationSystem=null GameState=null")
        joined = world.format("SteamNetDriver /Engine/Transient.SteamNetDriver_0")
        self.assertEqual(scenario.native_world_driver(joined), "SteamNetDriver /Engine/Transient.SteamNetDriver_0")
        self.assertIsNone(scenario.native_world_driver(self.PROBE + "\n" + world.format("null")))
        self.assertEqual(scenario.native_world_driver(self.PROBE), "no ORWorld line")

    def test_proxies_count_only_the_exact_class(self):
        self.assertEqual(scenario.native_proxies(self.PROBE, "BendDefaultPlayerPawn_C"), 3)

    def test_swarmers_report_role_health_and_death(self):
        dead, owned = scenario.native_swarmers(self.PROBE)
        self.assertEqual(len(scenario.native_swarmers(self.PROBE.replace("\n", "\r\n"))), 2)
        self.assertEqual((dead["role"], dead["health"], dead["alive"], dead["tearOff"]), (1, -320.0, False, True))
        self.assertTrue(dead["name"].endswith("SwarmerPawn_C_60"))
        self.assertEqual(dead["at"], [1.0, 2.0, 3.0])
        self.assertEqual((owned["role"], owned["health"], owned["alive"], owned["at"]), (3, None, None, None))
        self.assertFalse(scenario.native_swarmer_has_appearance(dead))
        unknown, = scenario.native_swarmers(self.swarmer("Enemy").replace("Health=200", "Health=nan"))
        self.assertIsNone(unknown["health"])

    @staticmethod
    def swarmer(name, *, role=1, x=0, alive=True, tear_off=False, skeletal="null", anim="null"):
        return (
            f"SWARMER: SwarmerPawn_C /Game/P.{name} vtable=0x3b1 class=SwarmerPawn_C "
            f"Role={role} RemoteRole=3 bReplicates=true Owner=AmbientSpawnGenerator_C /Game/P.Generator\n"
            f"  Health=200 bReplicateHealthToAll=true Controller=SwarmerController_C /Game/P.Controller "
            f"Location=({x}.0 2.0 3.0)\n"
            f"  IsAlive={str(alive).lower()} bIsDying=false bTearOff={str(tear_off).lower()} "
            f"bHidden=false Mesh=Mesh /Game/P.Mesh SkeletalMesh={skeletal} AnimInstance={anim}"
        )

    def test_swarmer_appearance_and_ai_target_are_parsed(self):
        probe = self.swarmer("Enemy", skeletal="SkeletalMesh /Game/P.Body", anim="AnimInstance /Game/P.Anim")
        probe += "\n  AITarget=BendDefaultPlayerPawn_C /Game/P.Guest"
        enemy, = scenario.native_swarmers(probe)
        self.assertEqual(enemy["target"], "BendDefaultPlayerPawn_C /Game/P.Guest")
        self.assertTrue(scenario.native_swarmer_has_appearance(enemy))
        enemy["hidden"] = None
        self.assertIsNone(scenario.native_swarmer_has_appearance(enemy))
        enemy["hidden"] = False
        enemy["anim"] = "null"
        self.assertFalse(scenario.native_swarmer_has_appearance(enemy))

    def test_unreadable_enemy_appearance_is_skipped_not_failed(self):
        enemy, = scenario.native_swarmers(
            self.swarmer("Enemy", skeletal="?", anim="AnimInstance /Game/P.Anim"))
        checks = scenario.Checks()
        scenario.check_native_appearance(checks, "enemy appearance", enemy)
        self.assertEqual(checks.items[0].state, "SKIP")
        self.assertEqual(checks.verdict(), "INCOMPLETE")
        enemy["hidden"] = True
        scenario.check_native_appearance(checks, "hidden enemy", enemy)
        self.assertEqual(checks.items[1].state, "FAIL")

    def test_native_enemy_check_rejects_invisible_proxy_and_unrelated_corpse(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "ok")
        lab.log_text.side_effect = ["", "debug: spawned owned pawn=SwarmerPawn_C /Game/P.HostEnemy controller=AI"]
        fresh = self.swarmer("Enemy")
        moved = self.swarmer("Enemy", x=400)
        host = self.swarmer("HostEnemy", role=3, x=400)
        unrelated_corpse = self.swarmer("Other", role=3, alive=False, tear_off=True)
        checks = scenario.Checks()
        with mock.patch.object(scenario, "native_probe",
                               side_effect=["", fresh, moved, host, unrelated_corpse]), \
                mock.patch.object(scenario.time, "sleep"):
            scenario.check_native_enemy(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["guest's new enemy proxy has a mesh and animation"], "FAIL")
        self.assertEqual(states["guest visibly renders and animates the enemy"], "SKIP")
        self.assertEqual(states["guest receives the new enemy's death state"], "FAIL")
        self.assertEqual(checks.verdict(), "FAIL")

    def test_native_enemy_check_does_not_count_an_unknown_alive_state_as_death(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "ok")
        lab.log_text.side_effect = ["", "debug: spawned owned pawn=SwarmerPawn_C /Game/P.HostEnemy controller=AI"]
        fresh = self.swarmer("Enemy")
        moved = self.swarmer("Enemy", x=400)
        host = self.swarmer("HostEnemy", role=3, x=400)
        unknown = self.swarmer("Enemy", alive=False, tear_off=True).replace("IsAlive=false", "IsAlive=?")
        checks = scenario.Checks()
        with mock.patch.object(scenario, "native_probe", side_effect=["", fresh, moved, host, unknown]), \
                mock.patch.object(scenario.time, "sleep"):
            scenario.check_native_enemy(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["guest receives the new enemy's death state"], "SKIP")

    def test_diag_finds_the_connection_owned_and_autonomous_pawns(self):
        log = "\n".join([
            "[1] research: diag PAWN BendDefaultPlayerPawn_C /Game/P.Pawn_C_0 Role=3 RemoteRole=1 Controller=x "
            "PlayerState=y GetNetConnection=null IsLocallyControlled=true InputComponent=z Owner=null "
            "ownerWeak=0000000000000000 at=(10 20 30) MovementMode=1 tick=1",
            "[2] research: diag PAWN BendDefaultPlayerPawn_C /Game/P.Pawn_C_1 Role=3 RemoteRole=2 Controller=x "
            "PlayerState=y GetNetConnection=SteamNetConnection /Engine/T.Conn_0 IsLocallyControlled=false "
            "InputComponent=null Owner=c ownerWeak=0000000100000002 at=(-500 700 -12) MovementMode=1 tick=1",
            "[3] research: diag PAWN BendDefaultPlayerPawn_C /Game/P.Pawn_C_2 Role=2 RemoteRole=3 Controller=x "
            "PlayerState=y GetNetConnection=SteamNetConnection /Engine/T.Conn_0 IsLocallyControlled=true "
            "InputComponent=i Owner=c ownerWeak=0000000100000002 at=(-499 701 -12) MovementMode=1 tick=1",
        ])
        pawns = scenario.native_diag_pawns(log)
        self.assertEqual(len(pawns), 3)
        self.assertEqual(scenario.native_remote_pawn(pawns)["at"], [-500, 700, -12])
        self.assertTrue(scenario.native_driven_pawn(pawns)["name"].endswith("Pawn_C_2"))
        self.assertIsNone(scenario.native_remote_pawn(pawns[:1]))

    def test_diag_reports_health_and_damageability_without_inventing_unreadable_values(self):
        prefix = ("research: diag PAWN BendDefaultPlayerPawn_C /Game/P.Pawn Role=3 RemoteRole=2 "
                  "Controller=c PlayerState=s GetNetConnection=SteamNetConnection /Engine/Conn "
                  "IsLocallyControlled=false InputComponent=i Owner=c ownerWeak=0 at=(1 2 3)")
        pawn, = scenario.native_diag_pawns(prefix + " Health=121.875 bCanBeDamaged=true MovementMode=1")
        self.assertEqual((pawn["health"], pawn["damageable"], pawn["local"]), (121.875, True, False))
        unknown, = scenario.native_diag_pawns(prefix + " Health=nan bCanBeDamaged=? MovementMode=1")
        self.assertIsNone(unknown["health"])
        self.assertIsNone(unknown["damageable"])

    def test_combat_damage_requires_the_actual_victim_and_enemy_source(self):
        enemy, = scenario.native_swarmers(self.swarmer("Enemy", role=3))
        victim = "BendDefaultPlayerPawn_C /Game/P.Guest"
        line = ("research: native combat damage victim=[{}] amount={} instigator=[{}] "
                "attacker=[{}] causer=[{}]")
        controller = enemy["controller"]
        log = "\n".join((
            line.format(victim, "12", controller, "null", "Weapon /Game/P.Claw"),
            line.format(victim, "10", "null", enemy["name"], "null"),
            line.format("other pawn", "12", controller, "null", "null"),
            line.format(victim, "nan", controller, "null", "null"),
            line.format(victim, "0", controller, "null", "null"),
            line.format(victim, "12", "other", "other", "other"),
            line.format(victim, "12", controller, "SwarmerPawn_C /Game/P.Other", "Weapon /Game/P.Claw"),
            line.format(victim, "8", "other", "SwarmerPawn_C /Game/P.Other", enemy["name"]),
            line.format(victim, "7", "null", "null", enemy["name"]),
        ))
        self.assertEqual([event["amount"] for event in scenario.native_combat_damage(log, victim, [enemy])],
                         [12.0, 10.0, 7.0])

    def test_enemy_pairing_rejects_ambiguous_nearby_actors(self):
        host, = scenario.native_swarmers(self.swarmer("Enemy", role=3))
        proxy, = scenario.native_swarmers(self.swarmer("Proxy", x=100))
        self.assertEqual(scenario.native_unique_enemy_proxy(host, [host], [proxy]), proxy)
        other_proxy, = scenario.native_swarmers(self.swarmer("OtherProxy", x=150))
        self.assertIsNone(scenario.native_unique_enemy_proxy(host, [host], [proxy, other_proxy]))
        other_host, = scenario.native_swarmers(self.swarmer("OtherHost", role=3, x=150))
        self.assertIsNone(scenario.native_unique_enemy_proxy(host, [host, other_host], [proxy]))
        proxy["at"][2] += 300
        self.assertIsNone(scenario.native_unique_enemy_proxy(host, [host], [proxy]))

    def test_pooled_swarmer_is_newly_active_when_it_becomes_non_hidden(self):
        pooled = self.swarmer("Enemy", role=3).replace("bHidden=false", "bHidden=true")
        active = pooled.replace("bHidden=true", "bHidden=false")
        known = {enemy["name"] for enemy in scenario.active_native_swarmers(pooled)}
        newly_active = [enemy for enemy in scenario.active_native_swarmers(active) if enemy["name"] not in known]
        self.assertEqual(len(newly_active), 1)
        self.assertTrue(newly_active[0]["name"].endswith("Enemy"))
        self.assertEqual(scenario.active_native_swarmers(active.replace("bHidden=false", "bHidden=?")), [])

    def test_combat_requires_damageable_authority_before_spawning(self):
        lab, checks = mock.Mock(), scenario.Checks()
        remote = {"name": "guest", "role": 3, "connection": "SteamNetConnection", "damageable": False}
        driven = {"name": "guest proxy", "role": 2}
        with mock.patch.object(scenario, "native_diag", side_effect=[[remote], [driven]]):
            scenario.check_native_combat(lab, checks)
        lab.debug.assert_not_called()
        self.assertEqual(checks.verdict(), "FAIL")

    def test_combat_scores_attributed_hit_and_missing_proxy_appearance(self):
        lab = mock.Mock(out=Path("/evidence"))
        lab.debug.return_value = (True, "ok")
        lab.shot.return_value = True
        remote = {"name": "BendDefaultPlayerPawn_C /Game/P.Guest", "role": 3, "connection": "SteamNetConnection",
                  "damageable": True, "health": 100.0, "at": [0, 0, 0], "local": False}
        driven = {"name": "BendDefaultPlayerPawn_C /Game/P.Proxy", "role": 2, "health": 100.0}
        host_probe = self.swarmer("Enemy", role=3) + f"\n  AITarget={remote['name']}"
        guest_probe = self.swarmer("Proxy")
        spawn = "research: spawn-horde: requested 10 from SpawnType.Swarmer, returned true"
        damage = (f"research: native combat damage victim=[{remote['name']}] amount=12.000 "
                  "instigator=[SwarmerController_C /Game/P.Controller] attacker=[SwarmerPawn_C /Game/P.Enemy] "
                  "causer=[Weapon /Game/P.Claw]")
        lab.log_text.side_effect = ["", spawn, spawn + "\n" + damage]
        host_after = dict(remote, health=88.0)
        guest_after = dict(driven, health=88.0)
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "native_diag", side_effect=[[remote], [driven]]),
              mock.patch.object(scenario, "native_positions", return_value=(host_after, guest_after)),
              mock.patch.object(scenario, "native_probe", side_effect=["", host_probe, host_probe, guest_probe]),
              mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "screenshot_text", return_value=""),
              mock.patch.object(scenario.time, "sleep")):
            scenario.check_native_combat(lab, checks)
        lab.debug.assert_any_call("host", "spawn-horde", "arcade SwarmerPawn 10", timeout=40)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["combat: a newly active AI targets the guest"], "PASS")
        self.assertEqual(states["combat: a newly active AI damages the guest pawn"], "PASS")
        self.assertEqual(states["combat: damage changes authoritative and guest health"], "PASS")
        self.assertEqual(states["combat: the nearby proxy candidate has a mesh and animation"], "FAIL")
        self.assertEqual(states["combat: the guest visibly renders and animates the enemy"], "SKIP")
        self.assertEqual(checks.verdict(), "FAIL")

    def test_combat_without_an_active_enemy_records_skips_and_screenshots(self):
        lab, checks = mock.Mock(out=Path("/evidence")), scenario.Checks()
        lab.debug.return_value = (True, "ok")
        lab.shot.return_value = True
        spawn = "research: spawn-horde: requested 10 from SpawnType.Swarmer, returned true"
        lab.log_text.side_effect = ["", spawn, spawn]
        remote = {"name": "guest", "role": 3, "connection": "SteamNetConnection", "damageable": True,
                  "health": 100, "local": False}
        driven = {"name": "proxy", "role": 2, "health": 100}
        with (mock.patch.object(scenario, "native_diag", side_effect=[[remote], [driven]]),
              mock.patch.object(scenario, "native_probe", return_value=""),
              mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "screenshot_text", return_value=""),
              mock.patch.object(scenario.time, "monotonic", side_effect=[0, 0, 76]),
              mock.patch.object(scenario.time, "sleep")):
            scenario.check_native_combat(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["combat: a new AI is active after the ambient spawn request"], "SKIP")
        self.assertEqual(states["combat: a newly active AI damages the guest pawn"], "SKIP")
        self.assertEqual(states["combat: guest screenshot captured"], "PASS")
        self.assertEqual(states["combat: the guest visibly renders and animates the enemy"], "SKIP")
        self.assertEqual(checks.verdict(), "INCOMPLETE")

    def test_combat_loading_screenshot_is_not_scored_as_visible_gameplay(self):
        lab, checks = mock.Mock(out=Path("/evidence")), scenario.Checks()
        lab.shot.return_value = True
        with mock.patch.object(scenario, "screenshot_text", side_effect=["Hunt deer\n) next tip", ""]):
            scenario.capture_native_combat_screenshots(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["combat: host screenshot captured"], "PASS")
        self.assertEqual(states["combat: host visibly shows gameplay"], "FAIL")
        self.assertEqual(states["combat: guest visibly shows gameplay"], "SKIP")
        self.assertEqual(checks.verdict(), "FAIL")

    def test_combat_unreadable_screenshot_is_not_scored_as_visible_gameplay(self):
        lab, checks = mock.Mock(out=Path("/evidence")), scenario.Checks()
        lab.shot.return_value = True
        with mock.patch.object(scenario, "screenshot_text", side_effect=RuntimeError("OCR unavailable")):
            scenario.capture_native_combat_screenshots(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["combat: host visibly shows gameplay"], "SKIP")
        self.assertEqual(states["combat: guest visibly shows gameplay"], "SKIP")
        self.assertEqual(checks.verdict(), "INCOMPLETE")

    def test_native_presentation_collects_stages_without_requesting_enemies(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.debug.return_value = (True, "ok")
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        lab.snapshot.return_value = {"pawn": True, "health": 100}
        lab.wait_for.return_value = {"pawn": True}
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                wait_log=mock.Mock(return_value="research: LoadMap intercept done"),
                native_probe=mock.Mock(return_value="probe"), native_client_connections=mock.Mock(return_value=1),
                native_server_connection=mock.Mock(return_value="connection"), native_proxies=mock.Mock(return_value=1),
                native_idle_listener=mock.Mock(return_value="driver"), native_world_driver=mock.Mock(return_value=None),
                lab_wait=mock.Mock(return_value={"pawn": True}),
                protect_native_guest_after_takeover=mock.Mock(return_value=True),
                check_native_save_block=mock.Mock(return_value=True), check_native_walk=mock.Mock(),
                native_revert=mock.Mock(return_value=(True, "ok")), end_native_debug=mock.Mock()),
              mock.patch.object(scenario, "native_presentation_stage") as stage,
              mock.patch.object(scenario.time, "sleep")):
            scenario.SCENARIOS["native-presentation"](lab, checks)
        self.assertEqual(stage.call_args_list, [
            mock.call(lab, checks, "solo"), mock.call(lab, checks, "both-solo"),
            mock.call(lab, checks, "listener"), mock.call(lab, checks, "joined", guest=True),
            mock.call(lab, checks, "takeover", guest=True),
        ])
        commands = [call.args[1] for call in lab.debug.call_args_list]
        self.assertNotIn("spawn-horde", commands)
        self.assertNotIn("spawn-single", commands)
        self.assertEqual(lab.quit_blocked, {})

    def test_native_presentation_records_persistent_loading_and_passive_pool(self):
        lab, checks = mock.Mock(out=Path("/evidence")), scenario.Checks()
        lab.shot.return_value = True
        lab.snapshot.return_value = {"pawn": True, "health": 100, "black": False, "save": {"loading": False}}
        pooled = self.swarmer("Enemy", role=3).replace("bHidden=false", "bHidden=true")
        with (mock.patch.object(scenario, "screenshot_text", return_value="next tip"),
              mock.patch.object(scenario, "native_probe", return_value=pooled) as probe,
              mock.patch.object(scenario.time, "sleep") as sleep):
            scenario.native_presentation_stage(lab, checks, "solo")
        self.assertEqual(lab.shot.call_args_list, [mock.call("host", "native-presentation-solo-1"),
                                                  mock.call("host", "native-presentation-solo-2")])
        probe.assert_called_once_with(lab, checks, "host", "presentation solo")
        sleep.assert_called_once_with(5)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["presentation solo 1: host visibly shows gameplay"], "FAIL")
        self.assertEqual(states["presentation solo 2: host visibly shows gameplay"], "FAIL")
        self.assertEqual(states["presentation solo: host has a live in-world pawn"], "PASS")

    def test_native_presentation_records_focus_and_fresh_ui_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            lab, checks = mock.Mock(out=Path(temp)), scenario.Checks()
            lab.sh.side_effect = [
                SimpleNamespace(returncode=0, stdout="GAMESCOPE_FOCUSED_WINDOW(CARDINAL) = 12345\n"
                                                      "X_INPUT_FOCUS=12345\n", stderr=""),
                SimpleNamespace(returncode=0, stdout="GAMESCOPE_FOCUSED_APP: no such atom\n", stderr=""),
            ]
            lab.log_text.side_effect = ["old", "old\nui-probe: images listed=4\n", "", ""]
            lab.debug.side_effect = [(True, "ok"), (True, "ok")]
            scenario.native_presentation_diagnostics(lab, checks, "joined", ("host", "guest"))
            states = {item.name: item.state for item in checks.items}
            self.assertEqual(states["presentation joined: host compositor focus recorded"], "PASS")
            self.assertEqual(states["presentation joined: host X input focus recorded"], "PASS")
            self.assertEqual(states["presentation joined: host UI probe recorded"], "PASS")
            self.assertEqual(states["presentation joined: guest compositor focus recorded"], "SKIP")
            self.assertEqual(states["presentation joined: guest X input focus recorded"], "SKIP")
            self.assertEqual(states["presentation joined: guest UI probe recorded"], "SKIP")
            self.assertIn("without a completion marker", checks.items[-1].detail)
            self.assertEqual((Path(temp) / "host-ui-presentation-joined.txt").read_text(),
                             "\nui-probe: images listed=4\n")
            self.assertFalse((Path(temp) / "guest-ui-presentation-joined.txt").exists())

    def test_native_presentation_host_input_requires_protection_and_measures_same_pawn(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        before = {"name": "local", "role": 3, "local": True, "at": [0, 0, 0]}
        after = dict(before, at=[300, 0, 0])
        with (mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "native_diag", side_effect=[[before], [after]]),
              mock.patch.object(scenario, "capture_native_screens") as screenshots,
              mock.patch.object(scenario.time, "sleep")):
            scenario.native_presentation_host_input(lab, checks, "listener")
        lab.sh.assert_called_once_with("hold", "host", "w", "4", check=False)
        screenshots.assert_called_once()
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertEqual(checks.items[-1].detail, "3.0 m")

        lab.sh.reset_mock()
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "native_diag", side_effect=[[before], [before]]),
              mock.patch.object(scenario, "capture_native_screens"),
              mock.patch.object(scenario.time, "sleep")):
            scenario.native_presentation_host_input(lab, checks, "takeover")
        self.assertEqual(checks.items[-1].state, "SKIP")
        self.assertIn("obstacle or input focus", checks.items[-1].detail)

        lab.sh.reset_mock()
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "native_diag", side_effect=[[before], [dict(after, name="different")]]),
              mock.patch.object(scenario, "capture_native_screens"),
              mock.patch.object(scenario.time, "sleep")):
            scenario.native_presentation_host_input(lab, checks, "takeover")
        self.assertEqual(checks.items[-1].state, "SKIP")
        self.assertIn("same local pawn", checks.items[-1].detail)

        lab.sh.reset_mock()
        with mock.patch.object(scenario, "check_native_save_block", return_value=False):
            scenario.native_presentation_host_input(lab, scenario.Checks(), "takeover")
        lab.sh.assert_not_called()

    def test_native_host_reverse_input_reports_its_own_direction(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        before = {"name": "local", "role": 3, "local": True, "at": [0, 0, 0]}
        after = dict(before, at=[0, -300, 0])
        with (mock.patch.object(scenario, "check_native_save_block", return_value=True),
              mock.patch.object(scenario, "native_diag", side_effect=[[before], [after]]),
              mock.patch.object(scenario, "capture_native_screens"),
              mock.patch.object(scenario.time, "sleep")):
            scenario.native_presentation_host_input(lab, checks, "joined", key="s")
        lab.sh.assert_called_once_with("hold", "host", "s", "4", check=False)
        self.assertEqual(checks.items[-1].name, "presentation joined: host moves under S input")
        self.assertEqual(checks.items[-1].state, "PASS")

    def test_native_trace_requires_and_archives_a_fresh_nonempty_trace(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "evidence"
            out.mkdir()
            trace = root / "TheysGone-trace.txt"
            trace.write_text("stale", encoding="utf-8")
            lab, checks = mock.Mock(out=out), scenario.Checks()
            lab.win64.return_value = root
            lab.debug.return_value = (True, "ok")
            self.assertTrue(scenario.start_native_trace(lab, checks, "join"))
            self.assertFalse(trace.exists())
            text = "# 10.1 s, 2 unique class.function pairs (per object)\n2 SomeClass.SomeFunction\n"
            trace.write_text(text, encoding="utf-8")
            self.assertTrue(scenario.finish_native_trace(lab, checks, "join"))
            self.assertEqual((out / "host-trace-native-join.txt").read_text(), text)
            trace.write_text("# 10.1 s, 0 unique class.function pairs\n", encoding="utf-8")
            self.assertFalse(scenario.finish_native_trace(lab, checks, "empty"))
            self.assertFalse((out / "host-trace-native-empty.txt").exists())

    def test_guest_trace_uses_only_the_guests_trace_file(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            host, guest, out = (root / name for name in ("host", "guest", "out"))
            for path in (host, guest, out):
                path.mkdir()
            (host / "TheysGone-trace.txt").write_text("host trace", encoding="utf-8")
            guest_trace = guest / "TheysGone-trace.txt"
            guest_trace.write_text("stale", encoding="utf-8")
            lab, checks = mock.Mock(out=out), scenario.Checks()
            lab.win64.side_effect = lambda name: {"host": host, "guest": guest}[name]
            lab.debug.return_value = (True, "ok")
            self.assertTrue(scenario.start_native_trace(lab, checks, "join", name="guest"))
            self.assertFalse(guest_trace.exists())
            self.assertEqual((host / "TheysGone-trace.txt").read_text(), "host trace")
            trace = "# 10.1 s, 2 unique class.function pairs (per object)\n2 SomeClass.SomeFunction\n"
            guest_trace.write_text(trace, encoding="utf-8")
            self.assertTrue(scenario.finish_native_trace(lab, checks, "join", name="guest"))
            self.assertEqual((out / "guest-trace-native-join.txt").read_text(), trace)
            self.assertEqual(lab.debug.call_args_list, [mock.call("guest", "trace-on"),
                                                        mock.call("guest", "trace-off", timeout=120)])

    def test_native_loading_context_requires_a_live_generator_in_the_latest_trace(self):
        lab, checks = mock.Mock(), scenario.Checks()
        event = ("research: trace +1.000s loading event UI_LoadingScreenWidget_C.Construct on widget"
                 " ambient-tick=[AmbientSpawnGenerator_C generator] controller=[PlayerController remote]"
                 " connection=[SteamNetConnection connection]; caller: exe+0x59a5f0\n")
        lab.log_text.return_value = ("research: ProcessEvent trace started\n" + event +
                                     "research: ProcessEvent trace started\n")
        scenario.check_native_loading_ambient_context(lab, checks)
        self.assertEqual(checks.items[-1].state, "SKIP")
        lab.log_text.return_value += event
        scenario.check_native_loading_ambient_context(lab, checks)
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertIn("controller=PlayerController remote", checks.items[-1].detail)
        lab.log_text.return_value = ("research: ProcessEvent trace started\n" +
                                     event.replace("controller=[PlayerController remote]", "controller=[<stale>]"))
        scenario.check_native_loading_ambient_context(lab, checks)
        self.assertEqual(checks.items[-1].state, "SKIP")

    def test_native_loading_state_samples_require_fresh_timed_matching_generator(self):
        lab, checks = mock.Mock(), scenario.Checks()
        start = "research: ProcessEvent trace started\n"
        sample = ("research: ambient loading state +4.500s generator=[Generator one] "
                  "stateRaw=2 startedRaw=1 sample=tick\n")
        later = ("research: ambient loading state +9.500s generator=[Generator one] "
                 "stateRaw=3 startedRaw=1 sample=trace-off\n")
        lab.log_text.return_value = start + sample + later + start + sample
        scenario.check_native_loading_state_samples(lab, checks, "guest")
        self.assertEqual(checks.items[-1].state, "SKIP")
        lab.log_text.return_value += later.replace("Generator one", "Generator two")
        scenario.check_native_loading_state_samples(lab, checks, "guest")
        self.assertEqual(checks.items[-1].state, "SKIP")
        lab.log_text.return_value += later
        scenario.check_native_loading_state_samples(lab, checks, "guest")
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertEqual(checks.items[-1].name, "guest loading generator state sampled over time")
        self.assertIn("stateRaw=2->3", checks.items[-1].detail)
        self.assertIn("2 samples (1 tick)", checks.items[-1].detail)

    def test_native_loading_tick_context_requires_matching_fresh_trace_and_restored_hook(self):
        lab, checks = mock.Mock(), scenario.Checks()
        start = "research: ProcessEvent trace started\n"
        tick = ("research: ambient loading state +4.500s generator=[Generator one] "
                "stateRaw=3 startedRaw=1 sample=tick world-singleton=same local-generator=other world-local=other "
                "actor-tick=true caller: exe+0x262372d\n")
        final = ("research: ambient loading state +36.500s generator=[Generator one] "
                 "stateRaw=3 startedRaw=1 sample=trace-off world-singleton=other local-generator=other "
                 "world-local=same actor-tick=false caller:\n")
        removed = "research: ambient trace removed\n"
        for trace in (start + tick + final + removed + start,
                      start + tick + final.replace("Generator one", "Generator two") + removed,
                      start + tick + final,
                      start + tick + final + removed + "research: ambient trace could not be removed: Tick slot changed\n"):
            with self.subTest(trace=trace):
                lab.log_text.return_value = trace
                scenario.check_native_loading_tick_context(lab, checks, "host")
                self.assertEqual([item.state for item in checks.items[-2:]], ["SKIP", "SKIP"])
        lab.log_text.return_value = start + tick + final + removed
        scenario.check_native_loading_tick_context(lab, checks, "host")
        self.assertEqual([item.state for item in checks.items[-2:]], ["PASS", "PASS"])
        self.assertIn("world=same->other; local=other->other; world-local=other->same; 1 tick samples",
                      checks.items[-2].detail)
        self.assertIn("actor-tick=true->false", checks.items[-1].detail)

        lab.log_text.return_value = (start + tick + final.replace("world-singleton=other", "world-singleton=unavailable")
                                     .replace("actor-tick=false", "actor-tick=?") + removed)
        scenario.check_native_loading_tick_context(lab, checks, "host")
        self.assertEqual([item.state for item in checks.items[-2:]], ["SKIP", "SKIP"])

        lab.log_text.return_value = start + tick + final.replace(" actor-tick=false", "") + removed
        scenario.check_native_loading_tick_context(lab, checks, "host")
        self.assertEqual([item.state for item in checks.items[-2:]], ["PASS", "SKIP"])

    def test_native_loading_checks_accept_extended_trace_and_ignore_local_generator(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.log_text.return_value = (
            "research: ProcessEvent trace started\n"
            "research: ambient local state +1.000s generator=[Local generator] stateRaw=3 startedRaw=1 "
            "sample=tick world-singleton=same local-generator=same world-local=same actor-tick=true "
            "caller: exe+0x262372d target=local tick-calls=1 last-delta=0.0160\n"
            "research: ambient loading state +4.500s generator=[Loading generator] stateRaw=2 startedRaw=1 "
            "sample=tick world-singleton=same local-generator=other world-local=other actor-tick=true "
            "caller: exe+0x262372d target=loading tick-calls=1 last-delta=0.0160\n"
            "research: ambient loading state +36.500s generator=[Loading generator] stateRaw=3 startedRaw=1 "
            "sample=trace-off world-singleton=other local-generator=other world-local=same actor-tick=true "
            "caller: target=loading tick-calls=1 last-delta=0.0160\n"
            "research: ambient trace removed\n"
        )
        scenario.check_native_loading_state_samples(lab, checks, "host")
        scenario.check_native_loading_tick_context(lab, checks, "host")
        self.assertEqual([item.state for item in checks.items], ["PASS", "PASS", "PASS"])
        self.assertIn("Loading generator", checks.items[0].detail)
        self.assertIn("stateRaw=2->3", checks.items[0].detail)

    def test_native_loading_tick_timing_classifies_hooked_calls_around_pin(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.log_text.return_value = (
            "research: ProcessEvent trace started\n"
            "research: ambient loading tick generator=[Generator] call=1 enter=+4.600000s exit=+4.610000s "
            "world-enter=same world-exit=same caller: exe+0x262372d\n"
            "research: trace controller singleton pin enter=+4.700000s exit=+4.700100s\n"
            "research: ambient loading tick generator=[Generator] call=2 enter=+4.690000s exit=+4.710000s "
            "world-enter=same world-exit=other caller: exe+0x262372d\n"
            "research: ambient loading tick generator=[Generator] call=3 enter=+4.800000s exit=+4.810000s "
            "world-enter=other world-exit=other caller: exe+0x294eaeb\n"
            "research: ambient loading state +5.000s generator=[Generator] stateRaw=3 startedRaw=1 "
            "sample=trace-off world-singleton=other local-generator=other world-local=same actor-tick=true "
            "caller: target=loading tick-calls=3 last-delta=0.0160\n"
            "research: ambient trace removed\n"
        )
        scenario.check_native_loading_tick_timing(lab, checks, "host")
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertIn("3 hooked calls; before=1 overlap=1 after=1", checks.items[-1].detail)

    def test_native_loading_tick_timing_rejects_incomplete_evidence(self):
        lab, checks = mock.Mock(), scenario.Checks()
        start = "research: ProcessEvent trace started\n"
        pin = "research: trace controller singleton pin enter=+4.700000s exit=+4.700100s\n"
        tick = ("research: ambient loading tick generator=[Generator] call=1 enter=+4.600000s exit=+4.610000s "
                "world-enter=same world-exit=same caller: exe+0x262372d\n")
        final = ("research: ambient loading state +5.000s generator=[Generator] stateRaw=3 startedRaw=1 "
                 "sample=trace-off world-singleton=other local-generator=other world-local=same actor-tick=true "
                 "caller: target=loading tick-calls=1 last-delta=0.0160\n")
        removed = "research: ambient trace removed\n"
        for trace in (start + tick + final + removed,
                      start + pin + tick + final.replace("tick-calls=1", "tick-calls=2") + removed,
                      start + pin + tick.replace("exe+0x262372d", "") + final + removed,
                      start + pin + tick.replace("world-enter=same", "world-enter=unavailable") + final + removed,
                      start + pin + tick.replace("4.600000", "4.6.00000") + final + removed,
                      start + pin + pin.replace("4.700000", "4.7.00000") + tick + final + removed,
                      start + pin + tick + final.replace("+5.000s", "+5.0.00s") + final + removed,
                      start + pin + tick + final + removed + "ambient loading tick log limit reached\n",
                      start + pin + tick + final + removed + "ambient trace could not be removed\n",
                      start + pin + tick + final + removed + start):
            with self.subTest(trace=trace):
                lab.log_text.return_value = trace
                scenario.check_native_loading_tick_timing(lab, checks, "guest")
                self.assertEqual(checks.items[-1].state, "SKIP")

    def test_native_pause_probe_requires_one_fresh_successful_sample(self):
        lab, checks = mock.Mock(), scenario.Checks()
        line = "menu time: wheel=0 request=-1 scale=1.0000 global=1.0000 paused=1 camera-tick=0 focus-request=-1\n"
        lab.log_text.side_effect = [line, line]
        lab.debug.return_value = (True, "ok")
        self.assertIsNone(scenario.native_pause_sample(lab, checks, "host", "joined"))
        self.assertEqual(checks.items[-1].state, "SKIP")

        lab.log_text.side_effect = ["old\n", "old\n" + line]
        self.assertTrue(scenario.native_pause_sample(lab, checks, "host", "joined"))
        self.assertEqual(checks.items[-1].state, "PASS")
        self.assertIn("paused=1", checks.items[-1].detail)

        lab.log_text.side_effect = ["", line]
        lab.debug.return_value = (False, "probe failed")
        self.assertIsNone(scenario.native_pause_sample(lab, checks, "host", "joined"))
        self.assertEqual((checks.items[-1].state, checks.items[-1].detail), ("SKIP", "probe failed"))

    def test_native_loading_trace_stops_on_failed_connect_and_disconnects_safely(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        lab.debug.side_effect = lambda name, command, **kwargs: (command != "net-connect", "test")
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                native_presentation_stage=mock.Mock(), end_native_debug=mock.Mock()),
              mock.patch.object(scenario, "start_native_trace", return_value=True) as start,
              mock.patch.object(scenario, "finish_native_trace", return_value=True) as finish,
              mock.patch.object(scenario, "disconnect_native_during_cleanup", return_value=True) as disconnect,
              mock.patch.object(scenario.time, "sleep")):
            scenario.SCENARIOS["native-loading-trace"](lab, checks)
        self.assertEqual(start.call_args_list, [mock.call(lab, checks, "listener"), mock.call(lab, checks, "join"),
                                                mock.call(lab, checks, "join", name="guest")])
        self.assertEqual(finish.call_args_list, [mock.call(lab, checks, "listener"),
                                                 mock.call(lab, checks, "join", name="guest"),
                                                 mock.call(lab, checks, "join")])
        disconnect.assert_called_once_with(lab, checks, join_observed=False)
        self.assertNotIn("net-possess", [call.args[1] for call in lab.debug.call_args_list])
        self.assertEqual(lab.quit_blocked, {})

    def test_native_loading_trace_restores_host_if_guest_trace_cannot_start(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        lab.debug.return_value = (True, "ok")
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                native_presentation_stage=mock.Mock(), end_native_debug=mock.Mock()),
              mock.patch.object(scenario, "start_native_trace", side_effect=[True, True, False]),
              mock.patch.object(scenario, "finish_native_trace", return_value=True) as finish,
              mock.patch.object(scenario, "disconnect_native_during_cleanup") as disconnect,
              mock.patch.object(scenario.time, "sleep")):
            scenario.SCENARIOS["native-loading-trace"](lab, checks)
        self.assertEqual(finish.call_args_list, [mock.call(lab, checks, "listener"), mock.call(lab, checks, "join")])
        self.assertNotIn("net-connect", [call.args[1] for call in lab.debug.call_args_list])
        disconnect.assert_not_called()
        self.assertEqual(lab.quit_blocked, {})

    def test_native_loading_trace_restores_host_if_guest_trace_cannot_stop(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        lab.debug.return_value = (True, "ok")
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                native_presentation_stage=mock.Mock(), end_native_debug=mock.Mock()),
              mock.patch.object(scenario, "wait_log", return_value="research: LoadMap intercept done"),
              mock.patch.object(scenario, "start_native_trace", return_value=True),
              mock.patch.object(scenario, "finish_native_trace", side_effect=[True, False, True]) as finish,
              mock.patch.object(scenario, "disconnect_native_during_cleanup", return_value=True) as disconnect,
              mock.patch.object(scenario.time, "sleep")):
            scenario.SCENARIOS["native-loading-trace"](lab, checks)
        self.assertEqual(finish.call_args_list, [mock.call(lab, checks, "listener"),
                                                 mock.call(lab, checks, "join", name="guest"),
                                                 mock.call(lab, checks, "join")])
        disconnect.assert_called_once_with(lab, checks, join_observed=True)
        self.assertEqual(lab.quit_blocked, {})

    def test_native_loading_trace_checks_joined_input_without_takeover(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        lab.debug.return_value = (True, "ok")
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                wait_log=mock.Mock(return_value="research: LoadMap intercept done"),
                native_probe=mock.Mock(return_value="probe"), native_client_connections=mock.Mock(return_value=1),
                native_server_connection=mock.Mock(return_value="connection"), native_proxies=mock.Mock(return_value=1),
                native_presentation_stage=mock.Mock(), end_native_debug=mock.Mock()),
              mock.patch.object(scenario, "start_native_trace", return_value=True),
              mock.patch.object(scenario, "finish_native_trace", return_value=True),
              mock.patch.object(scenario, "native_pause_sample", side_effect=[False, False, True, False]) as pause,
              mock.patch.object(scenario, "native_presentation_host_input") as host_input,
              mock.patch.object(scenario, "disconnect_native_during_cleanup", return_value=True) as disconnect,
              mock.patch.object(scenario.time, "sleep")):
            scenario.SCENARIOS["native-loading-trace"](lab, checks)
        self.assertEqual(pause.call_args_list, [mock.call(lab, checks, "host", "listener"),
                                                mock.call(lab, checks, "guest", "listener"),
                                                mock.call(lab, checks, "host", "joined"),
                                                mock.call(lab, checks, "guest", "joined")])
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["host remains unpaused after native join"], "FAIL")
        self.assertEqual(states["guest remains unpaused after native join"], "PASS")
        host_input.assert_called_once_with(lab, checks, "joined", key="s")
        disconnect.assert_called_once_with(lab, checks, join_observed=True)
        self.assertNotIn("net-possess", [call.args[1] for call in lab.debug.call_args_list])

    def test_native_loading_pause_comparison_skips_invalid_baselines_or_missing_samples(self):
        for readings in ([True, None, False, False], [False, False, None, None]):
            with self.subTest(readings=readings):
                lab, checks = mock.Mock(), scenario.Checks()
                lab.quit_blocked = {}
                lab.log_text.return_value = ""
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
                lab.debug.return_value = (True, "ok")
                with (mock.patch.multiple(
                        scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                        steam_identity=mock.Mock(return_value="11111111111111111"),
                        wait_log=mock.Mock(return_value="research: LoadMap intercept done"),
                        native_probe=mock.Mock(return_value="probe"), native_client_connections=mock.Mock(return_value=1),
                        native_server_connection=mock.Mock(return_value="connection"),
                        native_proxies=mock.Mock(return_value=1), native_presentation_stage=mock.Mock(),
                        native_presentation_host_input=mock.Mock(), end_native_debug=mock.Mock()),
                      mock.patch.object(scenario, "start_native_trace", return_value=True),
                      mock.patch.object(scenario, "finish_native_trace", return_value=True),
                      mock.patch.object(scenario, "native_pause_sample", side_effect=readings),
                      mock.patch.object(scenario, "disconnect_native_during_cleanup", return_value=True),
                      mock.patch.object(scenario.time, "sleep")):
                    scenario.SCENARIOS["native-loading-trace"](lab, checks)
                states = {item.name: item.state for item in checks.items}
                self.assertEqual(states["host remains unpaused after native join"], "SKIP")
                self.assertEqual(states["guest remains unpaused after native join"], "SKIP")

    def test_combat_rejects_spawn_acknowledgement_for_the_wrong_count(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.debug.return_value = (True, "ok")
        lab.log_text.side_effect = ["", "research: spawn-horde: requested 9 from SpawnType.Swarmer, returned true"]
        remote = {"name": "guest", "role": 3, "connection": "SteamNetConnection", "damageable": True,
                  "health": 100, "local": False}
        driven = {"name": "proxy", "role": 2, "health": 100}
        with (mock.patch.object(scenario, "native_diag", side_effect=[[remote], [driven]]),
              mock.patch.object(scenario, "native_probe", return_value=""),
              mock.patch.object(scenario, "check_native_save_block", return_value=True)):
            scenario.check_native_combat(lab, checks)
        states = {item.name: item.state for item in checks.items}
        self.assertEqual(states["combat: ambient generator accepts the spawn request"], "FAIL")
        lab.shot.assert_not_called()
        self.assertEqual(checks.verdict(), "FAIL")

    def test_guest_protection_is_rearmed_only_after_the_original_session_ends(self):
        lab, checks = mock.Mock(), scenario.Checks()
        prefix = "older log"
        ended = prefix + "debug: session ended; original damage and saving state restored\n"
        unsettled = "debug: status active=0 playerHealth=100 currentPawn=false savingBlocked=? settled=false\n"
        settled = unsettled.replace("settled=false", "settled=true")
        status = "debug: status active=1 playerHealth=100 owned=0 currentPawn=true savingBlocked=true\n"
        ready = ended + unsettled + settled
        lab.log_text.side_effect = [ended, ended, ended + unsettled, ended + unsettled, ready, ready, ready + status]
        lab.debug.return_value = (True, "saving blocked")
        with mock.patch.object(scenario.time, "sleep"):
            self.assertTrue(scenario.protect_native_guest_after_takeover(lab, checks, len(prefix)))
        self.assertEqual(lab.debug.call_args_list, [mock.call("guest", "status"), mock.call("guest", "status"),
                                                   mock.call("guest", "begin"), mock.call("guest", "status")])
        with mock.patch.object(scenario, "lab_wait", return_value=None):
            lab.debug.reset_mock()
            self.assertFalse(scenario.protect_native_guest_after_takeover(lab, scenario.Checks(), len(prefix)))
            lab.debug.assert_not_called()
        with mock.patch.object(scenario, "lab_wait", side_effect=[True, None]):
            lab.debug.reset_mock()
            self.assertFalse(scenario.protect_native_guest_after_takeover(lab, scenario.Checks(), len(prefix)))
            lab.debug.assert_not_called()

    def test_native_save_block_requires_fresh_current_pawn_and_blocked_saving(self):
        prefix = "debug: status active=1 playerHealth=100 currentPawn=true savingBlocked=true\n"
        for suffix, expected in (("debug: status active=1 playerHealth=100 currentPawn=true savingBlocked=true\n", True),
                                 ("debug: status active=1 playerHealth=100 currentPawn=false savingBlocked=true\n", False),
                                 ("debug: status active=1 playerHealth=100 currentPawn=true savingBlocked=false\n", False),
                                 ("", False)):
            with self.subTest(suffix=suffix):
                lab = mock.Mock()
                lab.log_text.side_effect = [prefix, prefix + suffix]
                lab.debug.return_value = (True, "ok")
                self.assertEqual(scenario.check_native_save_block(lab, scenario.Checks(), "guest"), expected)

    def test_cleanup_disconnects_only_the_joined_world_driver_and_verifies_both_ends(self):
        world = ("WORLD World /Game/Maps/ORWorld/ORWorld.ORWorld NetDriver={} DemoNetDriver=null "
                 "NetworkManager=GameNetworkManager /Game/P.Manager")
        driver = "SteamNetDriver /Engine/Transient.SteamNetDriver_0"
        connected = (world.format(driver) + "\n"
                     f"NETDRIVER {driver} ServerConnection=SteamNetConnection /Engine/Conn ClientConnections=0")
        detached = world.format("null") + "\n" + connected.split("\n")[1]
        host = world.format(driver) + "\n" + f"NETDRIVER {driver} ServerConnection=null ClientConnections=0"
        lab, checks = mock.Mock(), scenario.Checks()
        lab.debug.return_value = (True, "ok")
        with (mock.patch.object(scenario, "native_probe", side_effect=[connected, detached, host]),
              mock.patch.object(scenario.time, "sleep") as sleep):
            self.assertTrue(scenario.disconnect_native_during_cleanup(lab, checks, join_observed=False))
        lab.debug.assert_called_once_with("guest", "net-disconnect", timeout=40)
        sleep.assert_called_once_with(30)
        self.assertEqual(checks.verdict(), "PASS")

        lab.debug.reset_mock()
        wrong_world = connected.replace("NetDriver=" + driver, "NetDriver=SteamNetDriver /Engine/Other")
        with mock.patch.object(scenario, "native_probe", return_value=wrong_world):
            self.assertFalse(scenario.disconnect_native_during_cleanup(lab, scenario.Checks(), join_observed=True))
        lab.debug.assert_not_called()

    def test_cleanup_does_not_treat_an_unobserved_join_as_disconnected(self):
        world = ("WORLD World /Game/Maps/ORWorld/ORWorld.ORWorld NetDriver=null DemoNetDriver=null "
                 "NetworkManager=GameNetworkManager /Game/P.Manager")
        lab, checks = mock.Mock(), scenario.Checks()
        with mock.patch.object(scenario, "native_probe", return_value=world):
            self.assertFalse(scenario.disconnect_native_during_cleanup(lab, checks, join_observed=False))
        lab.debug.assert_not_called()
        self.assertEqual(checks.verdict(), "FAIL")

    def test_failed_or_unacknowledged_connect_keeps_unsafe_clones_running(self):
        for failure in ("error reply", "command timeout", "join timeout"):
            with self.subTest(failure=failure):
                lab, checks = mock.Mock(), scenario.Checks()
                lab.quit_blocked = {}
                lab.log_text.return_value = ""
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")

                def debug(_name, command, **_kwargs):
                    if command == "net-connect":
                        if failure == "error reply":
                            return False, "no acknowledgement"
                        if failure == "command timeout":
                            raise TimeoutError("no acknowledgement")
                    return True, "ok"

                lab.debug.side_effect = debug
                with (mock.patch.object(scenario, "distinct_steam_users", return_value=(True, "")),
                      mock.patch.object(scenario, "steam_identity", return_value="11111111111111111"),
                      mock.patch.object(scenario, "wait_log", return_value=None),
                      mock.patch.object(scenario, "disconnect_native_during_cleanup", return_value=False) as cleanup,
                      mock.patch.object(scenario, "end_native_debug") as end_debug):
                    if failure == "command timeout":
                        with self.assertRaisesRegex(TimeoutError, "no acknowledgement"):
                            scenario.scenario_native_join(lab, checks)
                    else:
                        scenario.scenario_native_join(lab, checks)
                cleanup.assert_called_once_with(lab, checks, join_observed=False)
                end_debug.assert_not_called()
                self.assertEqual(set(lab.quit_blocked), {"host", "guest"})

    def test_failed_or_unreadable_cleanup_retains_both_running_clones(self):
        for cleanup in (False, RuntimeError("probe failed")):
            with self.subTest(cleanup=cleanup):
                lab, checks = mock.Mock(), scenario.Checks()
                lab.quit_blocked = {}
                lab.log_text.return_value = ""
                lab.debug.return_value = (True, "ok")
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
                with (mock.patch.object(scenario, "distinct_steam_users", return_value=(True, "")),
                      mock.patch.object(scenario, "steam_identity", return_value="11111111111111111"),
                      mock.patch.object(scenario, "wait_log", return_value="joined"),
                      mock.patch.object(scenario, "native_probe", return_value="probe"),
                      mock.patch.object(scenario, "native_client_connections", return_value=1),
                      mock.patch.object(scenario, "native_server_connection", return_value="connection"),
                      mock.patch.object(scenario, "native_proxies", return_value=1),
                      mock.patch.object(scenario, "lab_wait", return_value={"pawn": True}),
                      mock.patch.object(scenario, "protect_native_guest_after_takeover", return_value=False),
                      mock.patch.object(scenario, "native_revert", return_value=(True, "ok")),
                      mock.patch.object(scenario, "disconnect_native_during_cleanup",
                                        side_effect=cleanup if isinstance(cleanup, Exception) else None,
                                        return_value=cleanup),
                      mock.patch.object(scenario, "end_native_debug") as end_debug,
                      mock.patch.object(scenario.time, "sleep")):
                    if isinstance(cleanup, Exception):
                        with self.assertRaisesRegex(RuntimeError, "probe failed"):
                            scenario.scenario_native_join(lab, checks)
                    else:
                        scenario.scenario_native_join(lab, checks)
                self.assertEqual(set(lab.quit_blocked), {"host", "guest"})
                end_debug.assert_not_called()

    def test_native_join_stops_when_the_rearmed_guest_is_not_save_blocked(self):
        lab, checks = mock.Mock(), scenario.Checks()
        lab.quit_blocked = {}
        lab.log_text.return_value = ""
        lab.debug.return_value = (True, "ok")
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="", stderr="")
        save_check = mock.Mock(side_effect=[True, False])
        walk = mock.Mock()
        with (mock.patch.multiple(
                scenario, distinct_steam_users=mock.Mock(return_value=(True, "")),
                steam_identity=mock.Mock(return_value="11111111111111111"),
                wait_log=mock.Mock(return_value="joined"), native_probe=mock.Mock(return_value="probe"),
                native_client_connections=mock.Mock(return_value=1),
                native_server_connection=mock.Mock(return_value="connection"), native_proxies=mock.Mock(return_value=1),
                lab_wait=mock.Mock(return_value={"pawn": True}),
                protect_native_guest_after_takeover=mock.Mock(return_value=True), check_native_save_block=save_check,
                check_native_walk=walk, native_revert=mock.Mock(return_value=(True, "ok")),
                disconnect_native_during_cleanup=mock.Mock(return_value=True), end_native_debug=mock.Mock()),
              mock.patch.object(scenario.time, "sleep")):
            scenario.scenario_native_join(lab, checks)
        self.assertEqual([call.args[2] for call in save_check.call_args_list], ["host", "guest"])
        walk.assert_not_called()
        self.assertEqual(lab.quit_blocked, {})

    def test_stop_all_does_not_quit_or_stop_an_unsafe_native_session(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.instances = ["host", "guest"]
        lab.quit_blocked = {"host": "disconnect unverified", "guest": "disconnect unverified"}
        lab.quit_via_menu, lab.sh = mock.Mock(), mock.Mock()
        checks = scenario.Checks()
        self.assertEqual(lab.stop_all(checks), {"host": False, "guest": False})
        lab.quit_via_menu.assert_not_called()
        lab.sh.assert_not_called()
        self.assertEqual(checks.verdict(), "FAIL")


class NativeListenerTests(unittest.TestCase):
    def test_listener_must_be_idle_and_owned_by_the_world(self):
        world = ("WORLD World /Game/World NetDriver=SteamNetDriver /Engine/SteamNetDriver_0 DemoNetDriver=null "
                 "NetworkManager=GameNetworkManager /Game/World.Manager")
        driver = "NETDRIVER SteamNetDriver /Engine/SteamNetDriver_0 ServerConnection=null ClientConnections=0"
        self.assertTrue(scenario.native_idle_listener(world + "\n" + driver))
        self.assertFalse(scenario.native_idle_listener(driver))
        self.assertFalse(scenario.native_idle_listener(world + "\n" + driver.replace("Connections=0", "Connections=1")))
        self.assertFalse(scenario.native_idle_listener(world.replace("SteamNetDriver_0", "Other") + "\n" + driver))
        self.assertFalse(scenario.native_idle_listener(world.replace("GameNetworkManager /Game/World.Manager", "null")
                                                       + "\n" + driver))

    def test_listener_probe_uses_non_dropping_host_settings(self):
        for result in ("idle", "connected", "replaced", "missing"):
            with self.subTest(after_hold=result), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                game = root / "game"
                game.mkdir()
                probe = (
                    "WORLD World /Game/World NetDriver=SteamNetDriver /Engine/SteamNetDriver_0 DemoNetDriver=null "
                    "NetworkManager=GameNetworkManager /Game/World.Manager\n"
                    "NETDRIVER SteamNetDriver /Engine/SteamNetDriver_0 ServerConnection=null ClientConnections=0\n"
                )
                probe_count = 0

                def debug(_name, command, **_kwargs):
                    nonlocal probe_count
                    if command == "net-probe":
                        probe_count += 1
                        if probe_count == 1 or result != "missing":
                            contents = probe
                            if probe_count == 2 and result == "connected":
                                contents = probe.replace("ClientConnections=0", "ClientConnections=1")
                            elif probe_count == 2 and result == "replaced":
                                contents = probe.replace("SteamNetDriver_0", "SteamNetDriver_1")
                            (game / "TheysGone-net.txt").write_text(contents)
                    return True, "ok"

                lab = mock.Mock(out=root)
                lab.win64.return_value = game
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                lab.debug.side_effect = debug
                lab.log_text.return_value = "network: Steam ready as 11111111111111111 on Days Gone using SteamNetworkingMessages"
                lab.shot.return_value = True
                lab.snapshot.return_value = {
                    "pawn": True, "guest": False, "connected": False, "black": False, "health": 100,
                    "save": {"guard": False, "loading": False, "verifying": False},
                }
                checks = scenario.Checks()
                with mock.patch.object(scenario.time, "sleep") as sleep:
                    scenario.scenario_native_listener(lab, checks)
                sleep.assert_called_once_with(60)
                self.assertEqual(checks.gameplay_verdict(), "PASS" if result == "idle" else "FAIL")
                self.assertEqual(probe_count, 2)
                self.assertTrue((root / "host-native-net.txt").is_file())
                self.assertEqual((root / "host-native-net-after-hold.txt").is_file(), result != "missing")
                lab.shot.assert_called_once_with("host", "listener-after-hold")
                lab.sh.assert_any_call("config", "host", "Research.DropStreamingStatus=0",
                                       "Research.DropLevelVisibility=0")
                commands = [call.args[1] for call in lab.debug.call_args_list]
                self.assertIn("net-listen", commands)
                self.assertNotIn("net-connect", commands)

    def test_filtered_listener_enables_both_drops(self):
        lab = mock.Mock()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = "steam: Steam is not initialized (no Steam user)"
        scenario.SCENARIOS["native-listener-drops"](lab, scenario.Checks())
        lab.sh.assert_any_call("config", "host", "Research.DropStreamingStatus=1",
                               "Research.DropLevelVisibility=1")

    def test_missing_host_steam_user_skips_listen(self):
        lab = mock.Mock()
        lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
        lab.debug.return_value = (True, "ok")
        lab.log_text.return_value = "steam: Steam is not initialized (no Steam user)"
        checks = scenario.Checks()
        scenario.scenario_native_listener(lab, checks)
        self.assertEqual(checks.gameplay_verdict(), "INCOMPLETE")
        commands = [call.args[1] for call in lab.debug.call_args_list]
        self.assertNotIn("net-listen", commands)
        checked = mock.call.check_saves(checks, "host", "host saves unchanged during the protected probe")
        ended = mock.call.debug("host", "end", timeout=40)
        self.assertLess(lab.method_calls.index(checked), lab.method_calls.index(ended))


class NativeLoadingSuppressionTests(unittest.TestCase):
    def test_uses_the_latest_trace_summary(self):
        log = (
            "research: native loading request summary calls=0 suppressed=0\n"
            "research: native loading request summary calls=3 suppressed=2\n"
        )
        self.assertEqual(scenario.native_loading_suppression_counts(log), (3, 2))
        self.assertIsNone(scenario.native_loading_suppression_counts(""))

    def test_reads_departed_controller_cleanup_summary(self):
        log = (
            "research: native lifecycle: departed controller <destroyed> generators=0 destroy-requests=0 reaped=0\n"
            "research: native lifecycle: departed controller <destroyed> generators=1 destroy-requests=1 reaped=1\n"
        )
        self.assertEqual(scenario.native_remote_cleanup_summary(log), (1, 1))
        self.assertIsNone(scenario.native_remote_cleanup_summary(""))


class ReplicaRebuildTests(unittest.TestCase):
    def test_only_partial_human_npc_replica_rebuilds_match(self):
        log = "\n".join((
                "enemies: replica 10 m_mod_head_morph with 484 bones and 1 parts; rebuilt once the rest has loaded",
                "enemies: replica 9 f_mod_head_morph with 485 bones and 3 parts",
                "enemies: replica 8 swarmer_horde_c with 136 bones and 0 parts; rebuilt once the rest has loaded",
                "enemies: replica 11 f_mod_head_morph with 485 bones and 2 parts; rebuilt once the rest has loaded",
        ))
        self.assertEqual(scenario.partial_human_replica_rebuilds(log), 2)

    def test_spawn_horde_requires_the_native_return_value_to_be_true(self):
        prefix = "research: spawn-horde: requested 14 from SpawnType.Marauder, returned "
        self.assertTrue(scenario.spawn_horde_accepted(prefix + "true", 14))
        self.assertFalse(scenario.spawn_horde_accepted(prefix + "false", 14))
        self.assertFalse(scenario.spawn_horde_accepted(prefix + "true", 8))

    def test_marauder_count_uses_only_selected_live_ai(self):
        log = "\n".join((
            "crowd-probe: AI pawn MarauderPawn_C: selected x12",
            "crowd-probe: AI pawn MarauderPawn_C: parked in a pool x8",
            "crowd-probe: AI pawn SwarmerPawn_C: selected x4",
        ))
        self.assertEqual(scenario.selected_marauder_count(log), 12)

    def test_replica_rebuild_scenario_is_available(self):
        self.assertIn("replica-rebuild", scenario.SCENARIOS)

    def test_host_survival_window_requires_fresh_responsive_snapshots(self):
        lab = mock.Mock()
        lab.log_text.return_value = "[12:00:00.000] enemies: replica 1 m_mod_head_morph rebuilt"
        lab.snapshot.side_effect = [
            {"pawn": True, "health": 100, "connected": True},
            {"pawn": True, "health": 100, "connected": True},
        ]
        with mock.patch.object(scenario.time, "monotonic", side_effect=[0, 0.5, 1]), \
                mock.patch.object(scenario.time, "sleep"):
            self.assertIsNotNone(scenario.host_survives_replica_rebuilds(lab, 0, duration=1))
        self.assertEqual(lab.snapshot.call_count, 2)

    def test_host_survival_window_fails_on_fault_or_unresponsive_snapshot(self):
        lab = mock.Mock()
        lab.snapshot.return_value = {"pawn": True, "health": 100, "connected": True}
        lab.log_text.return_value = "fault: exception 0xc0000005"
        self.assertIsNone(scenario.host_survives_replica_rebuilds(lab, 0))
        lab.log_text.return_value = ""
        lab.snapshot.return_value = None
        self.assertIsNone(scenario.host_survives_replica_rebuilds(lab, 0))


class SaveTreeTests(unittest.TestCase):
    def test_reports_changed_added_and_removed_files(self):
        before = {"a": "1", "b": "2", "c": "3"}
        self.assertEqual(scenario.tree_changes(before, {"a": "1", "b": "9", "d": "4"}), ["b", "c", "d"])
        self.assertEqual(scenario.tree_changes(before, dict(before)), [])

    def test_checked_baselines_and_changes_remain_in_the_archive(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            with mock.patch.object(scenario, "LAB", root):
                lab = scenario.Lab(root / "archive", root / "mod.asi")
                saves = lab.saves("guest")
                saves.mkdir(parents=True)
                (saves / "slot.sav").write_bytes(b"before")
                lab.guard_saves("guest")
                (saves / "slot.sav").write_bytes(b"after")
                checks = scenario.Checks()
                lab.check_saves(checks, "guest", "before solo play")
                history = json.loads((lab.out / "save-baselines.json").read_text())["history"]
                lab.commands.close()
            self.assertEqual(checks.verdict(), "FAIL")
            self.assertEqual([entry["event"] for entry in history], ["guard", "check"])
            self.assertNotEqual(history[0]["hashes"], history[1]["hashes"])
            self.assertEqual(history[1]["changes"], ["slot.sav"])

    def test_failed_or_unreadable_check_keeps_the_baseline_guarded(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.guarded = {"guest": {"slot.sav": "original"}}
        lab.observe_saves = mock.Mock(side_effect=OSError("cannot read saves"))
        with self.assertRaisesRegex(OSError, "cannot read saves"):
            lab.check_saves(scenario.Checks(), "guest", "save check")
        self.assertIn("guest", lab.guarded)
        lab.observe_saves = mock.Mock(return_value=["slot.sav"])
        self.assertFalse(lab.check_saves(scenario.Checks(), "guest", "save check"))
        self.assertIn("guest", lab.guarded)

    def test_native_save_check_can_retain_original_baseline(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            with mock.patch.object(scenario, "LAB", root):
                lab = scenario.Lab(root / "archive", root / "mod.asi")
                saves = lab.saves("guest")
                saves.mkdir(parents=True)
                (saves / "slot.sav").write_bytes(b"original")
                (saves / "profile.sav").write_bytes(b"old")
                lab.guard_saves("guest", allow=scenario.NATIVE_PROFILE)
                baseline = dict(lab.guarded["guest"])
                (saves / "profile.sav").write_bytes(b"new")
                self.assertTrue(lab.check_saves(scenario.Checks(), "guest", "during session",
                                                allow=scenario.NATIVE_PROFILE, retain=True))
                self.assertEqual(lab.guarded["guest"], baseline)
                self.assertEqual(lab.guarded_allow["guest"], scenario.NATIVE_PROFILE)
                (saves / "slot.sav").write_bytes(b"changed")
                self.assertFalse(lab.check_saves(scenario.Checks(), "guest", "after mutation",
                                                 allow=scenario.NATIVE_PROFILE, retain=True))
                lab.commands.close()


class LabPreflightTests(unittest.TestCase):
    @staticmethod
    def result(status, stdout="", stderr=""):
        return subprocess.CompletedProcess([], status, stdout=stdout, stderr=stderr)

    def test_idle_requires_no_visible_game_or_active_lab_service(self):
        cases = (
            ([self.result(1), self.result(0)], True),
            ([self.result(0, "123\n")], False),
            ([self.result(1), self.result(0, "theys-gone-lab-guest.service active running\n")], False),
        )
        for replies, expected in cases:
            with self.subTest(replies=replies), mock.patch.object(scenario.subprocess, "run", side_effect=replies):
                idle, detail = scenario.lab_idle()
                self.assertEqual(idle, expected, detail)

    def test_uncheckable_game_or_service_state_blocks_the_lab(self):
        cases = (
            [self.result(2, stderr="pgrep failed")],
            [self.result(1, stdout="unexpected process")],
            [self.result(1), self.result(1, stderr="systemctl failed")],
            [OSError("missing pgrep")],
            [self.result(1), subprocess.TimeoutExpired("systemctl", 10)],
        )
        for replies in cases:
            with self.subTest(replies=replies), mock.patch.object(scenario.subprocess, "run", side_effect=replies):
                idle, detail = scenario.lab_idle()
                self.assertFalse(idle)
                self.assertIn("cannot check", detail)

    def test_blocked_scenario_never_creates_or_touches_a_clone(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            base, lab_root, archive = root / "base", root / "lab", root / "archive"
            (base / scenario.SAVED).mkdir(parents=True)
            (base / scenario.SAVED / "base.sav").write_bytes(b"base")
            retained = lab_root / "guest" / "sentinel"
            retained.parent.mkdir(parents=True)
            retained.write_text("keep", encoding="utf-8")
            asi = root / "mod.asi"
            asi.write_bytes(b"mod")
            probe = mock.Mock()
            with (mock.patch.object(scenario, "BASE", base), mock.patch.object(scenario, "LAB", lab_root),
                  mock.patch.object(scenario, "lab_idle", return_value=(False, "game is running")),
                  mock.patch.dict(scenario.SCENARIOS, {"preflight-test": probe}),
                  mock.patch.object(scenario.Lab, "sh") as shell):
                code = scenario.run("preflight-test", asi, archive)
            out = next(archive.glob("preflight-test-*"))
            result = json.loads((out / "results.json").read_text(encoding="utf-8"))
            states = {item["name"]: item["state"] for item in result["checks"]}
            self.assertEqual(code, 2)
            self.assertEqual(result["verdict"], "INCOMPLETE")
            self.assertEqual(states["lab preflight"], "SKIP")
            self.assertEqual(states["base copy saves unchanged (no scenario games started)"], "PASS")
            self.assertEqual(retained.read_text(encoding="utf-8"), "keep")
            probe.assert_not_called()
            shell.assert_not_called()


class TitleSafetyTests(unittest.TestCase):
    def test_quit_row_must_be_the_last_row_of_the_active_main_page(self):
        state = "ui-probe: main-menu state cursor=3 max=3 options=3 mainPageActive=true firstLabel=CONTINUE\n"
        menu = ("ui-probe: main-menu instance MenuOptionNames_Text num=3 max=22 "
                "[CONTINUE | CO-OP | QUIT TO DESKTOP]\n")
        visible = "ui-probe: main-menu=widget viewport=true visibility=self-hit-test-invisible visible=true\n"
        hidden = visible.replace("viewport=true", "viewport=false").replace(
            "visibility=self-hit-test-invisible visible=true", "visibility=collapsed visible=false")
        page = state.replace("cursor=3", "cursor=1") + menu + visible
        self.assertEqual(scenario.title_row_position(page, "QUIT TO DESKTOP"), (1, 2))
        self.assertEqual(scenario.title_row_position(page, "CO-OP"), (1, 1))
        self.assertIsNone(scenario.title_row_position(page, "OPTIONS"))
        stale = (state.replace("cursor=3 max=3 options=3", "cursor=0 max=0 options=0")
                 .replace("mainPageActive=true", "mainPageActive=false") +
                 menu.replace("num=3 max=22 [CONTINUE | CO-OP | QUIT TO DESKTOP]", "num=0 max=0 []") + hidden)
        self.assertEqual(scenario.title_row_position(stale + page, "QUIT TO DESKTOP"), (1, 2))
        self.assertEqual(scenario.title_row_position(page + page.replace(visible, hidden), "QUIT TO DESKTOP"), (1, 2))
        for log in (
            state + menu + visible,
            page.replace("mainPageActive=true", "mainPageActive=false"),
            page.replace("QUIT TO DESKTOP", "NEW GAME"),
            page.replace("num=3", "num=2"),
            page + page,
            page + page.replace(visible, ""),
            page.replace(visible, hidden),
        ):
            with self.subTest(log=log):
                self.assertIsNone(scenario.title_row_position(log, "QUIT TO DESKTOP"))

    def test_screenshot_text_must_show_the_confirmation_and_warning(self):
        self.assertTrue(scenario.has_quit_confirmation("QUIT TO DESKTOP\nYou will lose any unsaved progress."))
        self.assertFalse(scenario.has_quit_confirmation("CONTINUE\nQUIT TO DESKTOP"))
        self.assertTrue(scenario.has_load_failure("LOAD FAILED\nUnable to load game."))
        self.assertFalse(scenario.has_load_failure("LOAD FAILED\nUnable to load profile."))
        self.assertTrue(scenario.has_join_warning("CO-OP JOIN BLOCKED\nSave sandbox failed.", "SANDBOX FAILED"))
        self.assertFalse(scenario.has_join_warning("THEYS GONE\nPRESS ANY KEY", "SANDBOX FAILED"))
        self.assertTrue(scenario.has_join_warning("CO-OP JOIN BLOCKED\nHost save failed.", "HOST SAVE FAILED"))
        self.assertFalse(scenario.has_join_warning("CO-OP JOIN BLOCKED\nSave sandbox failed.", "HOST SAVE FAILED"))
        self.assertTrue(scenario.has_join_warning("Host save failed; the session has ended.",
                                                 "HOST SAVE FAILED", "SESSION HAS ENDED"))
        self.assertFalse(scenario.has_join_warning("Host save failed.", "HOST SAVE FAILED", "SESSION HAS ENDED"))
        self.assertTrue(scenario.has_title_splash("PRESS ANY KEY\n'S GONE"))
        self.assertFalse(scenario.has_title_splash("THEYS GONE"))
        self.assertFalse(scenario.has_title_splash("PRESS ANY KEY"))
        self.assertFalse(scenario.has_title_splash("CONTINUE\nQUIT TO DESKTOP"))
        self.assertTrue(scenario.has_title_continue_prompt("FIGHT OR FLIGHT\nE CONTINUE"))
        self.assertFalse(scenario.has_title_continue_prompt("THEYS GONE\nPRESS ANY KEY TO CONTINUE"))
        self.assertFalse(scenario.has_title_continue_prompt("FIGHT OR FLIGHT"))
        self.assertTrue(scenario.has_title_menu("CONTINUE\nQUIT TO DESKTOP"))
        self.assertFalse(scenario.has_title_menu("QUIT TO DESKTOP\nunsaved progress"))
        self.assertFalse(scenario.has_title_menu("THEYS GONE\nPRESS ANY KEY TO CONTINUE"))

    def test_normal_coop_menu_requires_visible_rows_and_status(self):
        rows = "JOIN GAME\nPLAYER SETTINGS\nBACK\nCO-OP\n"
        self.assertTrue(scenario.has_normal_coop_menu(rows + "Steam unavailable - LAN only"))
        self.assertTrue(scenario.has_normal_coop_menu(rows + "Load your game to host, or join a friend"))
        self.assertFalse(scenario.has_normal_coop_menu(rows))
        self.assertFalse(scenario.has_normal_coop_menu(rows.replace("BACK", "") + "Steam unavailable - LAN only"))
        self.assertFalse(scenario.has_normal_coop_menu("CO-OP JOIN BLOCKED\nHost save failed."))

    def test_warning_screenshot_must_be_captured_and_readable(self):
        lab = mock.Mock(out=Path("/unused"))
        for captured, text, expected in (
            (True, "CO-OP JOIN BLOCKED\nSave sandbox failed.", "PASS"),
            (True, "CO-OP menu", "FAIL"),
            (False, "", "FAIL"),
            (True, RuntimeError("OCR unavailable"), "INCOMPLETE"),
        ):
            with self.subTest(captured=captured, text=text):
                lab.shot.return_value = captured
                checks = scenario.Checks()
                with mock.patch.object(scenario, "screenshot_text",
                                       side_effect=text if isinstance(text, Exception) else None,
                                       return_value=text), mock.patch.object(scenario.time, "sleep"):
                    scenario.check_warning_screenshot(lab, checks, "sandbox-warning-coop", "warning visible")
                self.assertEqual(checks.verdict(), expected)

    def test_warning_screenshot_waits_for_a_transient_splash_to_clear(self):
        lab = mock.Mock(out=Path("/unused"))
        lab.shot.return_value = True
        checks = scenario.Checks()
        with (mock.patch.object(scenario, "screenshot_text",
                                side_effect=["THEYS GONE\nPRESS ANY KEY", "JOIN BLOCKED\nHost save failed."]),
              mock.patch.object(scenario.time, "sleep")):
            scenario.check_warning_screenshot(lab, checks, "adoption-warning", "warning visible",
                                             "HOST SAVE FAILED")
        self.assertEqual(checks.verdict(), "PASS")
        self.assertEqual(lab.shot.call_count, 2)

    def test_title_splash_is_dismissed_only_after_ocr_identifies_it(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        state = {"pawn": False, "kind": "none", "connected": False, "titleMenu": True, "save": {"guard": False}}
        lab.snapshot = mock.Mock(return_value=state)
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        with (mock.patch.object(scenario, "screenshot_text",
                                side_effect=["THEYS GONE", "PRESS ANY KEY", "CONTINUE"]),
              mock.patch.object(scenario.time, "sleep")):
            actual, detail = lab.reveal_title("guest")
        self.assertEqual(actual, state)
        self.assertEqual(detail, "")
        lab.sh.assert_called_once_with("hold", "guest", "Down", "0.6")

    def test_title_cleanup_advances_a_safe_continue_tip_once_before_the_splash(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        unsafe = {"pawn": False, "kind": "none", "connected": False, "titleMenu": True,
                  "black": True, "save": {"guard": False, "loading": True}}
        safe = {**unsafe, "black": False, "save": {"guard": False, "loading": False}}
        ready = {**safe, "titleMenu": True}
        lab.snapshot = mock.Mock(side_effect=[unsafe, safe, safe, safe, ready])
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        lab.title_row_position = mock.Mock(return_value=None)
        text = iter(["FIGHT OR FLIGHT\nE CONTINUE",
                     "FIGHT OR FLIGHT\nE CONTINUE",
                     "FIGHT OR FLIGHT\nE CONTINUE",
                     "THEYS GONE\nPRESS ANY KEY",
                     "CONTINUE\nQUIT TO DESKTOP"])

        def read_text(_path, *, splash=False):
            return "" if splash else next(text)

        with (mock.patch.object(scenario, "screenshot_text",
                                side_effect=read_text),
              mock.patch.object(scenario.time, "sleep")):
            actual, detail = lab.reveal_title("host", allow_splash_menu=True)
        self.assertEqual((actual, detail), (ready, ""))
        self.assertEqual(lab.sh.call_args_list, [
            mock.call("hold", "host", "e", "0.6"),
            mock.call("hold", "host", "Down", "0.6"),
        ])

    def test_title_splash_is_not_repeatedly_navigated_while_transitioning(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        lab.snapshot = mock.Mock(return_value={"pawn": False, "kind": "none", "connected": False,
                                               "titleMenu": True, "save": {"guard": False}})
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        with (mock.patch.object(scenario, "screenshot_text",
                                side_effect=["THEYS GONE", "PRESS ANY KEY", "PRESS ANY KEY", "PRESS ANY KEY"]),
              mock.patch.object(scenario.time, "monotonic", side_effect=[0, 0, 9, 18, 31]),
              mock.patch.object(scenario.time, "sleep")):
            actual, detail = lab.reveal_title("guest", timeout=30)
        self.assertIsNone(actual)
        self.assertIn("did not become ready", detail)
        lab.sh.assert_called_once_with("hold", "guest", "Down", "0.6")

    def test_title_splash_retries_only_the_nonconfirming_key_before_the_menu_exists(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        state = {"pawn": False, "kind": "none", "connected": False, "titleMenu": False, "save": {"guard": False}}
        ready = {**state, "titleMenu": True}
        lab.snapshot = mock.Mock(side_effect=[state, state, ready])
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        with (mock.patch.object(scenario, "screenshot_text",
                                side_effect=["THEYS GONE\nPRESS ANY KEY", "THEYS GONE\nPRESS ANY KEY", "CONTINUE"]),
              mock.patch.object(scenario.time, "sleep")):
            actual, detail = lab.reveal_title("guest", allow_splash_menu=True)
        self.assertEqual((actual, detail), (ready, ""))
        self.assertEqual(lab.sh.call_args_list, [mock.call("hold", "guest", "Down", "0.6")] * 2)

    def test_title_splash_is_not_dismissed_without_both_texts(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        lab.snapshot = mock.Mock(return_value={"pawn": False, "kind": "none", "connected": False,
                                               "titleMenu": True, "save": {"guard": False}})
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        with (mock.patch.object(scenario, "screenshot_text", side_effect=["THEYS GONE", ""]),
              mock.patch.object(scenario.time, "monotonic", side_effect=[0, 0, 3]),
              mock.patch.object(scenario.time, "sleep")):
            actual, detail = lab.reveal_title("guest", timeout=2)
        self.assertIsNone(actual)
        self.assertIn("did not become ready", detail)
        lab.sh.assert_not_called()

    def test_verified_title_menu_can_be_used_beneath_a_splash_without_confirming(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        state = {"pawn": False, "kind": "none", "connected": False, "titleMenu": True, "save": {"guard": False}}
        lab.snapshot = mock.Mock(return_value=state)
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        lab.title_row_position = mock.Mock(return_value=(0, 6))
        with mock.patch.object(scenario, "screenshot_text", return_value="THEYS GONE\nPRESS ANY KEY"):
            actual, detail = lab.reveal_title("guest", allow_splash_menu=True)
        self.assertEqual(actual, state)
        self.assertIn("verified", detail)
        lab.title_row_position.assert_called_once_with("guest", "QUIT TO DESKTOP")
        lab.sh.assert_not_called()

    def test_title_navigation_stops_when_a_session_is_active(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.snapshot = mock.Mock(return_value={"pawn": False, "kind": "lan-join", "connected": True})
        lab.sh = mock.Mock()
        actual, detail = lab.reveal_title("guest", allow_splash_menu=True)
        self.assertIsNone(actual)
        self.assertIn("session started", detail)
        lab.sh.assert_not_called()

    def test_title_and_cleanup_stop_without_input_on_a_load_failure(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        lab.snapshot = mock.Mock(return_value={"pawn": False, "kind": "none", "connected": False,
                                               "black": True, "save": {"loading": True}})
        lab.shot = mock.Mock(return_value=True)
        lab.sh = mock.Mock()
        lab.debug = mock.Mock()
        lab.wait_for = mock.Mock()
        with (mock.patch.object(scenario, "screenshot_text", return_value="LOAD FAILED\nUnable to load game."),
              mock.patch.object(scenario.shutil, "which", return_value="/usr/bin/tesseract")):
            title, detail = lab.reveal_title("guest")
            self.assertIsNone(title)
            self.assertIn("LOAD FAILED", detail)
            ok, detail = lab.quit_via_menu("guest")
        self.assertFalse(ok)
        self.assertIn("LOAD FAILED", detail)
        lab.sh.assert_not_called()
        lab.debug.assert_not_called()
        lab.wait_for.assert_not_called()

    def test_ocr_uses_lab_local_english_model_when_available(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "tessdata").mkdir()
            (root / "tessdata" / "eng.traineddata").write_bytes(b"model")
            image = root / "shot.png"
            image.write_bytes(b"image")
            image_result = subprocess.CompletedProcess([], 0, stdout=b"cropped", stderr=b"")
            logo_result = subprocess.CompletedProcess([], 0, stdout=b"THEYS GONE", stderr=b"")
            prompt_result = subprocess.CompletedProcess([], 0, stdout=b"PRESS ANY KEY", stderr=b"")
            with (mock.patch.object(scenario, "HERE", root / "lab"),
                  mock.patch.dict(os.environ, {"TESSDATA_PREFIX": ""}),
                  mock.patch.object(scenario.shutil, "which",
                                    side_effect=lambda name: f"/usr/bin/{name}"),
                  mock.patch.object(scenario.subprocess, "run",
                                    side_effect=[image_result, logo_result, image_result, prompt_result]) as run):
                self.assertTrue(scenario.has_title_splash(scenario.screenshot_text(image, splash=True)))
            args = run.call_args.args[0]
            self.assertEqual(args[args.index("--tessdata-dir") + 1], str(root / "tessdata"))
            self.assertEqual(args[args.index("--psm") + 1], "6")
            self.assertEqual(run.call_args.kwargs["input"], b"cropped")
            self.assertEqual(run.call_args.kwargs["env"]["OMP_THREAD_LIMIT"], "1")
            self.assertEqual(len(run.call_args_list), 4)

    def test_never_confirms_quit_without_a_visible_confirmation(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        state = {"kind": "none", "pawn": False, "titleMenu": True, "save": {}}
        lab.snapshot = mock.Mock(return_value=state)
        lab.reveal_title = mock.Mock(return_value=(state, ""))
        lab.title_row_position = mock.Mock(return_value=(6, 6))
        lab.sh = mock.Mock(return_value=subprocess.CompletedProcess([], 0))
        lab.shot = mock.Mock(return_value=True)
        with (mock.patch.object(scenario.shutil, "which", return_value="/usr/bin/tesseract"),
              mock.patch.object(scenario, "screenshot_text", return_value="QUIT TO DESKTOP"),
              mock.patch.object(scenario.time, "monotonic", side_effect=[0, 1, 2, 3, 23]),
              mock.patch.object(scenario.time, "sleep")):
            ok, detail = lab.quit_via_menu("guest")
        self.assertFalse(ok)
        self.assertIn("confirmation", detail)
        lab.sh.assert_called_once_with("hold", "guest", "Return", "0.6")

    def test_quit_uses_cropped_warning_when_full_frame_ocr_misreads_progress(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        state = {"kind": "none", "pawn": False, "titleMenu": True, "save": {}}
        lab.snapshot = mock.Mock(return_value=state)
        lab.reveal_title = mock.Mock(return_value=(state, ""))
        lab.title_row_position = mock.Mock(return_value=(6, 6))
        lab.sh = mock.Mock(return_value=subprocess.CompletedProcess([], 0, stdout="", stderr=""))
        lab.shot = mock.Mock(return_value=True)
        lab.log_text = mock.Mock(return_value="process: exiting")
        with (mock.patch.object(scenario.shutil, "which", return_value="/usr/bin/tesseract"),
              mock.patch.object(scenario, "screenshot_text", side_effect=[
                  "QUIT TO DESKTOP\nYou will lose any unsaved pragress.",
                  "QUIT TO DESKTOP\nYou will lose any unsaved progress.",
              ]) as ocr):
            ok, detail = lab.quit_via_menu("host")
        self.assertTrue(ok, detail)
        image = lab.out / "host-quit-confirmation.png"
        self.assertEqual(ocr.call_args_list, [mock.call(image), mock.call(image, splash=True)])
        self.assertEqual(lab.sh.call_args_list, [
            mock.call("hold", "host", "Return", "0.6"),
            mock.call("hold", "host", "Return", "0.6"),
            mock.call("stop", "host", check=False, timeout=30),
        ])

    def test_quit_waits_for_an_inflight_save_load_before_returning_to_title(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        loading = {"kind": "none", "connected": False, "pawn": False, "black": True,
                   "save": {"loading": True}}
        gameplay = {"kind": "none", "connected": False, "pawn": True, "black": False,
                    "save": {"loading": False}}
        lab.snapshot = mock.Mock(return_value=loading)
        lab.shot = mock.Mock(return_value=True)
        lab.wait_for = mock.Mock()
        lab.debug = mock.Mock(return_value=(False, "test stops here"))
        with (mock.patch.object(scenario.shutil, "which", return_value="/usr/bin/tesseract"),
              mock.patch.object(scenario, "screenshot_text", return_value="")):
            lab.wait_for.return_value = None
            ok, detail = lab.quit_via_menu("guest")
            self.assertFalse(ok)
            self.assertIn("finish loading", detail)
            lab.debug.assert_not_called()
            predicate = lab.wait_for.call_args.args[1]
            self.assertFalse(predicate(loading))
            self.assertTrue(predicate(gameplay))

            lab.wait_for.return_value = gameplay
            ok, detail = lab.quit_via_menu("guest")
            self.assertFalse(ok)
            self.assertIn("test stops here", detail)
            lab.debug.assert_called_once_with("guest", "main-menu")

    def test_quit_keeps_an_empty_auto_hosted_lobby_but_leaves_a_partner_session(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.out = Path("/unused")
        lobby = {"kind": "steam", "host": True, "guest": False, "connected": False, "partner": "",
                 "pawn": True, "black": False, "save": {"loading": False}}
        lab.snapshot = mock.Mock(return_value=lobby)
        lab.wait_for = mock.Mock(return_value=None)
        lab.debug = mock.Mock(return_value=(False, "test stops here"))
        with mock.patch.object(scenario.shutil, "which", return_value="/usr/bin/tesseract"):
            ok, detail = lab.quit_via_menu("host")
            self.assertFalse(ok)
            self.assertIn("test stops here", detail)
            lab.debug.assert_called_once_with("host", "main-menu")

            lab.debug.reset_mock(return_value=True)
            lab.debug.return_value = (True, "ok")
            lab.snapshot.return_value = {**lobby, "connected": True, "partner": "Guest"}
            ok, detail = lab.quit_via_menu("host")
            self.assertFalse(ok)
            self.assertIn("session did not end", detail)
            lab.debug.assert_called_once_with("host", "leave-session")
            predicate = lab.wait_for.call_args.args[1]
            self.assertTrue(predicate(lobby))
            self.assertFalse(predicate({**lobby, "kind": "lan-host"}))
            self.assertFalse(predicate({**lobby, "kind": "steam", "host": False, "guest": True}))


class LabFocusTests(unittest.TestCase):
    def test_focus_reads_each_instances_own_x_display(self):
        with tempfile.TemporaryDirectory(dir="/tmp") as temp:
            root = Path(temp)
            instance = root / "host"
            instance.mkdir()
            (instance / "gamescope.log").write_text("Starting Xwayland on :42\n")
            authority = root / "xauthority"
            authority.write_text("test authority\n")
            systemctl = root / "systemctl"
            systemctl.write_text(
                '#!/bin/sh\n[ "$1" = --user ] && [ "$2" = show-environment ] || exit 2\n'
                'printf "XAUTHORITY=%s\\n" "$TEST_XAUTHORITY"\n'
            )
            systemctl.chmod(0o755)
            xprop = root / "xprop"
            xprop.write_text(
                '#!/bin/sh\nprintf "display=%s\\nauthority=%s\\nargs=%s\\n" "$DISPLAY" "$XAUTHORITY" "$*"\n'
            )
            xprop.chmod(0o755)
            xdotool = root / "xdotool"
            xdotool.write_text('#!/bin/sh\n[ "$1" = getwindowfocus ] && echo 12345\n')
            xdotool.chmod(0o755)
            env = {**os.environ, "PATH": f"{root}:{os.environ['PATH']}", "THEYS_GONE_LAB": str(root),
                   "TEST_XAUTHORITY": str(authority)}

            def focus():
                return subprocess.run(["bash", str(scenario.LAB_SH), "focus", "host"],
                                      capture_output=True, text=True, env=env)

            normal = focus()
            self.assertEqual(normal.returncode, 0, normal.stderr)
            self.assertIn("display=:42\n", normal.stdout)
            self.assertIn(f"authority={authority}\n", normal.stdout)
            self.assertIn("GAMESCOPE_FOCUSED_APP", normal.stdout)
            self.assertIn("X_INPUT_FOCUS=12345", normal.stdout)
            self.assertIn("args=-id 12345 WM_CLASS WM_NAME _NET_WM_NAME _NET_WM_PID STEAM_GAME", normal.stdout)
            socket_dir = instance / "tmp" / ".X11-unix"
            socket_dir.mkdir(parents=True)
            with socket.socket(socket.AF_UNIX) as server:
                server.bind(str(socket_dir / "X42"))
                sandboxed = focus()
            self.assertEqual(sandboxed.returncode, 0, sandboxed.stderr)
            self.assertIn(f"display=unix:{socket_dir}/X42\n", sandboxed.stdout)


class LabStopTests(unittest.TestCase):
    def run_lab(self, command, pgrep_status, service_state, service_status=0, game_args=None, ps_status=0,
                service_directory=None, directory_status=0, exit_report=None):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            instance = root / "host"
            instance.mkdir()
            (instance / "sentinel").write_text("keep", encoding="utf-8")
            if exit_report is not None:
                token = "12345678-1234-1234-1234-123456789abc"
                (instance / "exit-token").write_text(token + "\n", encoding="ascii")
                if exit_report:
                    (instance / f"exit-{token}.txt").write_text("published", encoding="ascii")
            executable = root / "host" / "game" / "BendGame" / "Binaries" / "Win64" / "DaysGone.exe"
            if game_args is None:
                game_args = "Z:" + str(executable).replace("/", "\\")
            for name, body in {
                "gamescope": "exit 0",
                "pgrep": '[ "$LAB_PGREP_STATUS" != 0 ] || echo 12345\nexit "$LAB_PGREP_STATUS"',
                "ps": 'printf "%s\\n" "$LAB_GAME_ARGS"\nexit "$LAB_PS_STATUS"',
                "systemctl": ('echo "$*" >> "$LAB_SYSTEMCTL_LOG"\n'
                              'if [ "$2" = stop ]; then touch "$LAB_STOPPED"; exit 0; fi\n'
                              'if [ "$4" = --property=WorkingDirectory ]; then '
                              'echo "$LAB_SERVICE_DIRECTORY"; exit "$LAB_DIRECTORY_STATUS"; fi\n'
                              'if [ -e "$LAB_STOPPED" ]; then echo inactive; else echo "$LAB_SERVICE_STATE"; fi\n'
                              'exit "$LAB_SERVICE_STATUS"'),
            }.items():
                stub = root / name
                stub.write_text(f"#!/bin/sh\n{body}\n", encoding="utf-8")
                stub.chmod(0o755)
            env = {**os.environ, "PATH": f"{root}:{os.environ['PATH']}",
                   "THEYS_GONE_LAB": str(root), "LAB_PGREP_STATUS": str(pgrep_status),
                   "LAB_GAME_ARGS": game_args, "LAB_PS_STATUS": str(ps_status),
                   "LAB_SERVICE_STATE": service_state, "LAB_SERVICE_STATUS": str(service_status),
                   "LAB_SERVICE_DIRECTORY": str(executable.parent) if service_directory is None else service_directory,
                   "LAB_DIRECTORY_STATUS": str(directory_status),
                   "LAB_SYSTEMCTL_LOG": str(root / "systemctl.log"), "LAB_STOPPED": str(root / "stopped")}
            result = subprocess.run(["bash", str(scenario.LAB_SH), command, "host"],
                                    capture_output=True, text=True, env=env)
            calls = (root / "systemctl.log").read_text() if (root / "systemctl.log").exists() else ""
            return result, calls, (instance / "sentinel").exists()

    def test_running_or_uncheckable_game_is_never_stopped_or_destroyed(self):
        for command in ("stop", "destroy"):
            for status in (0, 2):
                with self.subTest(command=command, pgrep_status=status):
                    result, calls, retained = self.run_lab(command, status, "inactive")
                    self.assertNotEqual(result.returncode, 0)
                    self.assertNotIn("--user stop", calls)
                    self.assertTrue(retained)

    def test_stop_only_stops_helpers_after_the_game_exits(self):
        active, calls, _ = self.run_lab("stop", 1, "active")
        self.assertEqual(active.returncode, 0, active.stderr)
        self.assertIn("--user stop", calls)
        exited, calls, _ = self.run_lab("stop", 1, "inactive")
        self.assertEqual(exited.returncode, 0, exited.stderr)
        self.assertNotIn("--user stop", calls)

    def test_stop_waits_for_the_supervisor_to_publish_before_stopping_helpers(self):
        for report in (False, True):
            with self.subTest(report=report):
                result, calls, retained = self.run_lab("stop", 1, "active", exit_report=report)
                self.assertEqual(result.returncode == 0, report, result.stderr)
                self.assertEqual("--user stop" in calls, report)
                self.assertTrue(retained)

    def test_stop_refuses_a_service_for_another_or_uncheckable_instance(self):
        for directory, status in (("/another-lab/host", 0), ("", 0), ("", 1)):
            with self.subTest(directory=directory, status=status):
                result, calls, retained = self.run_lab("stop", 1, "active",
                                                       service_directory=directory, directory_status=status)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn("--user stop", calls)
                self.assertTrue(retained)

    def test_destroy_refuses_an_active_or_uncheckable_service(self):
        for state, status in (("active", 0), ("unknown", 0), ("", 1)):
            with self.subTest(state=state, status=status):
                result, calls, retained = self.run_lab("destroy", 1, state, status)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn("--user stop", calls)
                self.assertTrue(retained)

    def test_other_game_process_is_not_mistaken_for_the_lab_instance(self):
        result, calls, _ = self.run_lab("stop", 0, "inactive", game_args=r"Z:\other\DaysGone.exe")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("--user stop", calls)
        uncheckable, calls, retained = self.run_lab("stop", 0, "active", ps_status=1)
        self.assertNotEqual(uncheckable.returncode, 0)
        self.assertNotIn("--user stop", calls)
        self.assertTrue(retained)

    def test_start_refuses_an_existing_game_or_uncheckable_service(self):
        for process_status, state, service_status in ((0, "inactive", 0), (1, "unknown", 0), (1, "", 1)):
            with self.subTest(process_status=process_status, state=state, service_status=service_status):
                result, calls, retained = self.run_lab("start", process_status, state, service_status)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn("--user stop", calls)
                self.assertTrue(retained)


class LabRestartLogTests(unittest.TestCase):
    def test_restarts_keep_each_earlier_session_log(self):
        with tempfile.TemporaryDirectory() as temp, mock.patch.object(scenario, "LAB", Path(temp)):
            lab = scenario.Lab(Path(temp) / "out", Path(temp) / "TheysGone.asi")
            run = mock.Mock(returncode=0, stdout="", stderr="")
            with mock.patch.object(scenario.subprocess, "run", return_value=run):
                lab.sh("start", "host")
                log = lab.win64("host") / "TheysGone.log"
                log.parent.mkdir(parents=True)
                for session in ("first", "second"):
                    log.write_text(session, encoding="utf-8")
                    lab.sh("start", "host", "--steam-home", "/x")
            self.assertEqual((lab.out / "host-run1.log").read_text(encoding="utf-8"), "first")
            self.assertEqual((lab.out / "host-run2.log").read_text(encoding="utf-8"), "second")
            self.assertEqual(lab.sandboxed, {"host"})


class LabEntryTests(unittest.TestCase):
    def run_enter(self, mode, health="123.000"):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            log = root / "guest" / scenario.WIN64 / "TheysGone.log"
            log.parent.mkdir(parents=True)
            log.write_text("local controller: old\n"
                           "debug: status active=0 playerHealth=99.000 owned=0\n", encoding="utf-8")
            keys, retried = root / "keys", root / "retried"
            script = """
source "$1" help >/dev/null
cmd_debug() {
    if [ "$2" = continue-title ]; then
        if [ "$MODE" = retry ] && [ ! -e "$RETRIED" ]; then
            touch "$RETRIED"
            return 1
        fi
        echo ok
        return 0
    fi
    case "$MODE" in
        failed) return 1 ;;
        missing) return 0 ;;
        *) echo "debug: status active=0 playerHealth=$HEALTH owned=0" >> "$GAME_LOG" ;;
    esac
}
cmd_key() { echo "$2" >> "$KEYS"; }
sleep() { :; }
cmd_enter guest "$ENTER_TIMEOUT"
"""
            env = {**os.environ, "THEYS_GONE_LAB": str(root), "GAME_LOG": str(log),
                   "KEYS": str(keys), "RETRIED": str(retried), "MODE": mode, "HEALTH": health,
                   "ENTER_TIMEOUT": "10" if mode == "retry" else "0"}
            result = subprocess.run(["bash", "-c", script, "lab-entry-test", str(scenario.LAB_SH)],
                                    capture_output=True, text=True, env=env)
            return result, keys.read_text(encoding="utf-8").splitlines() if keys.exists() else []

    def test_splash_retry_never_confirms_a_title_menu_row(self):
        result, keys = self.run_enter("retry")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(keys, ["Down"])

    def test_gameplay_requires_a_fresh_successful_positive_health_status(self):
        for mode, health in (("failed", "1.000"), ("missing", "1.000"), ("fresh", "0.000"),
                             ("fresh", "-1.000")):
            with self.subTest(mode=mode, health=health):
                result, _ = self.run_enter(mode, health)
                self.assertNotEqual(result.returncode, 0)
        result, _ = self.run_enter("fresh", "0.125")
        self.assertEqual(result.returncode, 0, result.stderr)


class LabCleanupTests(unittest.TestCase):
    def run_scenario(self, guest_stopped, guest_verified=None, crashed_instance=None, exit_code=None,
                     crash_thread="wine64-preload", fault_instance=None, missing_log_instance=None,
                     changes_on_exit=()):
        if guest_verified is None:
            guest_verified = guest_stopped
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            base, lab_root, archive = root / "base", root / "lab", root / "archive"
            (base / scenario.SAVED).mkdir(parents=True)
            (base / scenario.SAVED / "base.sav").write_bytes(b"base")
            asi = root / "mod.asi"
            asi.write_bytes(b"mod")
            calls = []

            def fake_scenario(lab, checks):
                lab.instances = ["host", "guest"]
                lab.saves("guest").mkdir(parents=True)
                (lab.saves("guest") / "slot.sav").write_bytes(b"guest")
                if changes_on_exit:
                    (lab.saves("guest") / "profile.sav").write_bytes(b"old")
                    lab.guard_saves("guest", allow=scenario.NATIVE_PROFILE)
                    lab.check_saves(checks, "guest", "during session", allow=scenario.NATIVE_PROFILE, retain=True)
                else:
                    lab.guard_saves("guest")
                for name in lab.instances:
                    if name != missing_log_instance:
                        lab.win64(name).mkdir(parents=True)
                        text = ("[14:49:40.979] fault: exception 0xc0000005 at DaysGone.exe+0x1d58ec8 (read 0x40)\n"
                                if name == fault_instance else "")
                        (lab.win64(name) / "TheysGone.log").write_text(text)
                checks.check("scenario behavior", True)

            def fake_quit(lab, name):
                if name == "guest" and guest_verified:
                    for filename in changes_on_exit:
                        (lab.saves("guest") / filename).write_bytes(b"changed during exit")
                return (True, "menu exit") if name == "host" or guest_verified else (False, "exit unverified")

            def fake_sh(lab, *args, **kwargs):
                calls.append(args)
                status = 1 if args == ("stop", "guest") and not guest_stopped else 0
                return subprocess.CompletedProcess(args, status, stdout="", stderr="still running" if status else "")

            with (mock.patch.object(scenario, "BASE", base), mock.patch.object(scenario, "LAB", lab_root),
                  mock.patch.object(scenario, "lab_idle", return_value=(True, "idle")),
                  mock.patch.dict(scenario.SCENARIOS, {"cleanup-test": fake_scenario}),
                  mock.patch.object(scenario.Lab, "quit_via_menu", fake_quit),
                  mock.patch.object(scenario.Lab, "sh", fake_sh),
                  mock.patch.object(scenario.time, "sleep"),
                  mock.patch.object(scenario, "game_exit_report", return_value=(exit_code, "supervisor evidence")),
                  mock.patch.object(scenario, "game_coredumps",
                                    side_effect=lambda name, started: (
                                        ([(6532, 11, crash_thread)], "") if name == crashed_instance else ([], "")
                                    ))):
                code = scenario.run("cleanup-test", asi, archive)
            out = next(archive.glob("cleanup-test-*"))
            results = json.loads((out / "results.json").read_text(encoding="utf-8"))
            baselines = json.loads((out / "save-baselines.json").read_text(encoding="utf-8"))
            return code, results, baselines, calls

    def test_unstopped_game_is_retained_and_final_save_checks_are_not_passes(self):
        code, result, baselines, calls = self.run_scenario(False)
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual(code, 1)
        self.assertEqual(states["guest quit requested and game stopped"], "FAIL")
        self.assertEqual(states["guest's own saves unchanged after exit"], "SKIP")
        self.assertEqual(states["base copy saves unchanged after exit"], "SKIP")
        self.assertEqual(states["guest clone destroyed"], "SKIP")
        self.assertNotIn(("destroy", "guest"), calls)
        self.assertNotIn(("destroy", "host"), calls)
        self.assertIn("guest", baselines["guarded"])

    def test_unverified_exit_is_retained_even_if_helpers_are_stopped(self):
        code, result, _, calls = self.run_scenario(True, guest_verified=False)
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual(code, 1)
        self.assertEqual(states["guest quit requested and game stopped"], "FAIL")
        self.assertEqual(states["guest's own saves unchanged after exit"], "SKIP")
        self.assertEqual(states["guest clone destroyed"], "SKIP")
        self.assertNotIn(("destroy", "guest"), calls)

    def test_stopped_games_have_final_hashes_checked_but_unverified_clones_are_retained(self):
        code, result, baselines, calls = self.run_scenario(True)
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual(code, 0)
        self.assertEqual((result["gameplay"], result["shutdown"]), ("PASS", "UNVERIFIED"))
        self.assertEqual(states["guest clean shutdown"], "SKIP")
        self.assertEqual(states["host clean shutdown"], "SKIP")
        self.assertEqual(states["guest's own saves unchanged after exit"], "PASS")
        self.assertEqual(states["base copy saves unchanged after exit"], "PASS")
        self.assertEqual(states["guest clone destroyed"], "SKIP")
        self.assertEqual(states["host clone destroyed"], "SKIP")
        self.assertNotIn(("destroy", "guest"), calls)
        self.assertNotIn(("destroy", "host"), calls)
        self.assertTrue(baselines["base"])

    def test_native_baseline_is_checked_after_exit_with_only_profile_changes_allowed(self):
        for changes, expected in ((("profile.sav",), "PASS"), (("profile.sav", "slot.sav"), "FAIL")):
            with self.subTest(changes=changes):
                _, result, baselines, _ = self.run_scenario(True, changes_on_exit=changes)
                states = {item["name"]: item["state"] for item in result["checks"]}
                self.assertEqual(states["guest's own saves unchanged after exit"], expected)
                self.assertIn("guest", baselines["guarded"])

    def test_reported_crash_fails_and_preserves_even_a_stopped_clone(self):
        code, result, _, calls = self.run_scenario(True, crashed_instance="host")
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual(code, 1)
        self.assertEqual(states["host quit requested and game stopped"], "PASS")
        self.assertEqual(states["host clean shutdown"], "FAIL")
        self.assertEqual(states["host clone destroyed"], "SKIP")
        self.assertNotIn(("destroy", "host"), calls)
        self.assertNotIn(("destroy", "guest"), calls)

    def test_windows_zero_exit_never_proves_clean_native_teardown(self):
        for crashed in (None, "host"):
            with self.subTest(crashed=crashed):
                code, result, _, calls = self.run_scenario(True, crashed_instance=crashed, exit_code=0)
                states = {item["name"]: item["state"] for item in result["checks"]}
                self.assertEqual(code, 1 if crashed else 0)
                self.assertEqual(states["host clean shutdown"], "FAIL" if crashed else "SKIP")
                self.assertEqual(states["guest clean shutdown"], "SKIP")
                self.assertNotIn(("destroy", "host"), calls)

    def test_known_shutdown_crash_is_reported_but_does_not_fail_gameplay(self):
        for exit_code, expected in ((None, 0), (0, 0), (1, 1)):
            with self.subTest(exit_code=exit_code):
                code, result, _, calls = self.run_scenario(True, crashed_instance="host", exit_code=exit_code,
                                                           crash_thread="IPC:CSteamEngin")
                states = {item["name"]: item["state"] for item in result["checks"]}
                self.assertEqual(code, expected)
                self.assertEqual(result["gameplay"], "PASS")
                self.assertEqual(states["host clean shutdown"], "KNOWN" if expected == 0 else "FAIL")
                self.assertEqual(states["host clone destroyed"], "SKIP")
                self.assertNotIn(("destroy", "host"), calls)

    def test_gameplay_exception_fails_even_without_an_os_crash_record(self):
        code, result, _, _ = self.run_scenario(True, crashed_instance="host", crash_thread="IPC:CSteamEngin",
                                               fault_instance="guest")
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual((code, result["gameplay"], result["shutdown"]), (1, "FAIL", "KNOWN"))
        self.assertEqual(states["guest recorded no gameplay exception"], "FAIL")

    def test_missing_gameplay_log_cannot_pass(self):
        code, result, _, _ = self.run_scenario(True, missing_log_instance="guest")
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual((code, result["gameplay"]), (2, "INCOMPLETE"))
        self.assertEqual(states["guest gameplay exception log readable"], "SKIP")

    def test_nonzero_supervised_exit_fails_and_retains_clones(self):
        code, result, _, calls = self.run_scenario(True, exit_code=1)
        states = {item["name"]: item["state"] for item in result["checks"]}
        self.assertEqual(code, 1)
        self.assertEqual(states["host clean shutdown"], "FAIL")
        self.assertEqual(states["host clone destroyed"], "SKIP")
        self.assertNotIn(("destroy", "host"), calls)

    def test_create_does_not_remove_a_preexisting_instance(self):
        lab = scenario.Lab.__new__(scenario.Lab)
        lab.sh = mock.Mock(side_effect=RuntimeError("instance already exists"))
        with self.assertRaises(RuntimeError):
            lab.create("host")
        lab.sh.assert_called_once_with("create", "host")

    def test_create_defaults_to_private_steam_visibility(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            lab = scenario.Lab.__new__(scenario.Lab)
            lab.sh = mock.Mock()
            lab.instances = []
            lab.asi = root / "mod.asi"
            lab.win64 = mock.Mock(return_value=root)
            with mock.patch.object(scenario, "EXTRA_CONFIG", []):
                lab.create("host", Transport="menu")
            lab.sh.assert_any_call("config", "host", "DebugTools=1", "Visibility=private", "Transport=menu")


class LabScreenshotTests(unittest.TestCase):
    def test_simultaneous_captures_keep_each_instances_image(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            script = root / "lab" / "lab.sh"
            script.parent.mkdir()
            script.write_text('#!/bin/sh\nprintf "%s" "$2" > "$3"\n', encoding="utf-8")
            script.chmod(0o755)
            barrier = threading.Barrier(2)

            def local_remote(command, *, capture=False, check=True):
                command = command.replace("/tmp/labctl-shot.png", str(root / "shared.png"))
                result = subprocess.run(["bash", "-lc", command], capture_output=capture, check=check,
                                        env={**os.environ, "TMPDIR": str(root)})
                if "lab.sh shot" in command:
                    barrier.wait(timeout=5)
                return result

            with mock.patch.object(labctl, "TOOLS", str(root)), mock.patch.object(labctl, "remote", local_remote):
                with ThreadPoolExecutor(max_workers=2) as pool:
                    jobs = [pool.submit(labctl.cmd_shot, SimpleNamespace(instance=name, out=root / f"{name}.png"))
                            for name in ("host", "guest")]
                    for job in jobs:
                        job.result()
            self.assertEqual((root / "host.png").read_bytes(), b"host")
            self.assertEqual((root / "guest.png").read_bytes(), b"guest")


class LabDeploymentTests(unittest.TestCase):
    def test_opt_in_uploads_supervisor_and_passes_its_remote_path(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            asi, supervisor = root / "mod.asi", root / "exit-supervisor.exe"
            asi.write_bytes(b"mod")
            supervisor.write_bytes(b"supervisor")
            args = SimpleNamespace(scenario="shutdown", build=False, asi=asi, config=[],
                                   exit_supervisor=supervisor)
            with mock.patch.object(labctl, "upload") as upload:
                labctl.cmd_run(args)
            files = upload.call_args.args[0]
            self.assertEqual(files["lab/exit-supervisor.exe"], b"supervisor")
            self.assertIn('THEYS_GONE_LAB_EXIT_SUPERVISOR="$tools/lab/exit-supervisor.exe"',
                          upload.call_args.kwargs["after"])

    def exercise_upload(self, state, *, service_status=0, lock_status=0):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            tools, bin_dir = root / "tools", root / "bin"
            tools.mkdir()
            bin_dir.mkdir()
            (tools / "scenario.py").write_bytes(b"running version")
            scripts = {
                "systemctl": 'printf "%s\\n" "$LAB_STATE"; exit "$LAB_SERVICE_STATUS"',
                "flock": 'exit "$LAB_LOCK_STATUS"',
            }
            for name, body in scripts.items():
                stub = bin_dir / name
                stub.write_text(f"#!/bin/sh\n{body}\n", encoding="utf-8")
                stub.chmod(0o755)
            env = {**os.environ, "PATH": f"{bin_dir}:{os.environ['PATH']}", "LAB_STATE": state,
                   "LAB_SERVICE_STATUS": str(service_status), "LAB_LOCK_STATUS": str(lock_status)}

            def local_remote(command, *, data=None, capture=False, check=True):
                return subprocess.run(["bash", "-c", command], input=data, capture_output=True, check=check, env=env)

            with mock.patch.object(labctl, "TOOLS", str(tools)), mock.patch.object(labctl, "remote", local_remote):
                try:
                    labctl.upload({"scenario.py": b"new version"}, after='touch "$tools/launched"')
                    succeeded = True
                except subprocess.CalledProcessError:
                    succeeded = False
            return succeeded, (tools / "scenario.py").read_bytes(), (tools / "launched").exists()

    def test_running_or_uncheckable_scenario_is_never_overwritten(self):
        for state, service_status, lock_status in (("active", 0, 0), ("activating", 0, 0),
                                                   ("unknown", 0, 0), ("", 1, 0), ("inactive", 0, 1)):
            with self.subTest(state=state, service_status=service_status, lock_status=lock_status):
                self.assertEqual(self.exercise_upload(state, service_status=service_status, lock_status=lock_status),
                                 (False, b"running version", False))

    def test_stopped_scenario_allows_deployment_and_launch(self):
        self.assertEqual(self.exercise_upload("inactive"), (True, b"new version", True))

    def test_run_does_not_launch_a_service_when_preflight_is_blocked(self):
        for preflight_status in (0, 2):
            with self.subTest(preflight_status=preflight_status), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                tools, bin_dir = root / "tools", root / "bin"
                bin_dir.mkdir()
                (root / "scenario.py").write_text("test", encoding="utf-8")
                asi = root / "mod.asi"
                asi.write_bytes(b"mod")
                scripts = {
                    "systemctl": 'if [ "$2" = show ]; then echo inactive; fi\nexit 0',
                    "flock": "exit 0",
                    "python3": 'exit "$LAB_PREFLIGHT_STATUS"',
                    "systemd-run": 'touch "$LAB_LAUNCHED"\nexit 0',
                }
                for name, body in scripts.items():
                    stub = bin_dir / name
                    stub.write_text(f"#!/bin/sh\n{body}\n", encoding="utf-8")
                    stub.chmod(0o755)
                launched = root / "launched"
                env = {**os.environ, "PATH": f"{bin_dir}:{os.environ['PATH']}",
                       "LAB_PREFLIGHT_STATUS": str(preflight_status), "LAB_LAUNCHED": str(launched)}

                def local_remote(command, *, data=None, capture=False, check=True):
                    return subprocess.run(["bash", "-c", command], input=data, capture_output=True, check=check, env=env)

                args = SimpleNamespace(scenario="pair", build=False, asi=asi, config=[], exit_supervisor=None)
                with (mock.patch.object(labctl, "TOOLS", str(tools)), mock.patch.object(labctl, "REPO", root),
                      mock.patch.object(labctl, "SYNCED", {"lab/scenario.py": "scenario.py"}),
                      mock.patch.object(labctl, "remote", local_remote)):
                    if preflight_status:
                        with self.assertRaises(SystemExit) as error:
                            labctl.cmd_run(args)
                        self.assertEqual(error.exception.code, preflight_status)
                    else:
                        labctl.cmd_run(args)
                self.assertEqual(launched.exists(), preflight_status == 0)

    def test_scenario_names_cannot_escape_the_remote_command(self):
        self.assertEqual(labctl.scenario_name("edges-late"), "edges-late")
        for name in ("", "../pair", "pair;false", "pair\nfalse"):
            with self.subTest(name=name), self.assertRaises(argparse.ArgumentTypeError):
                labctl.scenario_name(name)


class LabStatusTests(unittest.TestCase):
    def test_status_propagates_ssh_failure(self):
        with mock.patch.object(labctl, "remote", return_value=subprocess.CompletedProcess([], 255)):
            with self.assertRaises(SystemExit) as error:
                labctl.cmd_status(SimpleNamespace())
        self.assertEqual(error.exception.code, 255)

    def run_status(self, *, service_status: int, output_exists: bool, state: str = "active") -> tuple[int, str, str]:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            home, bin_dir = root / "home with spaces", root / "bin"
            (home / "TheysGone-lab").mkdir(parents=True)
            bin_dir.mkdir()
            systemctl = bin_dir / "systemctl"
            systemctl.write_text('#!/bin/sh\nif [ "$LAB_SERVICE_STATUS" = 0 ]; then printf "%s\\n" "$LAB_STATE"; '
                                 'else echo "service unavailable" >&2; exit "$LAB_SERVICE_STATUS"; fi\n',
                                 encoding="utf-8")
            systemctl.chmod(0o755)
            if output_exists:
                (home / "TheysGone-lab" / "scenario-test.out").write_text("PASS sample\n", encoding="utf-8")
            env = {**os.environ, "HOME": str(home), "PATH": f"{bin_dir}:{os.environ['PATH']}",
                   "LAB_SERVICE_STATUS": str(service_status), "LAB_STATE": state}
            result = None

            def local_remote(command, *, check=True):
                nonlocal result
                result = subprocess.run(["bash", "-c", command], capture_output=True, check=check, env=env)
                return result

            with mock.patch.object(labctl, "remote", local_remote):
                with self.assertRaises(SystemExit) as error:
                    labctl.cmd_status(SimpleNamespace())
            return error.exception.code, result.stdout.decode(), result.stderr.decode()

    def test_status_reports_state_and_output(self):
        for state in ("active", "inactive"):
            with self.subTest(state=state):
                code, stdout, stderr = self.run_status(service_status=0, output_exists=True, state=state)
                self.assertEqual((code, stdout, stderr), (0, f"{state}\nPASS sample\n", ""))

    def test_status_fails_when_state_or_output_is_unavailable(self):
        code, _, stderr = self.run_status(service_status=2, output_exists=True)
        self.assertEqual(code, 2)
        self.assertIn("service unavailable", stderr)
        code, _, stderr = self.run_status(service_status=0, output_exists=False)
        self.assertNotEqual(code, 0)
        self.assertIn("no scenario output found", stderr)
        code, _, stderr = self.run_status(service_status=0, output_exists=True, state="")
        self.assertNotEqual(code, 0)
        self.assertIn("cannot determine scenario state", stderr)


class LabWaitTests(unittest.TestCase):
    def test_waits_until_the_service_stops_and_prints_each_line_once(self):
        replies = [
            subprocess.CompletedProcess([], 0, stdout=b"active\nPASS host reaches gameplay\n"),
            subprocess.CompletedProcess(
                [], 0, stdout=b"inactive\nPASS host reaches gameplay\nPASS: pair (/archive/pair-1)\n"
            ),
        ]
        with (mock.patch.object(labctl, "remote", side_effect=replies),
              mock.patch.object(labctl.time, "sleep"),
              mock.patch("builtins.print") as output):
            self.assertIsNone(labctl.cmd_wait(SimpleNamespace(timeout=30)))
        self.assertEqual([call.args[0] for call in output.call_args_list],
                         ["PASS host reaches gameplay", "PASS: pair (/archive/pair-1)"])

    def test_only_a_completed_pass_returns_success(self):
        args = SimpleNamespace(timeout=30)
        for state, result, expected in (
            ("inactive", "PASS: pair (/archive/pair-1)", None),
            ("inactive", "FAIL: pair (/archive/pair-1)", 1),
            ("failed", "INCOMPLETE: pair (/archive/pair-1)", 2),
            ("inactive", "PASS one check", "scenario stopped without a final verdict"),
            ("failed", "PASS: pair (/archive/pair-1)", "scenario service failed after reporting PASS"),
            ("unknown", "", "cannot determine scenario state: 'unknown'"),
        ):
            with self.subTest(state=state, result=result):
                reply = subprocess.CompletedProcess([], 0, stdout=f"{state}\n{result}\n".encode())
                with mock.patch.object(labctl, "remote", return_value=reply):
                    if expected is None:
                        self.assertIsNone(labctl.cmd_wait(args))
                    else:
                        with self.assertRaises(SystemExit) as error:
                            labctl.cmd_wait(args)
                        self.assertEqual(error.exception.code, expected)

    def test_failed_remote_check_is_not_success(self):
        error = subprocess.CalledProcessError(255, ["ssh"], stderr=b"connection lost")
        with mock.patch.object(labctl, "remote", side_effect=error):
            with self.assertRaisesRegex(SystemExit, "cannot read scenario state: connection lost"):
                labctl.cmd_wait(SimpleNamespace(timeout=30))


class LabFetchTests(unittest.TestCase):
    def test_fetch_accepts_a_run_id_or_absolute_path_with_spaces(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            home = root / "home with spaces"
            archive = home / "TheysGone-lab" / "archive"
            run = archive / "pair-20261129T123456"
            run.mkdir(parents=True)
            (run / "results.json").write_text('{"verdict": "PASS"}', encoding="utf-8")
            (archive / "latest").write_text(str(run), encoding="utf-8")

            def local_remote(command, *, capture=False, check=True):
                return subprocess.run(["bash", "-c", command], capture_output=capture, check=check,
                                      env={**os.environ, "HOME": str(home)})

            with mock.patch.object(labctl, "remote", local_remote):
                for index, value in enumerate((run.name, str(run), None)):
                    with self.subTest(run=value):
                        dest = root / f"destination-{index}"
                        labctl.cmd_fetch(SimpleNamespace(run=value, dest=dest))
                        result = json.loads((dest / run.name / "results.json").read_text(encoding="utf-8"))
                        self.assertEqual(result["verdict"], "PASS")


class GuestStateTests(unittest.TestCase):
    def test_guard_burst_targets_only_the_guest_and_queues_a_valid_strike(self):
        guest = scenario.fake_peer.encode(7, 0, (1, 2, 3), 0, 0, (0, 0, 0), "Guest",
                                          session=42, extra=scenario.fake_peer.FLASHLIGHT)
        peer = mock.Mock()
        peer.recvfrom.side_effect = [(guest, ("127.0.0.1", 9999)),
                                     (guest, ("127.0.0.1", scenario.HOST_PORT + 1))]
        self.assertTrue(scenario.queue_host_state(peer, 61002, True, strikes=24))
        sends = peer.sendto.call_args_list
        self.assertEqual(len(sends), 25)
        state = scenario.fake_peer.decode(sends[0].args[0])
        self.assertEqual(state["target_session"], 42)
        self.assertTrue(state["flags"] & scenario.fake_peer.HOST_SAVE)
        self.assertEqual(sends[0].args[1], ("127.0.0.1", scenario.HOST_PORT + 1))
        strike = struct.unpack(scenario.fake_peer.PARTNER_STRIKE_FORMAT, sends[1].args[0])
        self.assertEqual(strike, (scenario.fake_peer.PARTNER_STRIKE_MAGIC,
                                  scenario.fake_peer.PARTNER_STRIKE_VERSION, 0, 61002, 1, 10.0))
        self.assertTrue(all(call.args == sends[1].args for call in sends[1:]))

    def test_fake_host_can_send_a_state_without_a_strike(self):
        guest = scenario.fake_peer.encode(7, 0, (1, 2, 3), 0, 0, (0, 0, 0), "Guest", session=42)
        peer = mock.Mock()
        peer.recvfrom.return_value = (guest, ("127.0.0.1", scenario.HOST_PORT + 1))
        self.assertTrue(scenario.queue_host_state(peer, 61003, True))
        peer.sendto.assert_called_once()

    def test_sandbox_permissions_are_restored_if_the_filesystem_scenario_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            sandbox = root / "TheysGone-guest-saves"
            sandbox.mkdir(mode=0o750)
            sandbox.chmod(0o750)
            lab = mock.Mock()
            lab.win64.return_value = root
            lab.sh.side_effect = RuntimeError("game could not start")
            with (mock.patch.object(Path, "unlink", side_effect=PermissionError),
                  self.assertRaisesRegex(RuntimeError, "game could not start")):
                scenario.scenario_guard_filesystem(lab, scenario.Checks())
            self.assertEqual(sandbox.stat().st_mode & 0o7777, 0o750)

    def test_adoption_probe_rejects_a_falsely_installed_bundle(self):
        for log, expected in (
            ("save transfer: host save installed", "FAIL"),
            ("save guard: FAILED to adopt; recovery sandbox unavailable; SaveGames access blocked\n"
             "save transfer: cannot install the host save", "FAIL"),
            ("save guard: FAILED to adopt; recovery sandbox active; own saves readable, writes protected\n"
             "save transfer: cannot install the host save", "PASS"),
        ):
            with self.subTest(log=log), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                (root / "TheysGone-guest-saves").mkdir()
                lab = mock.Mock()
                lab.win64.return_value = root
                lab.log_text.return_value = log
                title = {"kind": "none", "connected": False, "pawn": False,
                         "save": {"guard": False, "adopted": False, "pinned": False},
                         "titleWarningActive": True, "titleWarningWidget": True}
                solo = {"pawn": True, "kind": "steam", "guest": False, "connected": False, "black": False,
                        "save": {"guard": False, "loading": False, "verifying": False}}
                def wait_for(name, predicate, **kwargs):
                    states = (title, solo) if name == "guest" else ({"connected": False},)
                    return next((state for state in states if predicate(state)), None)

                lab.wait_for.side_effect = wait_for
                lab.snapshot.return_value = title
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                lab.shot.return_value = True
                lab.out = root
                lab.check_saves.return_value = True
                lab.guarded = {"guest": {"slot.sav": "unchanged"}}
                lab.observe_saves.return_value = []
                checks = scenario.Checks()
                with (mock.patch.object(scenario, "start_host", return_value=True),
                      mock.patch.object(scenario, "start_guest_from_title", return_value=True),
                      mock.patch.object(scenario, "wait_log", return_value="save guard: guest save sandbox active"),
                      mock.patch.object(scenario, "screenshot_text", return_value="JOIN BLOCKED HOST SAVE FAILED"),
                      mock.patch.object(scenario.time, "sleep"),
                      mock.patch.object(Path, "unlink", side_effect=PermissionError)):
                    scenario.scenario_guard_adopt_filesystem(lab, checks)
                self.assertEqual(checks.verdict(), expected)
                probe = root / "TheysGone-guest-saves" / "guard-cleanup-probe"
                self.assertTrue(probe.stat().st_mode & 0o200)

    def test_hotjoin_adoption_probe_never_resumes_before_title_is_verified(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "TheysGone-guest-saves").mkdir()
            lab = mock.Mock()
            lab.win64.return_value = root
            lab.log_text.return_value = ("save guard: FAILED to adopt; "
                                         "recovery sandbox active; own saves readable, writes protected\n"
                                         "save transfer: cannot install the host save")
            protected = {"kind": "none", "connected": False, "pawn": True,
                         "save": {"guard": True, "adopted": False, "pinned": False}}
            returned = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": False}}
            lab.wait_for.side_effect = lambda name, predicate, **kw: next(
                (state for state in (protected, returned) if predicate(state)), None)
            lab.reveal_title.return_value = (None, "title not verified")
            lab.guarded = {"recovery": {"slot.sav": "unchanged"}}
            lab.observe_saves.return_value = []
            checks = scenario.Checks()
            with (mock.patch.object(scenario, "wait_log", return_value="save guard: guest save sandbox active"),
                  mock.patch.object(scenario, "check_warning_screenshot", return_value=True) as warning,
                  mock.patch.object(Path, "unlink", side_effect=PermissionError)):
                scenario.check_failed_adoption(lab, checks, hotjoin=True, guest="recovery", host=None)
            self.assertEqual(checks.verdict(), "FAIL")
            warning.assert_called_once_with(lab, checks, "hotjoin-adoption-warning",
                                            "the in-game host-save failure notice is visible",
                                            "HOST SAVE FAILED", "SESSION HAS ENDED", name="recovery")
            lab.sh.assert_not_called()
            lab.check_saves.assert_not_called()

    def test_hotjoin_adoption_probe_reveals_title_while_guard_is_active(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "TheysGone-guest-saves").mkdir()
            lab = mock.Mock()
            lab.win64.return_value = root
            lab.log_text.return_value = ("save guard: FAILED to adopt; "
                                         "recovery sandbox active; own saves readable, writes protected\n"
                                         "save transfer: cannot install the host save")
            gameplay = {"kind": "none", "connected": False, "pawn": True,
                        "save": {"guard": True, "adopted": False, "pinned": False}}
            splash = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": True}}
            title = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": False}}
            lab.wait_for.side_effect = lambda name, predicate, **kw: next(
                (state for state in (gameplay, splash) if predicate(state)), None)
            lab.reveal_title.return_value = (title, "")
            lab.guarded = {"recovery": {"slot.sav": "unchanged"}}
            lab.observe_saves.return_value = []
            lab.check_saves.return_value = False
            checks = scenario.Checks()
            with (mock.patch.object(scenario, "wait_log", return_value="save guard: guest save sandbox active"),
                  mock.patch.object(scenario, "check_warning_screenshot", return_value=True),
                  mock.patch.object(Path, "unlink", side_effect=PermissionError)):
                scenario.check_failed_adoption(lab, checks, hotjoin=True, guest="recovery", host=None)
            self.assertEqual(checks.verdict(), "PASS")
            lab.reveal_title.assert_called_once_with("recovery", timeout=120, allow_splash_menu=True)
            lab.sh.assert_not_called()

    def test_hotjoin_adoption_requires_the_original_story_after_solo_load(self):
        for episode, expected in ((4, "PASS"), (5, "FAIL")):
            with self.subTest(episode=episode), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                (root / "TheysGone-guest-saves").mkdir()
                lab = mock.Mock()
                lab.win64.return_value = root
                lab.log_text.return_value = ("save guard: FAILED to adopt; "
                                             "recovery sandbox active; own saves readable, writes protected\n"
                                             "save transfer: cannot install the host save")
                gameplay = {"kind": "none", "connected": False, "pawn": True,
                            "save": {"guard": True, "adopted": False, "pinned": False}}
                splash = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": True}}
                title = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": False}}
                solo = {"pawn": True, "kind": "steam", "guest": False, "connected": False, "black": False,
                        "save": {"guard": False, "loading": False, "verifying": False},
                        "story": {"valid": True, "hash": 1, "completed": 2, "unlocked": 3, "episode": episode}}
                lab.wait_for.side_effect = lambda name, predicate, **kw: next(
                    (state for state in (gameplay, splash, solo) if predicate(state)), None)
                lab.reveal_title.return_value = (title, "")
                lab.snapshot.return_value = solo
                lab.guarded = {"recovery": {"slot.sav": "unchanged"}}
                lab.observe_saves.return_value = []
                lab.check_saves.return_value = True
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                checks = scenario.Checks()
                with (mock.patch.object(scenario, "wait_log", return_value="save guard: guest save sandbox active"),
                      mock.patch.object(scenario, "check_warning_screenshot", return_value=True),
                      mock.patch.object(Path, "unlink", side_effect=PermissionError)):
                    scenario.check_failed_adoption(lab, checks, hotjoin=True, guest="recovery", host=None,
                                                   original=(1, 2, 3, 4))
                story = next(item for item in checks.items if item.name == "guest recovers its exact prior story progress")
                self.assertEqual(story.state, expected)

    def test_solo_adoption_probe_uses_a_separate_clone_and_stops_its_fake_host(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            save = root / "account" / "SaveGames"
            save.mkdir(parents=True)
            (save / "profile.sav").write_bytes(b"fixture")
            lab = mock.Mock(sandboxed={"guest"})
            lab.out = root
            lab.saves.return_value = root
            lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
            lab.debug.return_value = (True, "joined")
            lab.wait_for.return_value = {"story": {"valid": True, "hash": 1, "completed": 2,
                                                   "unlocked": 3, "episode": 4}}
            peer = mock.Mock(pid=1234)
            peer.poll.return_value = None

            def start_peer(*args, stdout, **kwargs):
                stdout.write("serving 10 byte save bundle\n")
                stdout.flush()
                return peer

            checks = scenario.Checks()
            with (mock.patch.object(scenario.subprocess, "Popen", side_effect=start_peer),
                  mock.patch.object(scenario.subprocess, "run",
                                    return_value=SimpleNamespace(returncode=0, stderr="")) as stop,
                  mock.patch.object(scenario, "check_failed_adoption") as adoption):
                scenario.scenario_guard_adopt_solo(lab, checks)
            self.assertEqual(checks.verdict(), "PASS")
            guest = lab.create.call_args.args[0]
            self.assertRegex(guest, r"^recovery-[0-9a-f]{12}$")
            lab.sh.assert_any_call("start", guest)
            adoption.assert_called_once_with(lab, checks, hotjoin=True, guest=guest, host=None,
                                             original=(1, 2, 3, 4))
            stop.assert_called_once_with(["kill", "-TERM", "1234"], capture_output=True, text=True, timeout=10)
            peer.wait.assert_called_once_with(timeout=30)

    def test_solo_adoption_probe_does_not_join_if_fake_host_exits(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            save = root / "account" / "SaveGames"
            save.mkdir(parents=True)
            (save / "profile.sav").write_bytes(b"fixture")
            lab = mock.Mock()
            lab.out = root
            lab.saves.return_value = root
            lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
            lab.wait_for.return_value = {"story": {"valid": True, "hash": 1, "completed": 2,
                                                   "unlocked": 3, "episode": 4}}
            peer = mock.Mock()
            peer.poll.return_value = 1
            checks = scenario.Checks()
            with (mock.patch.object(scenario.subprocess, "Popen", return_value=peer),
                  mock.patch.object(scenario, "check_failed_adoption") as adoption):
                scenario.scenario_guard_adopt_solo(lab, checks)
            self.assertEqual(checks.verdict(), "FAIL")
            lab.debug.assert_not_called()
            adoption.assert_not_called()

    def test_successful_solo_join_requires_a_guarded_load_and_unchanged_guest_saves(self):
        for guard, changes, expected in ((True, [], "PASS"), (False, [], "FAIL"),
                                         (True, ["slot.sav"], "FAIL")):
            with self.subTest(guard=guard, changes=changes):
                lab = mock.Mock()
                joined = {"kind": "udp", "pawn": True, "guest": True, "connected": True,
                          "black": False, "health": 100,
                          "save": {"guard": guard, "adopted": True, "pinned": False,
                                   "loading": False, "verifying": False}}
                title = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": False}}
                solo = {"pawn": True, "guest": False, "connected": False, "black": False,
                        "save": {"guard": False, "loading": False, "verifying": False},
                        "story": {"valid": True, "hash": 1, "completed": 2, "unlocked": 3, "episode": 4}}
                lab.wait_for.side_effect = lambda name, predicate, **kw: next(
                    (state for state in (joined, title, solo) if predicate(state)), None)
                lab.guarded = {"recovery": {"slot.sav": "unchanged"}}
                lab.observe_saves.return_value = changes
                lab.debug.return_value = (True, "")
                lab.reveal_title.return_value = (title, "")
                lab.check_saves.return_value = True
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                lab.snapshot.return_value = solo
                checks = scenario.Checks()
                scenario.check_successful_solo_adoption(lab, checks, "recovery", (1, 2, 3, 4))
                self.assertEqual(checks.verdict(), expected)
                if expected == "PASS":
                    lab.debug.assert_called_once_with("recovery", "leave-session")
                else:
                    lab.debug.assert_not_called()

    def test_divergent_solo_join_requires_a_later_story_before_leaving(self):
        for progress, expected in (((1, 2, 3, 4), "FAIL"), ((5, 2, 3, 4), "FAIL"),
                                   ((1, 6, 7, 8), "FAIL"), ((5, 6, 7, 8), "PASS")):
            with self.subTest(progress=progress):
                lab = mock.Mock()
                joined = {"pawn": True, "guest": True, "connected": True, "black": False, "health": 100,
                          "save": {"guard": True, "adopted": True, "pinned": False,
                                   "loading": False, "verifying": False},
                          "story": dict(zip(("hash", "completed", "unlocked", "episode"), progress), valid=True)}
                title = {"kind": "none", "connected": False, "pawn": False, "save": {"guard": False}}
                solo = {"pawn": True, "guest": False, "connected": False, "black": False,
                        "save": {"guard": False, "loading": False, "verifying": False},
                        "story": {"valid": True, "hash": 1, "completed": 2, "unlocked": 3, "episode": 4}}
                lab.wait_for.side_effect = lambda name, predicate, **kw: next(
                    (state for state in (joined, title, solo) if predicate(state)), None)
                lab.guarded = {"recovery": {"slot.sav": "unchanged"}}
                lab.observe_saves.return_value = []
                lab.debug.return_value = (True, "")
                lab.reveal_title.return_value = (title, "")
                lab.check_saves.return_value = True
                lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
                checks = scenario.Checks()
                scenario.check_successful_solo_adoption(lab, checks, "recovery", (1, 2, 3, 4), later_story=True)
                self.assertEqual(checks.verdict(), expected)
                if expected == "PASS":
                    lab.debug.assert_called_once_with("recovery", "leave-session")
                else:
                    lab.debug.assert_not_called()

    def test_divergent_fake_host_uses_a_copy_of_the_later_save(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            saves = root / "saves" / "account" / "SaveGames"
            saves.mkdir(parents=True)
            (saves / "profile.sav").write_bytes(b"profile")
            (saves / "slot01.sav").write_bytes(b"own")
            late = root / "later.sav"
            late.write_bytes(b"later")
            win64 = root / "win64"
            win64.mkdir()
            lab = mock.Mock(sandboxed={"guest"})
            lab.out = root
            lab.saves.return_value = root / "saves"
            lab.win64.return_value = win64
            lab.sh.return_value = SimpleNamespace(returncode=0, stdout="")
            lab.debug.return_value = (True, "joined")
            lab.wait_for.return_value = {"story": {"valid": True, "hash": 1, "completed": 2,
                                                   "unlocked": 3, "episode": 4}}
            peer = mock.Mock(pid=1234)
            peer.poll.return_value = None

            def start_peer(*args, stdout, **kwargs):
                stdout.write("serving 10 byte save bundle\n")
                stdout.flush()
                return peer

            checks = scenario.Checks()
            with (mock.patch.object(scenario, "LATE_SAVE", late),
                  mock.patch.object(scenario.subprocess, "Popen", side_effect=start_peer) as popen,
                  mock.patch.object(scenario.subprocess, "run",
                                    return_value=SimpleNamespace(returncode=0, stderr="")),
                  mock.patch.object(scenario, "check_successful_solo_adoption") as adoption):
                scenario.scenario_guard_join_divergent(lab, checks)
            host = win64 / "TheysGone-lab-host-saves"
            self.assertEqual((host / "profile.sav").read_bytes(), b"profile")
            self.assertEqual((host / "slot01.sav").read_bytes(), b"later")
            self.assertEqual((saves / "slot01.sav").read_bytes(), b"own")
            self.assertEqual(popen.call_args.args[0][-1], str(host))
            self.assertTrue(adoption.call_args.kwargs["later_story"])
            self.assertEqual(checks.verdict(), "PASS")

    def test_divergent_fake_host_skips_without_a_later_save(self):
        lab = mock.Mock()
        checks = scenario.Checks()
        with tempfile.TemporaryDirectory() as temp:
            with mock.patch.object(scenario, "LATE_SAVE", Path(temp) / "missing.sav"):
                scenario.scenario_guard_join_divergent(lab, checks)
        self.assertEqual(checks.verdict(), "INCOMPLETE")
        lab.create.assert_not_called()

    def test_guard_burst_without_a_guest_does_not_send(self):
        peer = mock.Mock()
        peer.recvfrom.side_effect = socket.timeout
        self.assertFalse(scenario.queue_host_state(peer, 61002, True, strikes=24))
        peer.sendto.assert_not_called()

    def test_title_join_guards_saves_before_the_join_and_rejects_non_solo_state(self):
        lab = mock.Mock(sandboxed={"guest"})
        lab.guarded = {}
        events = []

        def guard(name):
            events.append("baseline")
            lab.guarded[name] = {"slot.sav": str(len(events))}

        def observe(name, label, before):
            events.append("startup checked")
            return []

        lab.guard_saves.side_effect = guard
        lab.observe_saves.side_effect = observe
        lab.reveal_title.return_value = ({"kind": "none", "connected": False}, "")
        lab.debug.side_effect = lambda *args: (events.append("join") or True, "ok")
        self.assertTrue(scenario.start_guest_from_title(lab, scenario.Checks()))
        self.assertEqual(events, ["baseline", "startup checked", "baseline", "join"])
        self.assertIn("guest", lab.guarded)

        lab.reveal_title.return_value = ({"kind": "steam", "host": True, "guest": False, "connected": False}, "")
        self.assertTrue(scenario.start_guest_from_title(lab, scenario.Checks()))

        lab.debug.reset_mock()
        lab.reveal_title.return_value = ({"kind": "lan-join", "connected": True}, "")
        self.assertFalse(scenario.start_guest_from_title(lab, scenario.Checks()))
        lab.debug.assert_not_called()

    def test_settled_guest_needs_a_finished_adopted_load(self):
        state = {"connected": True, "pawn": True, "health": 1.0,
                 "save": {"guard": True, "adopted": True, "pinned": False, "loading": False, "verifying": False}}
        self.assertTrue(scenario.settled_guest(state))
        for key, value in (("guard", False), ("adopted", False), ("pinned", True),
                           ("loading", True), ("verifying", True)):
            with self.subTest(key=key):
                self.assertFalse(scenario.settled_guest({**state, "save": {**state["save"], key: value}}))
                incomplete = {**state["save"]}
                del incomplete[key]
                self.assertFalse(scenario.settled_guest({**state, "save": incomplete}))
        self.assertFalse(scenario.settled_guest({**state, "connected": False}))
        self.assertFalse(scenario.settled_guest({**state, "health": 0}))

    def test_solo_gameplay_accepts_an_empty_auto_hosted_lobby_but_not_unsafe_states(self):
        state = {"pawn": True, "kind": "steam", "guest": False, "connected": False, "black": False,
                 "save": {"guard": False, "loading": False, "verifying": False}}
        self.assertTrue(scenario.solo_gameplay(state))
        self.assertTrue(scenario.solo_gameplay({**state, "kind": "none"}))
        for key, value in (("pawn", False), ("guest", True), ("connected", True), ("black", True)):
            with self.subTest(key=key):
                self.assertFalse(scenario.solo_gameplay({**state, key: value}))
                missing = dict(state)
                del missing[key]
                self.assertFalse(scenario.solo_gameplay(missing))
        for key in ("guard", "loading", "verifying"):
            with self.subTest(key=key):
                self.assertFalse(scenario.solo_gameplay({**state, "save": {**state["save"], key: True}}))
                incomplete = dict(state["save"])
                del incomplete[key]
                self.assertFalse(scenario.solo_gameplay({**state, "save": incomplete}))

    def test_story_identity_requires_valid_complete_numeric_fields(self):
        story = {"valid": True, "hash": 1, "completed": 2, "unlocked": 3, "episode": 4}
        self.assertEqual(scenario.story_identity({"story": story}), (1, 2, 3, 4))
        self.assertIsNone(scenario.story_identity({"story": {**story, "valid": False}}))
        for key in ("hash", "completed", "unlocked", "episode"):
            with self.subTest(key=key):
                self.assertIsNone(scenario.story_identity({"story": {**story, key: None}}))
                self.assertIsNone(scenario.story_identity({"story": {**story, key: True}}))

    def test_return_to_own_save_stops_when_the_title_is_not_verified(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "left")
        lab.wait_for.side_effect = [{"connected": False, "health": 1}, {"pawn": False, "kind": "none"}]
        lab.snapshot.return_value = {"avatar": {"live": False}}
        lab.reveal_title.return_value = (None, "title not verified")
        checks = scenario.Checks()
        with mock.patch.object(scenario.time, "sleep"):
            self.assertEqual(scenario.leave_to_own_save(lab, checks), {})
        self.assertEqual(checks.verdict(), "FAIL")
        lab.sh.assert_not_called()
        lab.check_saves.assert_not_called()

    def test_return_does_not_claim_avatar_removed_without_a_snapshot(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "left")
        lab.wait_for.side_effect = [{"connected": False, "health": 1}, None]
        lab.snapshot.return_value = None
        checks = scenario.Checks()
        with mock.patch.object(scenario.time, "sleep"):
            scenario.leave_to_own_save(lab, checks)
        avatar = next(check for check in checks.items if check.name == "host removes the departed guest's avatar")
        self.assertEqual(avatar.state, "FAIL")

    def test_return_to_own_save_stops_when_guarded_saves_changed(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "left")
        lab.wait_for.side_effect = [{"connected": False, "health": 1}, {"pawn": False, "kind": "none"}]
        lab.snapshot.return_value = {"avatar": {"live": False}}
        lab.reveal_title.return_value = ({"pawn": False, "save": {"guard": False}}, "")
        lab.title_row_position.return_value = (0, 0)
        lab.check_saves.return_value = False
        with mock.patch.object(scenario.time, "sleep"):
            self.assertEqual(scenario.leave_to_own_save(lab, scenario.Checks()), {})
        lab.sh.assert_not_called()

    def test_return_to_own_save_stops_without_a_verified_continue_row(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "left")
        lab.wait_for.side_effect = [{"connected": False, "health": 1}, {"pawn": False, "kind": "none"}]
        lab.snapshot.return_value = {"avatar": {"live": False}}
        lab.reveal_title.return_value = ({"pawn": False, "save": {"guard": False}}, "")
        lab.title_row_position.return_value = None
        with mock.patch.object(scenario.time, "sleep"):
            self.assertEqual(scenario.leave_to_own_save(lab, scenario.Checks()), {})
        lab.check_saves.assert_not_called()
        lab.sh.assert_not_called()

    def test_return_stops_if_solo_gameplay_is_not_verified(self):
        lab = mock.Mock()
        lab.debug.return_value = (True, "left")
        lab.wait_for.side_effect = [{"connected": False, "health": 1}, {"pawn": False, "kind": "none"}, None]
        lab.snapshot.return_value = {"avatar": {"live": False}}
        lab.reveal_title.return_value = ({"pawn": False, "save": {"guard": False}}, "")
        lab.title_row_position.return_value = (0, 0)
        lab.check_saves.return_value = True
        lab.sh.return_value = subprocess.CompletedProcess([], 0, stdout="", stderr="")
        checks = scenario.Checks()
        with mock.patch.object(scenario.time, "sleep"):
            self.assertEqual(scenario.leave_to_own_save(lab, checks), {})
        self.assertEqual(checks.verdict(), "FAIL")

    def test_recovery_compares_progress_after_the_guest_save_settles(self):
        lab = mock.Mock(sandboxed={"guest"})
        lab.sh.return_value = subprocess.CompletedProcess([], 0, stdout="", stderr="")
        settled = False

        def settle(_name):
            nonlocal settled
            settled = True

        def state(name, *_args, **_kwargs):
            if name == "host":
                return {"story": {"valid": True, "hash": 1, "completed": 5}}
            return {"pawn": True, "story": {"valid": True, "hash": 2 if settled else 1, "completed": 0,
                                             "unlocked": 3, "episode": 2}}

        lab.settle_saves.side_effect = settle
        lab.wait_for.side_effect = state
        lab.debug.return_value = (False, "stop after baseline")
        with (mock.patch.object(scenario, "LATE_SAVE", SimpleNamespace(is_file=lambda: True)),
              mock.patch.object(scenario, "start_host", return_value=True)):
            checks = scenario.Checks()
            scenario.scenario_save_recovery(lab, checks)
        self.assertTrue(any(check.name == "host and guest start with different story progress"
                            and check.state == "PASS" for check in checks.items))
        lab.guard_saves.assert_called_once_with("guest")

    def test_recovery_requires_original_story_in_unguarded_solo_gameplay(self):
        lab = mock.Mock(sandboxed={"guest"})
        lab.sh.return_value = subprocess.CompletedProcess([], 0, stdout="", stderr="")
        lab.debug.return_value = (True, "joined")
        story = {"valid": True, "hash": 2, "completed": 0, "unlocked": 3, "episode": 2}
        solo = {"pawn": True, "kind": "steam", "guest": False, "connected": False, "black": False,
                "save": {"guard": False, "loading": False, "verifying": False}, "story": story}
        candidates = [
            {**solo, "pawn": False},
            {**solo, "guest": True},
            {**solo, "connected": True},
            {**solo, "black": True},
            {**solo, "save": {**solo["save"], "guard": True}},
            {**solo, "save": {**solo["save"], "loading": True}},
            {**solo, "save": {**solo["save"], "verifying": True}},
            {**solo, "story": {**story, "episode": 3}},
        ]
        guest_calls = 0

        def wait(name, predicate, **_kwargs):
            nonlocal guest_calls
            if name == "host":
                return {"story": {"valid": True, "hash": 1, "completed": 5}}
            guest_calls += 1
            if guest_calls == 1:
                return solo
            for candidate in candidates:
                self.assertFalse(predicate(candidate))
            self.assertTrue(predicate(solo))
            return solo

        lab.wait_for.side_effect = wait
        with (mock.patch.object(scenario, "LATE_SAVE", SimpleNamespace(is_file=lambda: True)),
              mock.patch.object(scenario, "start_host", return_value=True),
              mock.patch.object(scenario, "check_joined", return_value=True),
              mock.patch.object(scenario, "leave_to_own_save", return_value=solo)):
            checks = scenario.Checks()
            scenario.scenario_save_recovery(lab, checks)
        self.assertEqual(checks.verdict(), "PASS")

    def test_autolan_recovery_requires_host_goodbye_and_original_solo_story(self):
        guest, host = "auto-guest-123456789abc", "auto-host-123456789abc"
        own_story = {"valid": True, "hash": 1, "completed": 2, "unlocked": 3, "episode": 4}
        host_story = {"valid": True, "hash": 5, "completed": 6, "unlocked": 7, "episode": 8}
        initial = {"kind": "lan-join", "connected": False, "pawn": True, "black": False,
                   "save": {"guard": False}, "story": own_story}
        adopted = {"kind": "lan-join", "connected": True, "pawn": True, "black": False, "health": 100,
                   "save": {"guard": True, "adopted": True, "pinned": False, "loading": False, "verifying": False},
                   "story": host_story}
        left = {"kind": "none", "connected": False, "pawn": True}
        returned = {"kind": "none", "connected": False, "pawn": False}
        solo = {"kind": "none", "guest": False, "connected": False, "pawn": True, "black": False,
                "save": {"guard": False, "loading": False, "verifying": False}, "story": own_story}
        for outcome in ("pass", "no goodbye", "session retained"):
            with self.subTest(outcome=outcome):
                lab = mock.Mock()
                lab.guarded = {guest: {"slot01.sav": "hash"}}
                lab.sh.return_value = subprocess.CompletedProcess([], 0, stdout="", stderr="")
                lab.debug.return_value = (True, "host left")
                lab.observe_saves.return_value = []
                lab.reveal_title.return_value = ({"kind": "none", "save": {"guard": False}}, "")
                lab.check_saves.return_value = True
                states = iter([initial, {"story": host_story}, adopted, left if outcome == "pass" else None,
                               returned, solo])

                def wait(_name, predicate, **_kwargs):
                    state = next(states)
                    if state is not None:
                        self.assertTrue(predicate(state))
                    if state is left:
                        self.assertFalse(predicate({"kind": "lan-join", "connected": False}))
                    if state is solo:
                        self.assertFalse(predicate({**solo, "story": host_story}))
                    return state

                lab.wait_for.side_effect = wait
                checks = scenario.Checks()
                with (mock.patch.object(scenario, "uuid4", return_value=SimpleNamespace(hex="123456789abc")),
                      mock.patch.object(scenario, "LATE_SAVE", SimpleNamespace(is_file=lambda: True)),
                      mock.patch.object(scenario, "start_host", return_value=True),
                      mock.patch.object(scenario, "check_joined", return_value=True),
                      mock.patch.object(scenario, "wait_log", return_value=None if outcome == "no goodbye" else "seen")):
                    scenario.scenario_save_recovery_autolan(lab, checks)
                self.assertEqual(checks.verdict(), "PASS" if outcome == "pass" else "FAIL")
                lab.create.assert_called_once_with(guest, Transport="udp", PeerHost=scenario.SANDBOX_GATEWAY,
                                                   Port=str(scenario.HOST_PORT + 1), PeerPort=str(scenario.HOST_PORT),
                                                   PlayerName="Guest")
                lab.debug.assert_called_once_with(host, "leave-session")
                if outcome == "pass":
                    lab.reveal_title.assert_called_once()
                    lab.check_saves.assert_called_once()
                else:
                    lab.reveal_title.assert_not_called()
                    lab.check_saves.assert_not_called()


class UseSaveTests(unittest.TestCase):
    def test_save_replaces_every_save_but_the_profile_in_each_folder(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            late = root / "late.sav"
            late.write_bytes(b"late")
            lab = scenario.Lab.__new__(scenario.Lab)
            lab.commands = open(root / "commands.log", "w", encoding="utf-8")
            lab.saves = lambda name: root / "Saved"
            for folder in (root / "Saved" / "account" / "SaveGames", root / "Saved" / "SaveGames"):
                folder.mkdir(parents=True)
                for name in ("autosave01.sav", "slot01.sav", "profile.sav"):
                    (folder / name).write_bytes(b"old")
            lab.use_save("host", late)
            lab.commands.close()
            for folder in (root / "Saved" / "account" / "SaveGames", root / "Saved" / "SaveGames"):
                self.assertEqual(sorted(path.name for path in folder.iterdir()), ["profile.sav", "slot01.sav"])
                self.assertEqual((folder / "slot01.sav").read_bytes(), b"late")
                self.assertEqual((folder / "profile.sav").read_bytes(), b"old")


class EnterStartupStallTests(unittest.TestCase):
    NETWORK = "[16:42:30.798] network: UDP port 27777 open\n"

    def enter(self, log: str, stall: str, timeout: str) -> subprocess.CompletedProcess:
        with tempfile.TemporaryDirectory() as tmp:
            win64 = Path(tmp) / "host" / "game" / "BendGame" / "Binaries" / "Win64"
            win64.mkdir(parents=True)
            (win64 / "TheysGone.log").write_text(log)
            env = {**os.environ, "THEYS_GONE_LAB": tmp, "THEYS_GONE_LAB_STALL": stall}
            return subprocess.run(["bash", str(scenario.LAB_SH), "enter", "host", timeout], env=env,
                                  capture_output=True, text=True, timeout=30)

    def test_network_without_a_plugin_tick_is_a_startup_stall(self):
        result = self.enter(self.NETWORK, stall="0", timeout="60")
        self.assertEqual(result.returncode, 1)
        self.assertIn("startup stall", result.stderr)
        self.assertIn("startup stall", scenario.command_output(result))

    def test_a_ticking_plugin_is_not_a_stall(self):
        result = self.enter(self.NETWORK + "[16:42:35.538] perf: updates=3.9/s\n", stall="0", timeout="1")
        self.assertEqual(result.returncode, 1)
        self.assertNotIn("startup stall", result.stderr)
        self.assertIn("did not load", result.stderr)


if __name__ == "__main__":
    unittest.main()
