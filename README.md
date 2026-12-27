# Hitman: Contracts VR

**[Download the Windows installer (0.1.0.17)](https://github.com/andreystashev/hitman-contracts-vr/releases/download/v0.1.0.17-review/ContractsVR-0.1.0.17-Setup.exe)** · [Release notes](RELEASE-NOTES.md) · [All releases](https://github.com/andreystashev/hitman-contracts-vr/releases)

An unofficial VR mod for **Hitman: Contracts (2004)** on Windows. It adds native stereo rendering, headset tracking, tracked hands and weapons, and controller input for the original campaign.

- Reworked physical reloading with detachable magazines, loose ammunition and manual weapon actions. With **Physical reload** disabled, **A** and **X** reload the right and left weapon.
- First-person VR for most supported scripted actions and conversations. Cinematics that use fixed game cameras play on a virtual screen.
- Native health and alert indicators, inventory, action list and aiming graphics adapted for VR.
- One- and two-handed weapon handling, shoulder holsters, item and body interaction, and per-hand pickup.
- Stereo rendering and frame transport improvements across Original, DXVK and D3D9On12, plus fixes to loading and interaction stability.
- Optional first-person Record at 1080p60 or 4K60 with headset audio.

Support development on Boosty with a **[one-time donation](https://boosty.to/andreystashev/donate)** (no subscription required) or a [monthly subscription](https://boosty.to/andreystashev).

## Install and play

1. Install the original game and connect your PC VR headset. The mod supports Steam 1.75 and a specific legacy 1.74 executable.
2. Run `ContractsVR-0.1.0.17-Setup.exe`, verify the detected game and choose a separate folder for the mod.
3. Open **Contracts VR Settings**, choose your headset connection and select **Save & play**.

The installer includes the OpenXR host and the optional DXVK and D3D9On12 renderers. Meta Quest Link can use Meta's OpenXR runtime. The launcher includes profiles for Virtual Desktop and SteamVR. Renderer and headset compatibility vary by system.

[Installation](INSTALLATION.md) · [Controller controls](CONTROLS.md) · [Troubleshooting and recording](TROUBLESHOOTING.md)

## Source and feedback

The Win32 launcher and its settings window live in `src/launcher/`. Build the mod, launcher and tests from this checkout. [Build from source](https://github.com/andreystashev/hitman-contracts-vr/blob/main/docs/BUILD.md)

Use [GitHub Issues](https://github.com/andreystashev/hitman-contracts-vr/issues) to report a problem. Include the mod version, mission, renderer, headset, and steps to reproduce it. The settings app can create a local support report under **Support**.

The original mod code is [MIT licensed](LICENSE). Bundled dependencies retain their own [licenses](THIRD-PARTY-NOTICES.md). You need your own copy of the game.
