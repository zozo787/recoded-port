#!/usr/bin/env python3
"""Put the Mac application together, once CMakeLists.txt has built its programs
and downloaded MoltenVK (--moltenvk, its folder), which is Vulkan on a Mac:
build/Re:coded.app, and build/Recoded-mac.dmg to install it from. Only macOS can
make a disk image: elsewhere it is build/Recoded-mac.zip.

One application for both processors when both were built. It holds no game
data: the player's own ROM is asked for when it starts. No certificate of Apple's
signs it: macOS asks once, in System Settings > Privacy & Security > Open Anyway.
Made on a Mac, it has a signature without a name, or macOS would call a downloaded
one damaged and not ask.

Its icon: ../tools/app_common.py.
"""
import argparse
import plistlib
import shutil
import struct
import subprocess
import sys
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from app_common import OUT, licences, pictures, version  # noqa: E402

# macOS takes no ":" in a file's name; this is the letter that looks like it.
APP = OUT / "Re\uA789coded.app"
VULKAN = "Contents/Frameworks/libMoltenVK.dylib"  # src/gpu_vulkan.c opens it there
CPUS = {"macos-x86_64": (0x01000007, 3, 14), "macos-arm64": (0x0100000C, 0, 14)}  # type, subtype, alignment


def universal(parts):
    """The programs in one file (the "fat" format: big-endian header, then each)."""
    if len(parts) == 1:
        return parts[0][1]
    head = struct.pack(">II", 0xCAFEBABE, len(parts))
    at, body = 0x4000, b""
    for (cpu, sub, align), data in parts:
        at = (at + (1 << align) - 1) & -(1 << align)
        head += struct.pack(">5I", cpu, sub, at, len(data), align)
        body += b"\0" * (at - 0x4000 - len(body)) + data
        at += len(data)
    return head.ljust(0x4000, b"\0") + body


def icns(pictures):
    items = b"".join(kind + struct.pack(">I", len(data) + 8) + data for kind, data in pictures)
    return b"icns" + struct.pack(">I", len(items) + 8) + items


def icon():
    png = pictures()
    return icns((kind, png(size)) for kind, size in ((b"ic11", 32), (b"ic12", 64), (b"ic07", 128), (b"ic08", 256),
                                                     (b"ic09", 512), (b"ic10", 1024)))


def seal():
    for command in (["codesign", "--force", "--sign", "-", str(APP / VULKAN)], ["codesign", "--force", "--sign", "-", str(APP)], ["codesign", "--verify", "--strict", str(APP)]):
        r = subprocess.run(command, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(r.stderr[-3000:])


def disk_image(packed):
    """The application beside a link to Applications, to drag it there."""
    folder = OUT / "dmg"
    shutil.rmtree(folder, ignore_errors=True)
    shutil.copytree(APP, folder / APP.name)
    (folder / "Applications").symlink_to("/Applications")
    for _ in range(5):  # macOS sometimes finds its own new disk "busy"
        r = subprocess.run(["hdiutil", "create", "-ov", "-format", "UDZO", "-volname", APP.stem, "-srcfolder", str(folder),
                            str(packed)], capture_output=True, text=True)
        if not r.returncode:
            break
        time.sleep(3)
    else:
        raise SystemExit(r.stderr[-3000:])
    shutil.rmtree(folder)


def archive(packed):
    with zipfile.ZipFile(packed, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(APP.rglob("*")):
            if p.is_file():
                entry = zipfile.ZipInfo(str(p.relative_to(OUT)), (2026, 1, 1, 0, 0, 0))
                entry.create_system = 3  # Unix: keeps the program's permissions
                entry.external_attr = (0o100755 if p.name == "Recoded" else 0o100644) << 16  # Windows does not keep them
                entry.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(entry, p.read_bytes())


def main():
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("--moltenvk", type=Path, required=True)
    moltenvk = options.parse_args().moltenvk
    parts = [(cpu, (OUT / "native" / target / "Recoded").read_bytes()) for target, cpu in CPUS.items()
             if (OUT / "native" / target / "Recoded").exists()]
    if not parts:
        raise SystemExit("build it first: cmake --build build --target mac")
    shutil.rmtree(APP, ignore_errors=True)
    (APP / "Contents/MacOS").mkdir(parents=True)
    (APP / "Contents/Resources").mkdir()
    program = APP / "Contents/MacOS/Recoded"
    program.write_bytes(universal(parts))
    program.chmod(0o755)
    (APP / "Contents/Resources/Recoded.icns").write_bytes(icon())
    (APP / "Contents/Frameworks").mkdir()
    (APP / VULKAN).write_bytes((moltenvk / "MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib").read_bytes())
    why = "The game is read from your own ROM file."
    (APP / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleExecutable": "Recoded", "CFBundleIdentifier": "port.khrecoded.native", "CFBundleName": "Re:coded",
        "CFBundleDisplayName": APP.stem, "CFBundlePackageType": "APPL", "CFBundleIconFile": "Recoded",
        "CFBundleInfoDictionaryVersion": "6.0", "CFBundleShortVersionString": version(), "CFBundleVersion": version().split(".")[1],
        "CFBundleDevelopmentRegion": "en", "CFBundleLocalizations": ["en", "fr", "de", "it", "es"], "CFBundleAllowMixedLocalizations": True,
        "LSMinimumSystemVersion": "11.0", "LSApplicationCategoryType": "public.app-category.games",
        "NSPrincipalClass": "NSApplication", "NSHighResolutionCapable": True, "GCSupportsControllerUserInteraction": True,
        "NSDesktopFolderUsageDescription": why, "NSDocumentsFolderUsageDescription": why,
        "NSDownloadsFolderUsageDescription": why, "NSRemovableVolumesUsageDescription": why,
        "CFBundleDocumentTypes": [{"CFBundleTypeName": "Nintendo DS ROM", "CFBundleTypeExtensions": ["nds"],
                                   "CFBundleTypeRole": "Viewer", "LSHandlerRank": "Alternate"}]}))
    (APP / "Contents/PkgInfo").write_text("APPL????")
    (APP / "Contents/Resources/Licences").mkdir()
    for name, text in licences():
        (APP / "Contents/Resources/Licences" / name).write_bytes(text.encode())
    (APP / "Contents/Resources/Licences/MoltenVK-Apache-2.0.txt").write_bytes((moltenvk / "LICENSE").read_bytes())
    if sys.platform == "darwin":
        seal()
    packed = OUT / ("Recoded-mac.dmg" if sys.platform == "darwin" else "Recoded-mac.zip")
    (disk_image if packed.suffix == ".dmg" else archive)(packed)
    print("%s, %s (%.1f MB), %d processor(s)" % (APP, packed, packed.stat().st_size / 1e6, len(parts)))


if __name__ == "__main__":
    main()
