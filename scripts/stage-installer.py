"""Allowlist an installer payload from a verified Contracts runtime package.

No game is launched and no source package is modified. Release defaults come
from versioned repository files, never from the builder's live settings.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath, PureWindowsPath
import re

RUNTIME_FILES = (
    "ContractsVR.exe", "ContractsVR.dll", "ContractsOpenXRHost.exe",
    "openxr_loader.dll", "OPENXR-LICENSE", "JSONCPP-LICENSE",
    "ContractsVRAudio.dll", "LaunchVR.exe",
    "tools-read/contracts-renderer-trial.ps1", "tools-read/contracts-renderer-trial.psm1",
    "Record-VR.ps1", "scripts/record-vr.py",
    "scripts/collect-contracts-diagnostics.ps1",
)
DXVK_FILES = ("renderer-dxvk-x86/d3d8.dll", "renderer-dxvk-x86/d3d9.dll",
              "renderer-dxvk-x86/dxvk.conf", "renderer-dxvk-x86/LICENSE",
              "renderer-dxvk-x86/provenance.json")
DOCUMENTS = ("README.md", "CONTROLS.md", "INSTALLATION.md", "TROUBLESHOOTING.md", "RELEASE-NOTES.md", "THIRD-PARTY-NOTICES.md")
ON12_MANAGERS = ("tools-read/contracts-on12-renderer.ps1", "Restore-Contracts-On12.cmd")
ON12_FILES = ("renderer-on12-x86/d3d8.dll", "renderer-on12-x86/CheckOn12.exe",
              "renderer-on12-x86/LICENSE-d3d8to9.md", "renderer-on12-x86/upstream.json",
              "renderer-on12-x86/provenance.json")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def safe_name(value):
    if not isinstance(value, str) or not value or "\x00" in value:
        raise ValueError("Invalid manifest file name")
    value = value.replace("\\", "/")
    if PureWindowsPath(value).drive or value.startswith("/") or ":" in value or any(part in ("", ".", "..") for part in value.split("/")):
        raise ValueError("Unsafe manifest file name")
    return str(PurePosixPath(value))


def read(path, boundary):
    if not path.resolve().is_relative_to(boundary.resolve()) or not path.is_file():
        raise ValueError("Missing input or input outside its directory: " + path.name)
    data = path.read_bytes()
    if not data:
        raise ValueError("Empty required input: " + path.name)
    return data


def manifest(package, version):
    data = json.loads(read(package / "build-manifest.json", package).decode("utf-8-sig"))
    if not re.fullmatch(r"[0-9a-fA-F]{40}", data.get("sourceCommit", "")):
        raise ValueError("Package has no source commit")
    if not re.fullmatch(r"\d+\.\d+\.\d+\.\d+", version) or any(int(part) > 65535 for part in version.split(".")):
        raise ValueError("Version must have four numeric components from 0 to 65535")
    if data.get("installerVersion", version) != version:
        raise ValueError("Installer version does not match runtime manifest")
    records = {}
    for record in data.get("files", []):
        name = safe_name(record.get("file"))
        key = name.casefold()
        if key in records:
            raise ValueError("Duplicate manifest file: " + name)
        if not re.fullmatch(r"[a-fA-F0-9]{64}", record.get("sha256", "")):
            raise ValueError("Invalid source hash: " + name)
        records[key] = record
    return data, records


def stage(root, package, guard, output, version, docs=None):
    root, package, guard = map(lambda p: Path(p).resolve(), (root, package, guard))
    output = Path(output).absolute()
    docs = Path(docs).resolve() if docs else root
    if output.exists() or output.is_symlink():
        raise ValueError("Choose a new staging output directory")
    protected = (package, root / "installer")
    if docs != root:
        protected += (docs,)
    for source in protected:
        if output.resolve().is_relative_to(source):
            raise ValueError("Staging output must be outside source directories")
    source, records = manifest(package, version)
    runtime_files = list(RUNTIME_FILES)
    if "contractsvrhost.exe" in records:
        runtime_files.append("ContractsVRHost.exe")
    has_dxvk = any(name.casefold() in records for name in DXVK_FILES)
    if has_dxvk:
        runtime_files.extend(DXVK_FILES)
    has_on12 = any(name.casefold() in records for name in ON12_FILES)
    if has_on12 or any(name.casefold() in records for name in ON12_MANAGERS):
        runtime_files.extend(ON12_MANAGERS)
    if has_on12:
        runtime_files.extend(ON12_FILES)
    payload = {}
    origins = {}
    for name in runtime_files:
        record = records.get(name.casefold())
        data = read(package / name, package)
        if record is None or sha(data) != record["sha256"].lower():
            raise ValueError("Runtime file is unverified or changed: " + name)
        payload[name] = data
        origins[name] = "runtime"
    # Check the paired renderer against its own pinned upstream provenance.
    if has_dxvk:
        renderer = json.loads(payload["renderer-dxvk-x86/provenance.json"].decode("utf-8-sig"))
        for name in ("d3d8.dll", "d3d9.dll", "dxvk.conf", "LICENSE"):
            if sha(payload["renderer-dxvk-x86/" + name]) != renderer["files"][name]:
                raise ValueError("Renderer provenance mismatch: " + name)
    if has_on12:
        on12 = json.loads(payload["renderer-on12-x86/provenance.json"].decode("utf-8-sig"))
        expected = [{"file": "d3d8.dll", "sha256": sha(payload["renderer-on12-x86/d3d8.dll"])}]
        if on12.get("backend") != "d3d8to9-microsoft-d3d9on12" or on12.get("files") != expected:
            raise ValueError("On12 renderer provenance mismatch")
    payload["ContractsVRSetupGuard.exe"] = read(guard, guard.parent)
    origins["ContractsVRSetupGuard.exe"] = "installer-guard"
    payload["ContractsVRSetupCleanup.ps1"] = read(root / "installer/cleanup-previous-install.ps1", root)
    origins["ContractsVRSetupCleanup.ps1"] = "installer-helper"
    for name in ("vr.ini", "mod.ini"):
        payload[name] = read(root / name, root)
        origins[name] = "release-default"
    payload["launcher.ini"] = b"[Launcher]\r\nGameExe=\r\nConnection=Auto\r\nAudioDevice=auto\r\nRenderer=original\r\nWidth=0\r\nHeight=0\r\n"
    if has_on12:
        payload["launcher.ini"] = payload["launcher.ini"].replace(b"Renderer=original", b"Renderer=on12")
        payload["launcher.ini"] += b"ExperimentalOn12=1\r\nExperimentalOpenGL=0\r\n"
    origins["launcher.ini"] = "release-default"
    for name, args in (("Play-Contracts-VR.cmd", ""), ("Settings-Contracts-VR.cmd", " --settings")):
        payload[name] = ('@echo off\r\nstart "" "%~dp0ContractsVR.exe"' + args + '\r\n').encode("ascii")
        origins[name] = "release-default"
    payload["Record-Contracts-VR.cmd"] = read(root / "Record-Contracts-VR.cmd", root)
    origins["Record-Contracts-VR.cmd"] = "release-default"
    payload["Collect-Contracts-Diagnostics.cmd"] = b'@echo off\r\npowershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\\collect-contracts-diagnostics.ps1" %*\r\npause\r\n'
    origins["Collect-Contracts-Diagnostics.cmd"] = "release-default"
    payload["Restore-Contracts-WineD3D.cmd"] = b'@echo off\r\npowershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools-read\\contracts-renderer-trial.ps1" -Action Restore -BundleDirectory "%~dp0renderer-dxvk-x86" %*\r\npause\r\n'
    origins["Restore-Contracts-WineD3D.cmd"] = "release-default"
    for name in DOCUMENTS:
        payload[name] = read(docs / name, docs)
        origins[name] = "documentation"
    # Notices are required for all distributed third-party binary components.
    payload["LICENSE"] = read(root / "LICENSE", root)
    origins["LICENSE"] = "documentation"
    license_inputs = {"MinHook-LICENSE.txt": root / "vendor/minhook/LICENSE.txt",
                      "OpenVR-LICENSE.txt": root / "vendor/OPENVR-LICENSE"}
    for name, path in license_inputs.items():
        payload["licenses/" + name] = read(path, root)
        origins["licenses/" + name] = "documentation"
    license_dir = docs / "licenses"
    if license_dir.exists():
        for path in license_dir.rglob("*"):
            if path.is_file():
                name = "licenses/" + safe_name(path.relative_to(license_dir).as_posix())
                data = read(path, docs)
                for existing in payload:
                    if existing.casefold() == name.casefold():
                        if existing != name:
                            raise ValueError("Duplicate case-insensitive payload path: " + name)
                        if payload[existing] != data:
                            raise ValueError("Conflicting required license: " + name)
                payload[name] = data
                origins[name] = "documentation"
    result = {"schemaVersion": 1, "product": "Contracts VR", "version": version,
              "sourceCommit": source["sourceCommit"].lower(), "sourceDirty": bool(source.get("sourceDirty", False)),
              "runtimeManifestSha256": sha((package / "build-manifest.json").read_bytes()),
              "files": [{"file": name, "sha256": sha(data), "size": len(data), "origin": origins[name]}
                        for name, data in sorted(payload.items())]}
    output.mkdir(parents=True)
    for name, data in payload.items():
        destination = output / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(data)
    (output / "payload-manifest.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("root", "package", "guard", "output", "version"):
        parser.add_argument("--" + key, required=True)
    parser.add_argument("--docs")
    arguments = vars(parser.parse_args())
    result = stage(**arguments)
    print(json.dumps({key: result[key] for key in ("version", "sourceCommit", "sourceDirty")}))
