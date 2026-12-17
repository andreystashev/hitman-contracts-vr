import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location("installer_stage", Path(__file__).resolve().parents[2] / "scripts/stage-installer.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class Staging(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="ContractsVR-stage-tests-")
        self.base = Path(self.temporary.name)
        self.root = self.base / "repository"
        self.package = self.base / "runtime"
        self.root.mkdir()
        self.package.mkdir()
        self.guard = self.base / "ContractsVRSetupGuard.exe"
        self.guard.write_bytes(b"fixture guard")
        (self.root / "installer").mkdir()
        (self.root / "installer/cleanup-previous-install.ps1").write_text("# checked installer helper fixture")
        runtime_files = MODULE.RUNTIME_FILES + MODULE.DXVK_FILES
        for name in runtime_files:
            path = self.package / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(("verified fixture: " + name).encode("ascii"))
        renderer = {"files": {name: MODULE.sha((self.package / "renderer-dxvk-x86" / name).read_bytes())
                              for name in ("d3d8.dll", "d3d9.dll", "dxvk.conf", "LICENSE")}}
        (self.package / "renderer-dxvk-x86/provenance.json").write_text(json.dumps(renderer))
        self.source = {"sourceCommit": "a" * 40, "sourceDirty": False, "installerVersion": "0.1.0.12",
                       "files": [{"file": name, "sha256": MODULE.sha((self.package / name).read_bytes())}
                                 for name in runtime_files]}
        self.write_manifest()
        (self.root / "vr.ini").write_text("[VR]\nDisableVSync=1\nPreservedTuning=42\n[Weapon]\nPhysicalReload=1\n")
        (self.root / "mod.ini").write_text("[HUD]\nCrosshairs=0\n[UI]\nWristControlHints=0\n")
        # These represent a developer's live settings and must never be staged.
        (self.package / "launcher.ini").write_text("[Launcher]\nGameExe=C:\\private-user\\HitmanContracts.exe\n")
        (self.package / "mod.ini").write_text("[HUD]\nCrosshairs=1\n[UI]\nWristControlHints=0\n")
        (self.package / "ContractsVR.log").write_text("private logs")
        self.docs = self.root
        (self.root / "Record-Contracts-VR.cmd").write_text("@echo off\nrem checked recorder launcher fixture\n")
        for name in MODULE.DOCUMENTS:
            (self.docs / name).write_text("English release fixture " + name)
        for name in ("LICENSE", "vendor/minhook/LICENSE.txt", "vendor/OPENVR-LICENSE"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("license fixture")
        self.output = self.base / "payload"

    def tearDown(self):
        self.temporary.cleanup()

    def write_manifest(self):
        (self.package / "build-manifest.json").write_text(json.dumps(self.source))

    def stage(self):
        return MODULE.stage(self.root, self.package, self.guard, self.output, "0.1.0.12")

    def test_defaults_privacy_and_hashes(self):
        result = self.stage()
        self.assertIn("Crosshairs=0", (self.output / "mod.ini").read_text())
        self.assertIn("WristControlHints=0", (self.output / "mod.ini").read_text())
        self.assertIn("DisableVSync=1", (self.output / "vr.ini").read_text())
        self.assertIn("PreservedTuning=42", (self.output / "vr.ini").read_text())
        self.assertIn("PhysicalReload=1", (self.output / "vr.ini").read_text())
        self.assertIn("GameExe=\n", (self.output / "launcher.ini").read_text())
        self.assertIn("Connection=Auto\n", (self.output / "launcher.ini").read_text())
        for name in ("ContractsOpenXRHost.exe", "openxr_loader.dll", "OPENXR-LICENSE", "JSONCPP-LICENSE"):
            self.assertTrue((self.output / name).is_file())
        self.assertNotIn("private-user", (self.output / "launcher.ini").read_text())
        self.assertFalse((self.output / "ContractsVR.log").exists())
        self.assertTrue((self.output / "scripts/collect-contracts-diagnostics.ps1").is_file())
        self.assertIn("collect-contracts-diagnostics.ps1", (self.output / "Collect-Contracts-Diagnostics.cmd").read_text())
        self.assertEqual(len(result["files"]), len(list(self.output.rglob("*"))) - len([p for p in self.output.rglob("*") if p.is_dir()]) - 1)
        for record in result["files"]:
            self.assertEqual(record["sha256"], MODULE.sha((self.output / record["file"]).read_bytes()))
        self.assertIn("-Action Restore", (self.output / "Restore-Contracts-WineD3D.cmd").read_text())

    def test_each_openxr_runtime_file_is_required(self):
        for name in ("ContractsOpenXRHost.exe", "openxr_loader.dll", "OPENXR-LICENSE", "JSONCPP-LICENSE"):
            with self.subTest(name=name):
                path = self.package / name
                data = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(ValueError, "Missing"):
                    self.stage()
                self.assertFalse(self.output.exists())
                path.write_bytes(data)

    def test_openxr_only_package_without_dxvk(self):
        self.source["files"] = [r for r in self.source["files"] if r["file"] not in MODULE.DXVK_FILES]
        self.write_manifest()
        self.stage()
        self.assertTrue((self.output / "ContractsOpenXRHost.exe").is_file())
        self.assertTrue((self.output / "LICENSE").is_file())
        self.assertFalse((self.output / "ContractsVRHost.exe").exists())
        self.assertFalse((self.output / "renderer-dxvk-x86").exists())

    def test_changed_runtime_rejected_without_output(self):
        (self.package / "ContractsVR.dll").write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "changed"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_missing_manifest_binary_rejected(self):
        self.source["files"].pop(0)
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "unverified"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_unsafe_manifest_rejected(self):
        self.source["files"].append({"file": "../escape", "sha256": "a" * 64})
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "Unsafe"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_duplicate_manifest_rejected(self):
        self.source["files"].append({"file": "CONTRACTSVR.EXE", "sha256": "a" * 64})
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.stage()

    def test_missing_notice_rejected(self):
        (self.root / "vendor/minhook/LICENSE.txt").unlink()
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_version_mismatch_rejected(self):
        self.source["installerVersion"] = "0.1.0.13"
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "version"):
            self.stage()

    def test_license_case_collision_rejected(self):
        licenses = self.docs / "licenses"
        licenses.mkdir()
        (licenses / "MINHOOK-LICENSE.txt").write_text("license fixture")
        with self.assertRaisesRegex(ValueError, "case-insensitive"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_identical_canonical_license_has_one_record(self):
        licenses = self.docs / "licenses"
        licenses.mkdir()
        (licenses / "MinHook-LICENSE.txt").write_text("license fixture")
        result = self.stage()
        records = [record for record in result["files"] if record["file"].casefold() == "licenses/minhook-license.txt"]
        self.assertEqual(len(records), 1)

    def test_existing_output_is_untouched(self):
        self.output.mkdir()
        marker = self.output / "marker"
        marker.write_bytes(b"preserve")
        with self.assertRaisesRegex(ValueError, "new staging"):
            self.stage()
        self.assertEqual(marker.read_bytes(), b"preserve")

    def add_on12(self):
        for name in MODULE.ON12_FILES + MODULE.ON12_MANAGERS:
            path = self.package / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(("checked On12 fixture " + name).encode("ascii"))
        path = self.package / "renderer-on12-x86/provenance.json"
        path.write_text(json.dumps({"backend": "d3d8to9-microsoft-d3d9on12", "files": [
            {"file": "d3d8.dll", "sha256": MODULE.sha((self.package / "renderer-on12-x86/d3d8.dll").read_bytes())}]}))
        for name in MODULE.ON12_FILES + MODULE.ON12_MANAGERS:
            self.source["files"].append({"file": name, "sha256": MODULE.sha((self.package / name).read_bytes())})
        self.write_manifest()

    def test_on12_is_complete_verified_optional_payload(self):
        self.add_on12()
        self.stage()
        for name in MODULE.ON12_FILES + MODULE.ON12_MANAGERS:
            self.assertEqual((self.output / name).read_bytes(), (self.package / name).read_bytes())
        self.assertIn("Renderer=on12", (self.output / "launcher.ini").read_text())
        self.assertIn("ExperimentalOn12=1", (self.output / "launcher.ini").read_text())
        self.assertIn("ExperimentalOpenGL=0", (self.output / "launcher.ini").read_text())

    def test_incomplete_on12_rejected_before_staging(self):
        self.add_on12()
        self.source["files"] = [r for r in self.source["files"] if r["file"] != "renderer-on12-x86/CheckOn12.exe"]
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "unverified"):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_tampered_on12_rejected(self):
        self.add_on12()
        (self.package / "renderer-on12-x86/d3d8.dll").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "changed"):
            self.stage()
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
