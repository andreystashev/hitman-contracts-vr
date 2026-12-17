"""Record Hitman: Contracts VR as a continuous, rectilinear MP4."""
import argparse
from collections import deque
import ctypes as C
from ctypes import wintypes
import json
from datetime import datetime
from pathlib import Path
import msvcrt
import math
import os
import re
from typing import NamedTuple
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import wave
import winsound

MAGIC, VERSION = 0x43565248, 8
MAX_WIDTH, MAX_HEIGHT = 8192, 8192
HEADER_SIZE = 192
MAX_IMAGE = MAX_WIDTH * MAX_HEIGHT * 4
EYE_SIZE = (96 + MAX_IMAGE + 63) // 64 * 64  # src/shared/ipc/vr_ipc.hpp: alignas(64) EyeFrame
MAP_SIZE = HEADER_SIZE + 2 * EYE_SIZE
RECORDING_SIZE = (1920, 1080)
RECORDING_4K = (3840, 2160)
RECORDING_RESOLUTIONS = {'1080p': RECORDING_SIZE, '4k': RECORDING_4K}
RECORDING_MAGIC, RECORDING_VERSION = 0x52564348, 2
RECORDING_MAX_WIDTH, RECORDING_MAX_HEIGHT = RECORDING_4K
RECORDING_MAP_SIZE = 128 + RECORDING_MAX_WIDTH * RECORDING_MAX_HEIGHT * 4
SCENE, UI, SCOPE, CONTEXT = 1, 2, 3, 4  # VRIPC frame kinds.


class Frame(NamedTuple):
    width: int
    height: int
    pixels: bytes
    fov: tuple
    kind: int


class RecordingHotkeys:
    START, STOP, START_4K = 1, 2, 3
    MESSAGE = 0x0312  # WM_HOTKEY

    def __init__(self):
        self.user = C.WinDLL('user32', use_last_error=True)
        self.user.RegisterHotKey.argtypes = [wintypes.HWND, C.c_int, wintypes.UINT, wintypes.UINT]
        self.user.UnregisterHotKey.argtypes = [wintypes.HWND, C.c_int]
        self.user.PeekMessageW.argtypes = [C.POINTER(wintypes.MSG), wintypes.HWND,
                                          wintypes.UINT, wintypes.UINT, wintypes.UINT]
        self.registered = []
        for action, key in ((self.START, 0x79), (self.STOP, 0x7A), (self.START_4K, 0x77)):
            if not self.user.RegisterHotKey(None, action, 0x4004, key):  # SHIFT | NOREPEAT
                self.close()
                raise RuntimeError(f'Cannot register Shift+F{key - 0x6F}. Close the application using it and retry.')
            self.registered.append(action)

    def poll(self):
        messages = []
        message = wintypes.MSG()
        while self.user.PeekMessageW(C.byref(message), None, self.MESSAGE, self.MESSAGE, 1):
            messages.append(message.wParam)
        return messages

    def close(self):
        for action in self.registered:
            self.user.UnregisterHotKey(None, action)
        self.registered.clear()


def recording_cue(starting, device):
    tones = (900, 1200) if starting else (1200, 900)
    if device:
        try:
            import numpy as np
            import soundcard as sc
            t = np.arange(4800) / 48000
            envelope = np.minimum(1, np.minimum(t / .008, (.1 - t) / .008))
            first, second = (.18 * np.sin(2 * np.pi * frequency * t) * envelope for frequency in tones)
            samples = np.concatenate((first, np.zeros(1440), second))
            sc.get_speaker(device).play(np.column_stack((samples, samples)), samplerate=48000)
            return
        except Exception as error:
            print(f'Recorder cue could not use the game audio device: {error}', flush=True)
    try:
        for frequency in tones:
            winsound.Beep(frequency, 100)
    except RuntimeError as error:
        print(f'Recorder cue unavailable: {error}', flush=True)


class CompositorFrames:
    """Own the opt-in recorder request; the host publishes the complete VR view.

    This is separate from the read-only game transport. It never writes to a
    game/host mapping and never takes ownership of an existing recording.
    """
    def __init__(self, kernel, pid, eye, fps, size):
        self.kernel, self.pid, self.eye, self.fps = kernel, pid, eye, fps
        self.size = size
        self.last_frame = None
        self.handle = self.address = None
        self.stop_event = threading.Event()
        self.thread = None
        kernel.GetTickCount.argtypes = []
        kernel.GetTickCount.restype = C.c_uint32
        kernel.CreateFileMappingW.argtypes = [C.c_void_p, C.c_void_p, C.c_uint32,
            C.c_uint32, C.c_uint32, C.c_wchar_p]
        kernel.CreateFileMappingW.restype = C.c_void_p
        self.handle = kernel.CreateFileMappingW(C.c_void_p(-1), None, 4, 0,
            RECORDING_MAP_SIZE, f'Local\\ContractsVR-Recording-{pid}')
        if not self.handle:
            raise C.WinError(C.get_last_error())
        if C.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
            kernel.CloseHandle(self.handle)
            self.handle = None
            raise RuntimeError('A Contracts recorder is already attached to this game.')
        self.address = kernel.MapViewOfFile(self.handle, 0xF001F, 0, 0, RECORDING_MAP_SIZE)
        if not self.address:
            self.close()
            raise C.WinError(C.get_last_error())
        C.memmove(self.address, struct.pack('<4I', RECORDING_MAGIC, RECORDING_VERSION,
            RECORDING_MAP_SIZE, pid), 16)
        self.publish_request()
        self.thread = threading.Thread(target=self.heartbeat, daemon=True)
        self.thread.start()

    def publish_request(self, stopping=False):
        base = self.address
        sequence = C.c_uint32.from_address(base + 16).value
        C.c_uint32.from_address(base + 16).value = (sequence + 1) & 0xffffffff
        C.memmove(base + 20, struct.pack('<7I', 0 if stopping else self.kernel.GetTickCount(),
            os.getpid(), self.eye, self.fps, *self.size, 0), 28)
        C.c_uint32.from_address(base + 16).value = (sequence + 2) & 0xffffffff

    def heartbeat(self):
        while not self.stop_event.wait(.25):
            self.publish_request()

    def read(self):
        base = self.address
        for _ in range(3):
            sequence = C.c_uint32.from_address(base + 64).value
            if not sequence or sequence & 1:
                continue
            host, tick, error, kind, width, height, stride = struct.unpack('<2Ii4I', C.string_at(base + 68, 28))
            frame_id = C.c_uint64.from_address(base + 96).value
            fresh = host and tick and ((self.kernel.GetTickCount() - tick) & 0xffffffff) <= 2000
            key = (host, frame_id)
            valid = (fresh and not error and frame_id and kind == SCENE and
                     (width, height) == self.size and stride == width * 4 and key != self.last_frame)
            pixels = C.string_at(base + 128, stride * height) if valid else b''
            if sequence != C.c_uint32.from_address(base + 64).value:
                continue
            if fresh and error:
                raise RuntimeError(f'Complete VR/HUD recording failed (host error {error}). '
                    'The recording parts are preserved; see ContractsVRHost.log.')
            if valid:
                self.last_frame = key
                # The mirror has already projected this image into the recording canvas.
                return kind, Frame(width, height, pixels, (), kind)
            return kind if fresh else 0, None
        return 0, None

    def stop(self):
        self.stop_event.set()
        if self.thread:
            self.thread.join(timeout=1)
        if self.address and (not self.thread or not self.thread.is_alive()):
            self.publish_request(stopping=True)

    def close(self):
        self.stop()
        if self.address:
            self.kernel.UnmapViewOfFile(self.address)
            self.address = None
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None


def video_rect(frame, horizontal_fov=90, output=RECORDING_SIZE):
    """Crop in projection tangent space, not in texture pixel aspect space."""
    width, height = frame.width, frame.height
    ow, oh = output
    source = (0, 0, width, height)
    if frame.kind == 1 and len(frame.fov) == 4 and all(
            math.isfinite(v) and .01 < v <= 10 for v in frame.fov):
        left, right, up, down = frame.fov
        aspect = ow / oh
        tangent = min(math.tan(math.radians(horizontal_fov) / 2),
                      left, right, up * aspect, down * aspect)
        x0 = round(width * (left - tangent) / (left + right))
        x1 = round(width * (left + tangent) / (left + right))
        y0 = round(height * (up - tangent / aspect) / (up + down))
        y1 = round(height * (up + tangent / aspect) / (up + down))
        source = (x0, y0, max(1, x1 - x0), max(1, y1 - y0))
        return source, (0, 0, ow, oh)
    # Native menus and fullscreen scopes already have ordinary image geometry.
    scale = min(ow / width, oh / height)
    dw, dh = round(width * scale), round(height * scale)
    return source, ((ow - dw) // 2, (oh - dh) // 2, dw, dh)


class BitmapInfo(C.Structure):
    _fields_ = [('size', C.c_uint32), ('width', C.c_int32), ('height', C.c_int32),
                ('planes', C.c_uint16), ('bits', C.c_uint16),
                ('compression', C.c_uint32), ('image_bytes', C.c_uint32),
                ('xppm', C.c_int32), ('yppm', C.c_int32),
                ('used', C.c_uint32), ('important', C.c_uint32)]

    @classmethod
    def bgra(cls, width, height):
        return cls(C.sizeof(cls), width, -height, 1, 32, 0, width * height * 4, 0, 0, 0, 0)


class NaturalView:
    """Native Windows resampling, without adding a Python imaging dependency."""
    def __init__(self, horizontal_fov=90, output=RECORDING_SIZE, projection=True):
        self.horizontal_fov, self.output = horizontal_fov, output
        self.projection = projection
        self.dc = self.bitmap = self.previous = None
        self.bits = C.c_void_p()
        self.gdi = g = C.WinDLL('gdi32', use_last_error=True)
        g.CreateCompatibleDC.argtypes = [C.c_void_p]
        g.CreateCompatibleDC.restype = C.c_void_p
        g.CreateDIBSection.argtypes = [C.c_void_p, C.POINTER(BitmapInfo), C.c_uint,
                                      C.POINTER(C.c_void_p), C.c_void_p, C.c_uint32]
        g.CreateDIBSection.restype = C.c_void_p
        g.SelectObject.argtypes = [C.c_void_p, C.c_void_p]
        g.SelectObject.restype = C.c_void_p
        g.DeleteObject.argtypes = g.DeleteDC.argtypes = [C.c_void_p]
        g.SetStretchBltMode.argtypes = [C.c_void_p, C.c_int]
        g.SetBrushOrgEx.argtypes = [C.c_void_p, C.c_int, C.c_int, C.c_void_p]
        g.PatBlt.argtypes = [C.c_void_p] + [C.c_int] * 4 + [C.c_uint32]
        g.StretchDIBits.argtypes = ([C.c_void_p] + [C.c_int] * 8 +
                                    [C.c_void_p, C.POINTER(BitmapInfo), C.c_uint, C.c_uint32])
        self.dc = g.CreateCompatibleDC(None)
        if self.dc:
            info = BitmapInfo.bgra(*output)
            self.bitmap = g.CreateDIBSection(self.dc, C.byref(info), 0, C.byref(self.bits), None, 0)
        if not self.dc or not self.bitmap or not self.bits.value:
            self.close()
            raise RuntimeError('Cannot allocate the recording projection buffer.')
        self.previous = g.SelectObject(self.dc, self.bitmap)
        g.SetStretchBltMode(self.dc, 4)  # HALFTONE
        g.SetBrushOrgEx(self.dc, 0, 0, None)

    def transform(self, frame):
        source, destination = video_rect(frame if self.projection else frame._replace(kind=0),
                                         self.horizontal_fov, self.output)
        if (frame.width, frame.height) == self.output and source == (0, 0, *self.output) and destination == source:
            return frame.pixels
        info = BitmapInfo.bgra(frame.width, frame.height)
        ow, oh = self.output
        self.gdi.PatBlt(self.dc, 0, 0, ow, oh, 0x42)  # BLACKNESS clears letterboxing.
        result = self.gdi.StretchDIBits(self.dc, *destination, *source,
            C.cast(C.c_char_p(frame.pixels), C.c_void_p), C.byref(info), 0, 0xCC0020)
        if result in (0, -1):
            raise RuntimeError('Cannot resample the recording frame.')
        self.gdi.GdiFlush()
        return C.string_at(self.bits, ow * oh * 4)

    def close(self):
        if self.dc and self.previous:
            self.gdi.SelectObject(self.dc, self.previous)
        if self.bitmap:
            self.gdi.DeleteObject(self.bitmap)
        if self.dc:
            self.gdi.DeleteDC(self.dc)
        self.dc = self.bitmap = self.previous = None


class SystemAudio(threading.Thread):
    """WASAPI loopback of the selected output; never records a microphone."""
    def __init__(self, path, device):
        # SoundCard initializes its module-wide COM library on the importing
        # thread. Keep that on main; the capture worker initializes COM itself.
        try:
            import soundcard
            import numpy
        except ImportError as error:
            raise RuntimeError('For system audio install: python -m pip install SoundCard') from error
        super().__init__(daemon=True)
        self.path, self.device = path, device
        self.ready, self.stop_event = threading.Event(), threading.Event()
        self.error, self.started, self.device_name = None, 0, ''

    def run(self):
        ole = C.OleDLL('ole32')
        initialized = False
        try:
            ole.CoInitializeEx(None, 0)
            initialized = True
            import soundcard as sc
            import numpy as np
            speaker = sc.get_speaker(self.device) if self.device else sc.default_speaker()
            if speaker is None:
                raise RuntimeError('No audio output device found.')
            self.device_name = speaker.name
            loopback = sc.get_microphone(speaker.id, include_loopback=True)
            with wave.open(str(self.path), 'wb') as wav:
                wav.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
                with loopback.recorder(samplerate=48000, channels=2, blocksize=960) as recorder:
                    self.started = time.monotonic()
                    self.ready.set()
                    while not self.stop_event.is_set():
                        samples = recorder.record(numframes=4800)
                        wav.writeframesraw((np.clip(samples, -1, 1) * 32767).astype('<i2').tobytes())
        except Exception as error:
            self.error = str(error)
        finally:
            self.ready.set()
            if initialized:
                ole.CoUninitialize()

    def finish(self):
        self.stop_event.set()
        self.join(timeout=5)
        if self.is_alive() or self.error:
            raise RuntimeError(f'Audio capture failed: {self.error or "device did not stop"}; files: {self.path.parent}')


UNCHANGED = object()


def snapshot(address, eye, kinds=(SCENE, UI, SCOPE, CONTEXT), now=None, seen=None):
    base = address + HEADER_SIZE + eye * EYE_SIZE
    for _ in range(3):
        sequence = C.c_uint32.from_address(base).value
        if not sequence or sequence & 1:
            continue
        width, height, stride, tick = struct.unpack('<4I', C.string_at(base + 16, 16))
        if not (0 < width <= MAX_WIDTH and 0 < height <= MAX_HEIGHT and stride == width * 4):
            return None
        frame_id = C.c_uint64.from_address(base + 32).value
        fov = struct.unpack('<4f', C.string_at(base + 76, 16))
        kind = C.c_uint32.from_address(base + 92).value
        if not frame_id or kind not in kinds or (now is not None and ((now - tick) & 0xffffffff) > 500):
            return None
        if seen is not None and seen.get(eye) == sequence:
            if sequence == C.c_uint32.from_address(base).value:
                return UNCHANGED
            continue
        pixels = C.string_at(base + 96, stride * height)
        if sequence == C.c_uint32.from_address(base).value:
            if seen is not None:
                seen[eye] = sequence
            return Frame(width, height, pixels, fov, kind)
    return None


def read_recording_frame(address, eye, kernel, compositor, seen=None):
    if compositor is None:
        frame = snapshot(address, eye, seen=seen)
        return None if frame is UNCHANGED else frame
    kind, frame = compositor.read()
    # GPU eye textures reach the host without replacing the CPU mapping's last
    # panel. Use the submitted host view to select the recording source.
    if kind == SCENE:
        return frame
    if kind not in (UI, CONTEXT, SCOPE):
        return None
    kinds = (SCOPE,) if kind == SCOPE else (UI, CONTEXT)
    now = kernel.GetTickCount()
    frame = snapshot(address, eye, kinds, now, seen)
    if frame is None:
        frame = snapshot(address, 1 - eye, kinds, now, seen)
    return None if frame is UNCHANGED else frame


def encoder_args(encoder, size=RECORDING_SIZE):
    if encoder == 'nvenc':
        target, limit = ('35M', '60M') if size == RECORDING_4K else ('12M', '24M')
        return ['-c:v', 'h264_nvenc', '-preset', 'medium', '-rc', 'vbr', '-cq', '20',
                '-b:v', target, '-maxrate', limit, '-bufsize', limit]
    return ['-c:v', 'libx264', '-preset', 'veryfast', '-crf', '20']


def select_encoder(ffmpeg, requested, size=RECORDING_SIZE, fps=60):
    """Probe the real driver, not just FFmpeg's compiled encoder list."""
    if requested == 'software':
        return 'software'
    probe = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error',
        '-f', 'lavfi', '-i', f'color=c=black:s={size[0]}x{size[1]}:r={fps}', '-frames:v', '1',
        *encoder_args('nvenc', size), '-pix_fmt', 'yuv420p', '-f', 'null', '-'],
        capture_output=True, timeout=20, creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    if probe.returncode == 0:
        return 'nvenc'
    reason = probe.stderr.decode(errors='replace').strip()
    if requested == 'nvenc':
        raise RuntimeError(f'NVIDIA hardware encoder unavailable: {reason}')
    print('NVIDIA encoder unavailable; using software H.264.', flush=True)
    return 'software'


def find_ffmpeg(software=False):
    if software:
        # VD's minimal binary provides NVENC but does not compile libx264.
        # Keep software encoding on the regular full FFmpeg installation.
        return shutil.which('ffmpeg')
    # Some old FFmpeg builds expose an NVENC API unsupported by new drivers.
    # An existing optional Streamer installation supplies another encoder;
    # discover its actual Windows program folders, without assuming a drive.
    for key in ('ProgramW6432', 'ProgramFiles', 'ProgramFiles(x86)'):
        value = os.environ.get(key)
        if not value or not Path(value).is_absolute():
            continue
        installed = Path(value) / 'Virtual Desktop Streamer' / 'ffmpeg.exe'
        if installed.is_file():
            return str(installed)
    return shutil.which('ffmpeg')


def launcher_audio_device(pid, explicit, folder, kernel, wait_seconds=3):
    """Follow this game's supervised audio route without changing any device.

    Prefer the endpoint observed in the game's real WASAPI session. An explicit
    recorder override always wins. Old launcher files/PIDs never steer capture.
    """
    if explicit:
        return explicit
    folder = Path(folder)
    candidates = [folder / 'ContractsVRLauncher-status.json']
    candidates.extend(folder.glob('dist-vr-contracts-*/ContractsVRLauncher-status.json'))
    if folder.name.startswith('dist-vr-contracts-'):
        candidates.append(folder.parent / 'ContractsVRLauncher-status.json')
    deadline = time.monotonic() + wait_seconds
    while True:
        pending = ''
        for path in candidates:
            try:
                if path.stat().st_size > 65536:
                    continue
                state = json.loads(path.read_text(encoding='utf-8-sig'))
                if not isinstance(state, dict):
                    continue
                if state.get('gamePid') != pid or state.get('phase') != 'running':
                    continue
                tick = int(state.get('updatedTick', 0))
                if not tick or ((kernel.GetTickCount() - tick) & 0xffffffff) > 5000:
                    continue
                launcher = kernel.OpenProcess(0x00100000, False, int(state.get('launcherPid', 0)))
                if not launcher:
                    continue
                try:
                    alive = kernel.WaitForSingleObject(launcher, 0) == 0x102
                finally:
                    kernel.CloseHandle(launcher)
                if not alive:
                    continue
                actual = state.get('audioEndpointId', '')
                if state.get('audioRouteVerified') and isinstance(actual, str) and actual:
                    print('Audio follows the game: ' + str(state.get('audioEndpointName') or actual), flush=True)
                    return actual
                requested = state.get('audioRequestedEndpointId', '')
                if isinstance(requested, str):
                    pending = requested
            except (OSError, ValueError, TypeError):
                continue
        if not pending or time.monotonic() >= deadline:
            if pending:
                print('Audio follows the device selected in the launcher.', flush=True)
            return pending
        time.sleep(.1)


def recorded_duration(ffmpeg, video):
    """Probe the captured video with the same FFmpeg; ffprobe is not required."""
    probe = subprocess.run([ffmpeg, '-nostdin', '-hide_banner', '-i', str(video)],
                           capture_output=True, text=True, errors='replace', timeout=30,
                           creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    match = re.search(r'Duration: (\d+):(\d+):(\d+(?:\.\d+)?)', probe.stderr)
    if not match:
        raise RuntimeError(f'Cannot determine video duration; captured parts preserved: {video.parent}')
    hours, minutes, seconds = map(float, match.groups())
    duration = hours * 3600 + minutes * 60 + seconds
    if not math.isfinite(duration) or duration <= 0:
        raise RuntimeError(f'Invalid video duration; captured parts preserved: {video.parent}')
    return duration


def ebml_uint(value):
    return value.to_bytes(max(1, (value.bit_length() + 7) // 8), 'big')


def ebml_size(length):
    width = next(width for width in range(1, 9) if length < (1 << (7 * width)) - 1)
    return ((1 << (7 * width)) | length).to_bytes(width, 'big')


def ebml(tag, value):
    if isinstance(value, int):
        value = ebml_uint(value)
    return ebml_uint(tag) + ebml_size(len(value)) + value


class TimestampedVideo:
    """Uncompressed BGRA in a Matroska pipe, timestamped at capture."""
    TIME_UNIT_NS = 100_000

    def __init__(self, pipe, width, height, fps):
        self.pipe = pipe
        self.cluster = None
        header = ebml(0x1A45DFA3, ebml(0x4286, 1) + ebml(0x42F7, 1) + ebml(0x42F2, 4) +
                      ebml(0x42F3, 8) + ebml(0x4282, b'matroska') + ebml(0x4287, 4) + ebml(0x4285, 2))
        segment = bytes.fromhex('18538067 01ffffffffffffff')  # Segment with unknown size.
        info = ebml(0x1549A966, ebml(0x2AD7B1, self.TIME_UNIT_NS) +
                    ebml(0x4D80, b'Contracts VR') + ebml(0x5741, b'Contracts VR'))
        format_ = ebml(0xE0, ebml(0xB0, width) + ebml(0xBA, height) + ebml(0x2EB524, b'BGRA'))
        track = ebml(0xAE, ebml(0xD7, 1) + ebml(0x73C5, 1) + ebml(0x83, 1) +
                     ebml(0x86, b'V_UNCOMPRESSED') + ebml(0x23E383, round(1_000_000_000 / fps)) + format_)
        pipe.write(header + segment + info + ebml(0x1654AE6B, track))

    def write(self, timestamp_ns, pixels):
        tick = round(timestamp_ns / self.TIME_UNIT_NS)
        if self.cluster is None or tick - self.cluster >= 30_000:
            # Unknown-sized clusters can be closed by the next cluster without
            # copying pixel buffers. A block uses signed relative timecodes.
            self.pipe.write(bytes.fromhex('1f43b675 ff') + ebml(0xE7, tick))
            self.cluster = tick
        block = struct.pack('>BhB', 0x81, tick - self.cluster, 0x80)
        self.pipe.write(b'\xa3' + ebml_size(len(block) + len(pixels)) + block)
        self.pipe.write(pixels)


class VideoWriter(threading.Thread):
    """Keep encoding out of capture; drop queued old frames under backpressure."""
    def __init__(self, process, width, height, fps, first):
        super().__init__(daemon=True)
        self.process, self.width, self.height, self.fps = process, width, height, fps
        self.first = first
        self.ready = threading.Condition()
        self.pending = deque(maxlen=3)
        self.ending = False
        self.frames = self.dropped = 0
        self.error = None

    def submit(self, pts, pixels):
        with self.ready:
            if self.error:
                raise self.error
            if len(self.pending) == self.pending.maxlen:
                self.dropped += 1
            self.pending.append((pts, pixels))
            self.ready.notify()

    def run(self):
        try:
            with self.process.stdin as pipe:
                stream = TimestampedVideo(pipe, self.width, self.height, self.fps)
                stream.write(0, self.first)
                self.first = None
                self.frames = 1
                while True:
                    with self.ready:
                        self.ready.wait_for(lambda: self.pending or self.ending)
                        if not self.pending:
                            return
                        pts, pixels = self.pending.popleft()
                    stream.write(pts, pixels)
                    self.frames += 1
        except Exception as error:
            self.error = error

    def finish(self):
        with self.ready:
            self.ending = True
            self.ready.notify()
        self.join(timeout=15)
        if self.is_alive():
            self.process.kill()
            self.join(timeout=5)
            raise RuntimeError('Video encoder stopped reading input')


def record_clip(ffmpeg, output, frame, fps, seconds, read_frame, stop_requested,
                normalizer=None, audio_device='', no_audio=False, audio_factory=SystemAudio,
                encoder='software', capture_finished=None, cue=None, video_size=RECORDING_SIZE):
    """Always finish captured frames, including after a device/pipe failure."""
    output = Path(output).resolve()
    if output.exists():
        raise RuntimeError(f'Output already exists: {output}. Choose another filename.')
    output.parent.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=output.stem + '-parts-', dir=output.parent))
    video, completed = work / 'video.mp4', work / 'completed.mp4'
    # Millisecond MKV timestamps quantize 1/60-second intervals. Use an integral
    # number of MP4 ticks per frame in both the recoverable capture and its remux.
    timescale = str(fps * 1000)
    audio = process = None
    frames, warnings = 0, []
    published = interrupted = False
    width, height = normalizer.output if normalizer else frame[:2]
    output_width, output_height = video_size
    scale = 'setsar=1' if (width, height) == video_size else (
        f'scale={output_width}:{output_height}:force_original_aspect_ratio=decrease,'
        f'pad={output_width}:{output_height}:(ow-iw)/2:(oh-ih)/2,setsar=1')
    log_path = output.with_suffix('.ffmpeg.log')
    with log_path.open('wb') as log:
        try:
            if not no_audio:
                audio = audio_factory(work / 'audio.wav', audio_device)
                audio.start()
                if not audio.ready.wait(timeout=10) or audio.error:
                    raise RuntimeError(f'Cannot start system audio: {audio.error or "timeout"}. Try -ListAudioDevices or select -AudioDevice.')
            pixels = normalizer.transform(frame) if normalizer else frame.pixels
            process = subprocess.Popen([
                ffmpeg, '-hide_banner', '-loglevel', 'warning', '-n',
                # Frame times come from capture. The fps filter holds the last
                # image through loading or a genuine gap in available frames.
                '-f', 'matroska', '-probesize', '32', '-analyzeduration', '0', '-i', 'pipe:0', '-an',
                '-vf', f'fps={fps},{scale}',
                *encoder_args(encoder, video_size), '-pix_fmt', 'yuv420p',
                '-movflags', '+frag_keyframe+empty_moov',
                '-video_track_timescale', timescale, str(video)
            ], stdin=subprocess.PIPE, stderr=log, creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            if cue:
                cue(True)
            print(f'Recording -> {output}\nVideo: {output_width}x{output_height}, {fps} FPS, {encoder}. '
                  f'Audio: {audio.device_name if audio else "disabled"}', flush=True)
            started = time.monotonic()
            start_ns = time.perf_counter_ns()
            last_pts = 0
            captured = 1
            writer = VideoWriter(process, width, height, fps, pixels)
            writer.start()
            failure = None
            try:
                while not stop_requested():
                    if writer.error:
                        raise writer.error
                    if seconds and (time.perf_counter_ns() - start_ns) / 1e9 >= seconds:
                        break
                    if audio and audio.error:
                        raise RuntimeError(f'Audio capture stopped: {audio.error}')
                    current = read_frame()
                    if current is None or current is frame:
                        time.sleep(.002)
                        continue
                    if not normalizer and current[:2] != (width, height):
                        warnings.append('Raw eye resolution changed; saved the clip up to that point. Use natural view for continuous recording.')
                        break
                    pts = time.perf_counter_ns() - start_ns
                    frame = current
                    pixels = normalizer.transform(frame) if normalizer else frame.pixels
                    writer.submit(pts, pixels)
                    last_pts = pts
                    captured += 1
            except KeyboardInterrupt:
                interrupted = True
            except Exception as error:
                failure = error
            finally:
                elapsed = time.perf_counter_ns() - start_ns
                if capture_finished:
                    capture_finished()
                if audio:
                    audio.stop_event.set()
                # A shutdown during loading still keeps the captured time.
                try:
                    if elapsed - last_pts > 1e9 / fps and not writer.error:
                        writer.submit(elapsed, pixels)
                except (OSError, RuntimeError) as error:
                    failure = failure or error
                try:
                    writer.finish()
                except (OSError, RuntimeError) as error:
                    failure = failure or error
                frames = writer.frames
                failure = failure or writer.error
                try:
                    process.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                    failure = failure or RuntimeError('Video encoder did not finish in time')
                log.write((f'Recorder: {captured} distinct input samples, {frames} frames sent, '
                           f'{writer.dropped} dropped by encoder handoff in {elapsed / 1e9:.2f} seconds.\n').encode())
            if not frames:
                raise RuntimeError(f'No video frames were encoded. See {log_path}') from failure
            if failure or process.returncode:
                warnings.append(f'Recording interrupted: {failure or "video encoder error"}. Preserved the playable part.')
            if audio:
                try:
                    audio.finish()
                except RuntimeError as error:
                    warnings.append(str(error))
                if audio.is_alive():
                    raise RuntimeError(f'Audio device did not release its file; captured parts preserved: {work}')
            if cue:
                cue(False)
            duration = recorded_duration(ffmpeg, video)
            command = [ffmpeg, '-nostdin', '-hide_banner', '-loglevel', 'warning', '-n', '-i', str(video)]
            have_audio = False
            if audio and audio.path.exists():
                try:
                    with wave.open(str(audio.path), 'rb') as wav:
                        have_audio = wav.getnframes() > 0
                except (wave.Error, EOFError, OSError) as error:
                    warnings.append(f'Cannot read captured audio: {error}')
            if have_audio:
                command += ['-ss', str(max(0, started - audio.started)), '-i', str(audio.path),
                            '-map', '0:v:0', '-map', '1:a:0', '-c:a', 'aac', '-b:a', '192k',
                            # An explicit end avoids unbounded apad/shortest muxing.
                            '-af', 'apad', '-t', str(duration)]
            else:
                command += ['-map', '0:v:0', '-an']
                if audio:
                    warnings.append('Audio device supplied no samples; saved video without audio.')
            command += ['-c:v', 'copy', '-movflags', '+faststart', '-video_track_timescale', timescale, str(completed)]
            print('Saving gameplay MP4... Keep this window open until Saved: appears.', flush=True)
            try:
                result = subprocess.run(command, stderr=log, timeout=max(120, duration * 2),
                                        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            except subprocess.TimeoutExpired as error:
                raise RuntimeError(f'MP4 finalization timed out; captured parts preserved: {work}. See {log_path}') from error
            if result.returncode:
                raise RuntimeError(f'Cannot finish gameplay MP4. See {log_path}; captured parts preserved: {work}')
            # Windows rename is atomic and refuses an existing destination.
            os.rename(completed, output)
            published = True
        finally:
            if audio:
                audio.stop_event.set()
                audio.join(timeout=5)
            if process and process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
            # Remove only our known temporary files, after success or if nothing
            # was ever captured. Never remove recoverable data after an error.
            if published or not frames:
                for part in (video, completed, work / 'audio.wav'):
                    if part.exists() and not (audio and audio.is_alive()):
                        part.unlink()
                if not any(work.iterdir()):
                    work.rmdir()
    for warning in warnings:
        print(f'Warning: {warning}', flush=True)
    print(f'Saved: {output}', flush=True)
    if interrupted:
        raise KeyboardInterrupt
    return frames, warnings


def capture_clip(args, kernel, ffmpeg, encoder, stop_requested, video_size):
    handle = address = None
    normalizer = compositor = None
    try:
        eye = 0 if args.eye == 'left' else 1
        print('Waiting for Contracts VR frames.', flush=True)
        while True:
            if stop_requested():
                print('Recording cancelled before the first frame.', flush=True)
                return False
            if not handle:
                handle = kernel.OpenFileMappingW(4, False, f'Local\\ContractsVR-{args.pid}')
                if handle:
                    address = kernel.MapViewOfFile(handle, 4, 0, 0, MAP_SIZE)
                    if not address:
                        raise RuntimeError('Unsupported Contracts VR frame mapping size.')
            if address:
                magic, version, size, pid = struct.unpack('<4I', C.string_at(address, 16))
                if magic and (magic, version, size, pid) != (MAGIC, VERSION, MAP_SIZE, args.pid):
                    raise RuntimeError('Unsupported Contracts VR IPC layout; check src/shared/ipc/vr_ipc.hpp.')
                if magic:
                    break
            time.sleep(.03)
        # Both views keep one encoder size across mission/menu resolution changes.
        normalizer = NaturalView(args.horizontal_fov, output=video_size, projection=args.view == 'natural')
        if not args.game_only:
            compositor = CompositorFrames(kernel, args.pid, eye, args.fps, video_size)
            print('Enabling complete VR composition, including custom HUD/actions...', flush=True)

        seen = {}

        def read_frame():
            return read_recording_frame(address, eye, kernel, compositor, seen)

        deadline = time.monotonic() + 10
        frame = read_frame()
        while frame is None:
            if stop_requested():
                return False
            if compositor and time.monotonic() >= deadline:
                raise RuntimeError('No complete VR frame from the host. Start Contracts with the current launcher '
                                   'and see ContractsVRHost.log if it persists.')
            time.sleep(.03)
            frame = read_frame()
        script_folder = Path(__file__).resolve().parent
        recording_folder = script_folder.parent if script_folder.name == 'scripts' else script_folder
        audio_device = args.audio_device
        if not args.no_audio or args.hotkeys:
            audio_device = launcher_audio_device(args.pid, audio_device, recording_folder, kernel)
        if stop_requested():
            return False
        frame = read_frame() or frame
        suffix = '-4k' if video_size == RECORDING_4K else ''
        output = args.output or recording_folder / 'recordings' / (
            datetime.now().strftime('Contracts-%Y%m%d-%H%M%S-%f-') + f'{args.pid}-{args.eye}-{args.view}{suffix}.mp4')
        record_clip(ffmpeg, output, frame, args.fps, args.seconds, read_frame, stop_requested,
                    normalizer, audio_device, args.no_audio, encoder=encoder,
                    capture_finished=compositor.stop if compositor else None, video_size=video_size,
                    cue=(lambda starting: recording_cue(starting, audio_device)) if args.hotkeys else None)
        return True
    finally:
        if compositor:
            compositor.close()
        if normalizer:
            normalizer.close()
        if address:
            kernel.UnmapViewOfFile(address)
        if handle:
            kernel.CloseHandle(handle)


def console_stop():
    return bool(msvcrt.kbhit() and msvcrt.getwch() in ('\r', 'q', 'Q'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int)
    parser.add_argument('--eye', choices=('left', 'right'), default='left')
    parser.add_argument('--fps', type=int, choices=range(1, 61), default=60)
    parser.add_argument('--resolution', choices=RECORDING_RESOLUTIONS, default='1080p')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--view', choices=('natural', 'raw'), default='natural')
    parser.add_argument('--horizontal-fov', type=float, default=90)
    parser.add_argument('--seconds', type=float, default=0)
    parser.add_argument('--audio-device', default='')
    parser.add_argument('--list-audio-devices', action='store_true')
    parser.add_argument('--no-audio', action='store_true')
    parser.add_argument('--encoder', choices=('auto', 'software', 'nvenc'), default='auto')
    parser.add_argument('--game-only', action='store_true', help='Diagnostic native-image capture without VR HUD')
    parser.add_argument('--hotkeys', action='store_true', help='Shift+F8 starts 4K, Shift+F10 starts 1080p, Shift+F11 saves')
    args = parser.parse_args()
    if not 50 <= args.horizontal_fov <= 120:
        parser.error('--horizontal-fov must be between 50 and 120 degrees')
    if not math.isfinite(args.seconds) or args.seconds < 0:
        parser.error('--seconds must be zero or a positive duration')
    if args.list_audio_devices:
        import soundcard as sc
        for device in sc.all_speakers():
            print(device.name)
        return
    if not args.pid:
        parser.error('--pid is required for recording')
    ffmpeg = find_ffmpeg(software=args.encoder == 'software')
    if not ffmpeg:
        raise RuntimeError('Install FFmpeg and add it to PATH.')
    kernel = C.WinDLL('kernel32', use_last_error=True)
    kernel.OpenFileMappingW.argtypes = [C.c_uint32, C.c_int, C.c_wchar_p]
    kernel.OpenFileMappingW.restype = C.c_void_p
    kernel.MapViewOfFile.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_size_t]
    kernel.MapViewOfFile.restype = C.c_void_p
    kernel.UnmapViewOfFile.argtypes = [C.c_void_p]
    kernel.CloseHandle.argtypes = [C.c_void_p]
    kernel.OpenProcess.argtypes = [C.c_uint32, C.c_int, C.c_uint32]
    kernel.OpenProcess.restype = C.c_void_p
    kernel.WaitForSingleObject.argtypes = [C.c_void_p, C.c_uint32]
    kernel.WaitForSingleObject.restype = C.c_uint32
    game = kernel.OpenProcess(0x00100000, False, args.pid)  # SYNCHRONIZE only
    if not game:
        raise C.WinError(C.get_last_error())
    hotkeys = None
    try:
        encoders = {}

        def start_recording(stop_requested, size):
            if size not in encoders:
                encoder = select_encoder(ffmpeg, args.encoder, size, args.fps)
                executable = find_ffmpeg(software=True) if encoder == 'software' else ffmpeg
                if not executable:
                    raise RuntimeError('Software capture needs a full FFmpeg installation with libx264 in PATH.')
                encoders[size] = executable, encoder
            return capture_clip(args, kernel, *encoders[size], stop_requested, size)

        def game_exited():
            # IPC shutdown stops headset output. Menus, loads and an F9 host restart are recoverable.
            result = kernel.WaitForSingleObject(game, 0)
            if result == 0xffffffff:
                raise C.WinError(C.get_last_error())
            return result == 0

        if not args.hotkeys:
            print('Enter / Q / Ctrl+C stops recording.', flush=True)
            start_recording(lambda: game_exited() or console_stop(), RECORDING_RESOLUTIONS[args.resolution])
            return

        hotkeys = RecordingHotkeys()

        def stop_requested():
            return game_exited() or console_stop() or RecordingHotkeys.STOP in hotkeys.poll()

        print('Recorder ready. Shift+F8 starts 4K, Shift+F10 starts 1080p, Shift+F11 saves. '
              'Q or Ctrl+C closes the idle recorder.', flush=True)
        while not game_exited() and not console_stop():
            actions = hotkeys.poll()
            if actions and actions[-1] in (RecordingHotkeys.START, RecordingHotkeys.START_4K):
                size = RECORDING_4K if actions[-1] == RecordingHotkeys.START_4K else RECORDING_SIZE
                saved = start_recording(stop_requested, size)
                if saved and args.output:
                    return
                hotkeys.poll()  # Ignore commands queued during finalization.
                if not game_exited():
                    print('Recorder ready. Press Shift+F8 for 4K or Shift+F10 for 1080p.', flush=True)
            time.sleep(.02)
    finally:
        if hotkeys:
            hotkeys.close()
        kernel.CloseHandle(game)


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        print('Recorder closed.')
        raise SystemExit(0)
    except (OSError, RuntimeError) as error:
        print(f'Recording failed: {error}')
        raise SystemExit(1)
