import importlib.util
import tempfile
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location("scenario", Path(__file__).parent / "lab" / "scenario.py")
scenario = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scenario)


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


class CrowdTransformTests(unittest.TestCase):
    def test_reads_manager_spawn_position_and_component_match(self):
        log = (
            "horde-spawn-probe: target 1 2 3; baseline 4000 cm; handle 32888 API 25 cm; "
            "visible match 10 cm"
        )
        self.assertEqual(scenario.crowd_spawn_probe_readback(log), (32888, 4000.0, 25.0, 10.0))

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


class SaveTreeTests(unittest.TestCase):
    def test_reports_changed_added_and_removed_files(self):
        before = {"a": "1", "b": "2", "c": "3"}
        self.assertEqual(scenario.tree_changes(before, {"a": "1", "b": "9", "d": "4"}), ["b", "c", "d"])
        self.assertEqual(scenario.tree_changes(before, dict(before)), [])


class GuestStateTests(unittest.TestCase):
    def test_settled_guest_needs_a_finished_adopted_load(self):
        state = {"connected": True, "pawn": True, "health": 1.0,
                 "save": {"adopted": True, "pinned": False, "loading": False, "verifying": False}}
        self.assertTrue(scenario.settled_guest(state))
        for key, value in (("pinned", True), ("loading", True), ("verifying", True), ("adopted", False)):
            with self.subTest(key=key):
                self.assertFalse(scenario.settled_guest({**state, "save": {**state["save"], key: value}}))
        self.assertFalse(scenario.settled_guest({**state, "connected": False}))
        self.assertFalse(scenario.settled_guest({**state, "health": 0}))


class UseSaveTests(unittest.TestCase):
    def test_save_replaces_every_save_but_the_profile_in_each_folder(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            late = root / "late.sav"
            late.write_bytes(b"late")
            lab = scenario.Lab.__new__(scenario.Lab)
            lab.commands = open(root / "commands.log", "w", encoding="utf-8")
            lab.saves = lambda name: root / "Saved"
            for folder in (root / "Saved" / "76561197999558802" / "SaveGames", root / "Saved" / "SaveGames"):
                folder.mkdir(parents=True)
                for name in ("autosave01.sav", "slot01.sav", "profile.sav"):
                    (folder / name).write_bytes(b"old")
            lab.use_save("host", late)
            lab.commands.close()
            for folder in (root / "Saved" / "76561197999558802" / "SaveGames", root / "Saved" / "SaveGames"):
                self.assertEqual(sorted(path.name for path in folder.iterdir()), ["profile.sav", "slot01.sav"])
                self.assertEqual((folder / "slot01.sav").read_bytes(), b"late")
                self.assertEqual((folder / "profile.sav").read_bytes(), b"old")


if __name__ == "__main__":
    unittest.main()
