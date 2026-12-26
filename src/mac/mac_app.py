#!/usr/bin/env python3
"""Put the Mac application together from what wasm_build.py made.

    python3 tools/wasm_build.py --target macos-arm64
    python3 tools/wasm_build.py --target macos-x86_64 --native-only
    python3 src/mac/mac_app.py            -> build/Re:coded.app and Recoded-mac.zip

One application for both processors when both were built. It holds no game
data: the player's own ROM is asked for when it starts. The bundle is not
signed: macOS asks once, in System Settings > Privacy & Security > Open Anyway.

Its icon: ../tools/app_common.py.
"""
import plistlib
import shutil
import struct
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from app_common import OUT, pictures, version  # noqa: E402

# macOS takes no ":" in a file's name; this is the letter that looks like it.
APP = OUT / "Re\uA789coded.app"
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


def main():
    parts = [(cpu, (OUT / "native" / target / "Recoded").read_bytes()) for target, cpu in CPUS.items()
             if (OUT / "native" / target / "Recoded").exists()]
    if not parts:
        raise SystemExit("build the program first: wasm_build.py --target macos-arm64")
    shutil.rmtree(APP, ignore_errors=True)
    (APP / "Contents/MacOS").mkdir(parents=True)
    (APP / "Contents/Resources").mkdir()
    program = APP / "Contents/MacOS/Recoded"
    program.write_bytes(universal(parts))
    program.chmod(0o755)
    (APP / "Contents/Resources/Recoded.icns").write_bytes(icon())
    why = "The game is read from your own ROM file."
    (APP / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleExecutable": "Recoded", "CFBundleIdentifier": "port.khrecoded.native", "CFBundleName": "Re:coded",
        "CFBundleDisplayName": APP.stem, "CFBundlePackageType": "APPL", "CFBundleIconFile": "Recoded",
        "CFBundleInfoDictionaryVersion": "6.0", "CFBundleShortVersionString": version(), "CFBundleVersion": version().split(".")[1],
        "CFBundleDevelopmentRegion": "en", "CFBundleLocalizations": ["en", "fr"], "CFBundleAllowMixedLocalizations": True,
        "LSMinimumSystemVersion": "11.0", "LSApplicationCategoryType": "public.app-category.games",
        "NSPrincipalClass": "NSApplication", "NSHighResolutionCapable": True, "GCSupportsControllerUserInteraction": True,
        "NSDesktopFolderUsageDescription": why, "NSDocumentsFolderUsageDescription": why,
        "NSDownloadsFolderUsageDescription": why, "NSRemovableVolumesUsageDescription": why,
        "CFBundleDocumentTypes": [{"CFBundleTypeName": "Nintendo DS ROM", "CFBundleTypeExtensions": ["nds"],
                                   "CFBundleTypeRole": "Viewer", "LSHandlerRank": "Alternate"}]}))
    (APP / "Contents/PkgInfo").write_text("APPL????")
    packed = OUT / "Recoded-mac.zip"
    with zipfile.ZipFile(packed, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(APP.rglob("*")):
            if p.is_file():
                entry = zipfile.ZipInfo(str(p.relative_to(OUT)), (2026, 1, 1, 0, 0, 0))
                entry.create_system = 3  # Unix: keeps the program's permissions
                entry.external_attr = (0o100000 | p.stat().st_mode & 0o777) << 16
                entry.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(entry, p.read_bytes())
    print("%s, %s (%.1f MB), %d processor(s)" % (APP, packed, packed.stat().st_size / 1e6, len(parts)))


if __name__ == "__main__":
    main()
