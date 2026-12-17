# Build Hitman: Contracts VR

The Windows build uses Git, Windows PowerShell and the x86_64 UCRT distribution of [LLVM-MinGW 20261006](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261006). That toolchain provides both the x86 and x64 compilers. The OpenXR loader, native settings window and its launcher runtime are available in this repository. The build uses the checkout's Git revision in package manifests.

```powershell
git clone https://github.com/andreystashev/hitman-contracts-vr.git
cd hitman-contracts-vr
git switch --detach v0.1.0.17-review
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-vr.ps1 -ToolchainDirectory <llvm-mingw-directory>
```

You can put the compiler under `tools/llvm-mingw-*` or set `VR_TOOLCHAIN`. The build runs the baseline tests and writes a portable mod to `dist-vr-contracts-local/`. Run `ContractsVR.exe` from that folder. [Installation](../INSTALLATION.md)

## Optional components

- **DXVK.** Download the release asset `dxvk-3.1.1.tar.gz` and pass `-DxvkArchive`. The build checks the archive hash and packages the x86 D3D8/D3D9 wrappers. [DXVK 3.1.1](https://github.com/doitsujin/dxvk/releases/tag/v3.1.1)
- **D3D9On12.** Pass `-CheckOn12` to build the x86 renderer and test GPU sharing. The test PC needs D3D9On12 and the x86 D3DX9_43 runtime. Pair it with `-DxvkArchive` and `-SteamGameExe` to exercise switching between bundled renderers using game copies in the build cache.
- **Native Meta host.** Pass `-MetaSdkDirectory` with a separately obtained Meta PC SDK. Choose a fresh output directory when switching variants. The standard OpenXR host can use Meta Quest Link through OpenXR. [Meta PC SDK 1.10.0](https://developers.meta.com/vr/downloads/package/oculus-sdk-for-windows/1.10.0/)

## Installer

Install Python 3.10+ and Inno Setup. Run the installer build against a successful runtime build for the same version. The installer stages a fixed list of checked files and reads release defaults from the source checkout.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-installer.ps1 -PackageDirectory dist-vr-contracts-local -Toolchain <llvm-mingw-directory> -Compiler <path-to-ISCC.exe>
```

The `.exe` and its build report are written under `dist-installer/`. The optional `-Fixture` switch builds a separate installer for `tests/installer/test-installer-workflow.ps1`. The test needs a local Steam game executable as an input fixture and uses a separate app ID, game copy and installation directory.

## Tests and source layout

| Path | Contents |
| --- | --- |
| `src/launcher/` | Standalone Win32 settings, game discovery, launch, audio and renderer selection |
| `src/game/` | The x86 game module, first-person camera, character, interaction, weapons, HUD and frame capture |
| `src/host/` | The x64 OpenXR compositor, tracked input and recording mirror |
| `src/shared/` | Message layouts and frame transport between game and host |
| `tests/unit/`, `tests/integration/` | Native logic, adapter, renderer and process fixtures |
| `tests/tools/`, `tests/installer/` | Recorder, diagnostic and installer tests |
| `build/`, `installer/`, `scripts/` | Dependency discovery, installer source and portable runtime scripts |
| `tools/`, `tools-read/` | Performance analysis and renderer maintenance scripts |
| `vendor/`, `licenses/` | Third-party sources, provenance and license notices |

```powershell
$env:LLVM_MINGW_ROOT = '<llvm-mingw-directory>'
python -m unittest discover -s tests/tools -p 'test_*.py'
python -m unittest discover -s tests/installer -p 'test_*.py'
```

The recorder tests use FFmpeg on `PATH`. The x86 compiler in `LLVM_MINGW_ROOT` enables the producer fixtures that exercise the actual shared-memory layout. Many native tests run without a headset. Use `-CheckHeadset` separately to probe the active OpenXR runtime.

[MIT license](../LICENSE) · [Third-party notices](../THIRD-PARTY-NOTICES.md)
