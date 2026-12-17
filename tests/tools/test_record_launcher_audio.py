"""Recorder follows only the current game's live launcher audio endpoint."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('record_vr_audio', Path(__file__).resolve().parents[2] / 'scripts/record-vr.py')
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)


class Kernel:
    def __init__(self, alive=True):
        self.alive = alive
        self.closed = 0

    def GetTickCount(self):
        return 10000

    def OpenProcess(self, rights, inherit, pid):
        assert rights == 0x100000 and not inherit and pid == 123
        return 7

    def WaitForSingleObject(self, handle, timeout):
        assert handle == 7 and timeout == 0
        return 0x102 if self.alive else 0

    def CloseHandle(self, handle):
        assert handle == 7
        self.closed += 1


class LauncherAudio(unittest.TestCase):
    def status(self, folder, **changes):
        state = dict(gamePid=42, launcherPid=123, phase='running', updatedTick=9900,
                     audioEndpointId='actual-headset', audioEndpointName='VR headphones',
                     audioRouteVerified=True, audioRequestedEndpointId='requested-headset')
        state.update(changes)
        Path(folder, 'ContractsVRLauncher-status.json').write_text(json.dumps(state), encoding='utf-8')

    def test_explicit_recorder_override_wins_without_inspecting_other_processes(self):
        self.assertEqual(r.launcher_audio_device(42, 'my-output', '.', None), 'my-output')

    def test_live_game_session_endpoint_wins_over_merely_requested_device(self):
        with tempfile.TemporaryDirectory() as folder:
            self.status(folder)
            kernel = Kernel()
            self.assertEqual(r.launcher_audio_device(42, '', folder, kernel, 0), 'actual-headset')
            self.assertEqual(kernel.closed, 1)

    def test_other_game_stale_status_and_dead_launcher_cannot_redirect_recording(self):
        with tempfile.TemporaryDirectory() as folder:
            for changes in (dict(gamePid=99), dict(updatedTick=4000), dict(phase='finished')):
                self.status(folder, **changes)
                self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(), 0), '')
            self.status(folder)
            self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(False), 0), '')

    def test_startup_can_follow_selected_target_while_game_is_silent(self):
        with tempfile.TemporaryDirectory() as folder:
            self.status(folder, audioRouteVerified=False)
            self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(), 0), 'requested-headset')

    def test_root_recorder_finds_the_running_package_and_preserves_default_without_status(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(), 0), '')
            package = Path(folder, 'dist-vr-contracts-feedback-fixes-r6')
            package.mkdir()
            self.status(package)
            self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(), 0), 'actual-headset')

    def test_invalid_json_does_not_prevent_default_system_audio_capture(self):
        with tempfile.TemporaryDirectory() as folder:
            for text in ('{', '[]', 'null'):
                Path(folder, 'ContractsVRLauncher-status.json').write_text(text, encoding='utf-8')
                self.assertEqual(r.launcher_audio_device(42, '', folder, Kernel(), 0), '')


if __name__ == '__main__':
    unittest.main()
