#!/usr/bin/env python3
"""Put the Windows application together. CMakeLists.txt calls this, twice:

    windows_app.py --resources FILE.res --zig ZIG    before the link: icon, version, controllers
    windows_app.py                                   after it: build/Recoded-windows.zip

One program, for Windows 10 or 11 on x86-64 processors. It holds no game data:
the player's own ROM is asked for when it starts. It is not signed: Windows
asks once, under "More info" > "Run anyway".

Its icon: ../tools/app_common.py.
"""
import argparse
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
from app_common import OUT, licences, pictures, version  # noqa: E402

README = """Re:coded

FRANÇAIS
1. Extrais ce dossier où tu veux, puis lance Recoded.exe.
2. Windows peut afficher « Windows a protégé votre ordinateur », parce que le
   programme n'est pas signé : clique sur « Informations complémentaires », puis
   sur « Exécuter quand même ».
3. Le lanceur s'ouvre. La première fois, clique sur « Choisir la ROM… » et donne
   ta propre copie du jeu : la version européenne de Kingdom Hearts Re:coded
   (code BK9P), en fichier .nds. Elle n'est pas fournie ici.
4. Règle ce que tu veux dans les onglets, puis clique sur « Jouer ».
   Pour continuer une partie d'une cartouche ou d'un émulateur : « Importer… ».

Touches (par leur place, sur un clavier français) : A = X, B = W, X = S,
Y = Q, L = A, R = Z, START = Entrée, SELECT = Tabulation, croix = flèches.
Stylet : le clic gauche, sur l'écran du bas. Tout se change dans l'onglet
Commandes, où se choisit aussi la manette. Plein écran : F11.
Pendant le jeu, Fichier > Réglages rouvre les mêmes onglets, et Fichier >
Retour au lanceur arrête la partie (sauvegarde d'abord dans le jeu).

Les nouvelles versions s'installent toutes seules, à l'ouverture du lanceur. Pour
l'éviter, décoche « Mises à jour automatiques » dans l'onglet Présentation.

Sauvegarde et réglages : Fichier > Dossier de la sauvegarde.
En cas de problème : Aide > Diagnostic, et le fichier Recoded.log de ce dossier.

ENGLISH
1. Extract this folder anywhere, then start Recoded.exe.
2. Windows may say "Windows protected your PC", because the program is not
   signed: click "More info", then "Run anyway".
3. The launcher opens. The first time, click "Choose the ROM…" and give your own
   copy of the game: the European version of Kingdom Hearts Re:coded (code BK9P),
   as a .nds file. It is not provided here.
4. Set what you like in the tabs, then click "Play".
   To go on with a save from a cartridge or an emulator: "Import…".

Keys (by their place, on a US keyboard): A = X, B = Z, X = S, Y = A, L = Q,
R = W, START = Return, SELECT = Tab, cross = arrows. Stylus: the left button,
on the lower screen. All of it can be changed in the Controls tab, where a
controller is also chosen. Full screen: F11.
During the game, File > Settings opens the same tabs again, and File > Back to
the Launcher stops the game (save in the game first).

New versions install themselves when the launcher opens. To prevent it, untick
"Automatic Updates" in the View tab.

Save and settings: File > Folder of the Save.
If something is wrong: Help > Diagnosis, and the file Recoded.log there.

The list of controllers comes, altered, from SDL_GameControllerDB:
"""


def ico(png):
    sizes = [(n, png(n)) for n in (16, 20, 24, 32, 40, 48, 64, 128, 256)]
    head, at = struct.pack("<HHH", 0, 1, len(sizes)), 6 + 16 * len(sizes)
    for n, data in sizes:
        head += struct.pack("<BBBBHHII", n & 255, n & 255, 0, 0, 1, 32, len(data), at)
        at += len(data)
    return head + b"".join(data for _, data in sizes)


def resources(zig, made):
    """recoded.rc compiled, for the linker."""
    folder = made.parent / "resources"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "recoded.ico").write_bytes(ico(pictures()))
    for name in ("pads.txt", "recoded.manifest"):
        (folder / name).write_bytes((HERE / name).read_bytes())
    text = (HERE / "recoded.rc").read_text(encoding="utf-8")
    text = text.replace("KH_NUMBERS", ",".join((version().split(".") + ["0"] * 4)[:4])).replace("KH_VERSION", '"%s"' % version())
    (folder / "recoded.rc").write_text(text)
    r = subprocess.run([zig, "rc", "/:no-preprocess", "/fo", str(made), str(folder / "recoded.rc")], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stderr[-3000:])
    return made


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--resources", type=Path)
    ap.add_argument("--zig")
    args = ap.parse_args()
    if args.resources:
        resources(args.zig, args.resources)
        return
    program = OUT / "native/windows-x86_64/Recoded.exe"
    if not program.exists():
        raise SystemExit("build it first: cmake --build build --target windows")
    notice = "".join(line[2:] if line.startswith("# ") else "\n" for line in (HERE / "pads.txt").read_text(encoding="utf-8").splitlines(True)
                     if line.startswith("#"))
    packed = OUT / "Recoded-windows.zip"
    with zipfile.ZipFile(packed, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in (("Recoded.exe", program.read_bytes()),
                           ("Lisez-moi - Read me.txt", b"\xef\xbb\xbf" + (README + notice).replace("\n", "\r\n").encode()),
                           *(("Licences/" + name, text.replace("\n", "\r\n").encode()) for name, text in licences())):
            entry = zipfile.ZipInfo("Recoded/" + name, (2026, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(entry, data)
    print("%s, version %s (%.1f MB)" % (packed, version(), packed.stat().st_size / 1e6))


if __name__ == "__main__":
    main()
