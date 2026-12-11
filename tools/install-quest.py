#!/usr/bin/env python3
"""Put Batman Origins VR into a game folder without PowerShell.

Made for a standalone install on a headset (GameNative, or any Wine container): it copies the mod's own
files, leaves out NVIDIA's DLSS helper (a headset has no DLSS), writes the manifest the launcher checks,
and puts a Quest-tuned settings.ini in place when the mod's data folder has none.

  python tools/install-quest.py --game "<...>/SinglePlayer/Binaries/Win32" --package "<unpacked release>"
  python tools/install-quest.py ... --data "<prefix>/drive_c/users/<user>/AppData/Local/Batman_Origins"
  python tools/install-quest.py ... --dry-run

--package is either an unpacked release zip (files/OriginsVR next to the DLLs) or a development build
output (OriginsVR next to the DLLs). Nothing on disk in the game folder is edited by this script: the game
keeps its own exe, package files, shaders and settings.

Not done here, because the game's own menu is the safe place: set Fullscreen off, VSync off, Depth of field
off, Motion blur off and Anti-aliasing low once in the game's graphics options. The script prints this again
at the end. No file of the game is changed, so an uninstall is just deleting the files listed in the manifest
(originsvr_manifest.json) plus the OriginsVR folder.
"""
import argparse, hashlib, json, os, shutil, sys
from datetime import datetime, timezone

# The retail single-player exe this mod supports (RE_NOTES.md). A different build is refused unless --force.
KNOWN_EXE_SHA256 = '1c373ed6edd3f5d42b097fcb2fc592811671b6f7d54b764b043b01e47871e5c2'
PROXY_MARKER = b'[batman_origins-proxy]'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROFILE = os.path.join(ROOT, 'install', 'quest-profile.ini')
TOP = ('xinput1_3.dll', 'batman_origins.dll', 'bo_xr_config32.exe')
LAUNCHERS = ('Batman Origins VR.bat', 'Batman Origins VR (SteamVR).bat')
SKIP_IN_ORIGINSVR = {'Uninstall-VR.ps1'}   # a development uninstaller, not ours to ship here


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def find_game(given):
    """The folder that holds BatmanOrigins.exe: the path itself, or one up to 5 folders below it."""
    if os.path.isfile(os.path.join(given, 'BatmanOrigins.exe')):
        return os.path.abspath(given)
    base = os.path.abspath(given)
    for dirpath, dirnames, filenames in os.walk(base):
        if dirpath[len(base):].count(os.sep) > 5:
            dirnames[:] = []
            continue
        if 'BatmanOrigins.exe' in filenames:
            return dirpath
    return None


def originsvr_dir(package):
    """OriginsVR next to the DLLs (development build) or under files/ (unpacked release)."""
    for candidate in (os.path.join(package, 'OriginsVR'), os.path.join(package, 'files', 'OriginsVR')):
        if os.path.isdir(candidate):
            return candidate
    return None


def plan(game, package):
    """Relative destination -> source, for every file this install owns."""
    files = {}
    for name in TOP + LAUNCHERS:
        src = os.path.join(package, name)
        if os.path.isfile(src):
            files[name] = src
    ov = originsvr_dir(package)
    if ov:
        for dirpath, _, filenames in os.walk(ov):
            for name in sorted(filenames):
                src = os.path.join(dirpath, name)
                rel = os.path.join('OriginsVR', os.path.relpath(src, ov))
                if os.path.basename(rel) in SKIP_IN_ORIGINSVR:
                    continue
                files[rel.replace(os.sep, '/')] = src
    return files


def main():
    ap = argparse.ArgumentParser(description='Install Batman Origins VR from an unpacked release, without PowerShell.')
    ap.add_argument('--game', required=True, help='the folder with BatmanOrigins.exe (or a folder above it)')
    ap.add_argument('--package', required=True, help='the unpacked release, or a build/Release output folder')
    ap.add_argument('--data', help="the mod's data folder (AppData\\Local\\Batman_Origins) for settings.ini")
    ap.add_argument('--dry-run', action='store_true', help='say what would be copied, change nothing')
    ap.add_argument('--force', action='store_true', help='install even if the game exe is not the supported build')
    a = ap.parse_args()

    game = find_game(a.game)
    if not game:
        sys.exit(f'No BatmanOrigins.exe in {a.game} (or up to 5 folders below it).')
    exe = os.path.join(game, 'BatmanOrigins.exe')
    got = sha(exe)
    if got != KNOWN_EXE_SHA256:
        if not a.force:
            sys.exit(f'The game exe is not the supported build.\n  found {got}\n  wanted {KNOWN_EXE_SHA256}\n'
                     'Use --force only if you know this build is fine.')
        print(f'WARNING: unsupported game exe {got}; continuing because of --force.')
    print(f'Game:    {game}')

    package = os.path.abspath(a.package)
    proxy = os.path.join(package, 'xinput1_3.dll')
    if not os.path.isfile(proxy) or PROXY_MARKER not in open(proxy, 'rb').read(1 << 16):
        sys.exit(f'{proxy} is missing or is not the mod\'s own xinput1_3.dll. Point --package at an unpacked release.')
    if not os.path.isfile(os.path.join(package, 'batman_origins.dll')):
        sys.exit(f'{package} has no batman_origins.dll. Point --package at an unpacked release.')
    if not originsvr_dir(package):
        sys.exit(f'{package} has no OriginsVR folder. Point --package at an unpacked release.')

    files = plan(game, package)
    if not files:
        sys.exit('Nothing to install: the package has none of the mod\'s files.')

    # Someone else's proxy in the game folder: keep it, say where it is.
    dest_proxy = os.path.join(game, 'xinput1_3.dll')
    if os.path.isfile(dest_proxy) and PROXY_MARKER not in open(dest_proxy, 'rb').read(1 << 16):
        keep = dest_proxy + '.before-originsvr'
        print(f'Another xinput1_3.dll is in the game folder (another mod?). Keeping a copy at {keep}')
        if not a.dry_run:
            shutil.copy2(dest_proxy, keep)

    print(f'Package: {package}')
    missing = [n for n in TOP if n not in files]
    if missing:
        print(f'Note: not in the package, skipped: {", ".join(missing)}')
    records = []
    for rel, src in sorted(files.items()):
        dst = os.path.join(game, rel.replace('/', os.sep))
        if os.path.commonpath([os.path.abspath(dst), game]) != game:
            sys.exit(f'Refusing to write outside the game folder: {rel}')
        print(f'  {"would copy" if a.dry_run else "copy"} {rel}')
        if not a.dry_run:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copy2(src, dst)
            digest = sha(dst)
            if digest != sha(src):
                sys.exit(f'Copy verification failed: {rel}')
            records.append({'name': rel, 'sha256': digest, 'bytes': os.path.getsize(dst)})

    # The launcher checks this list on every VR start; the uninstaller uses it to remove only our files.
    if not a.dry_run:
        manifest = {'version': 'Origins-dev-0.1.7-quest', 'game': game,
                    'installed': datetime.now(timezone.utc).isoformat(timespec='seconds'), 'files': records}
        with open(os.path.join(game, 'originsvr_manifest.json'), 'w', encoding='utf-8', newline='') as f:
            json.dump(manifest, f, indent=1)

    # The Quest profile, only where the player has no settings yet.
    if a.data:
        target = os.path.join(os.path.abspath(a.data), 'settings.ini')
        if os.path.isfile(target):
            print(f'Settings: keeping the existing {target}')
        elif a.dry_run:
            print(f'Settings: would copy the Quest profile to {target}')
        else:
            os.makedirs(os.path.dirname(target), exist_ok=True)
            shutil.copy2(PROFILE, target)
            print(f'Settings: Quest profile copied to {target}')
    else:
        print(f'Settings: no --data given. Copy install/quest-profile.ini to the mod\'s data folder yourself.')

    print('')
    print('Done.' if not a.dry_run else 'Dry run: nothing was changed.')
    print('Once in the game, set these in its own graphics menu (and leave them):')
    print('  Fullscreen off, VSync off, Depth of field off, Motion blur off, Anti-aliasing low.')
    print('Start it through your VR software. The VR menu is hold-both-thumbsticks (or F10).')
    print('The log is <data folder>\\batman_origins.log.')


if __name__ == '__main__':
    main()
