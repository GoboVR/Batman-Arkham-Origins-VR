#!/usr/bin/env python3
"""Make the GameNative mod pack for Batman Origins VR.

GameNative has a mod page per game: it imports a .zip / .7z / .rar into that game's own mod list, copies the files
into the game folder when the mod is switched on, and takes them out again when it is switched off. This writes the
zip that page wants, with paths relative to the game folder (the Arkham Origins install, the one holding
`SinglePlayer`):

    SinglePlayer/Binaries/Win32/xinput1_3.dll
    SinglePlayer/Binaries/Win32/batman_origins.dll
    SinglePlayer/Binaries/Win32/OriginsVR/bat-wipe.bin
    SinglePlayer/Binaries/Win32/OriginsVR/quest_prompts.bin     (optional)

That is the whole mod: the game loads `xinput1_3.dll` from its own folder, that proxy loads `batman_origins.dll`,
and the rest is data the mod reads. No file of the game is replaced.

  python tools/make-mod-pack.py --package "<unpacked release>" --out dist/BatmanOriginsVR-GameNative.zip
  python tools/make-mod-pack.py --package "<unpacked release>" --with-settings   # also a settings-only mod

--package is an unpacked release zip (`files/OriginsVR` next to the DLLs) or a development build output
(`OriginsVR` next to the DLLs). NVIDIA's DLSS helper is left out: there is no DLSS on a headset.
"""
import argparse, hashlib, os, sys, zipfile

MARKER = b'[batman_origins-proxy]'
GAME_SUBDIR = 'SinglePlayer/Binaries/Win32'
DEFAULT_PROFILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'install', 'quest-profile.ini')


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def find(package, name):
    """OriginsVR next to the DLLs (build output) or under files/ (unpacked release)."""
    for candidate in (os.path.join(package, name), os.path.join(package, 'files', name)):
        if os.path.exists(candidate):
            return candidate
    return None


def main():
    ap = argparse.ArgumentParser(description='Build the GameNative mod pack for Batman Origins VR.')
    ap.add_argument('--package', required=True, help='an unpacked release, or a build/Release output folder')
    ap.add_argument('--out', default=os.path.join('dist', 'BatmanOriginsVR-GameNative.zip'))
    ap.add_argument('--with-settings', '--settings', dest='settings', nargs='?', const=DEFAULT_PROFILE,
                    default=None, metavar='PROFILE',
                    help='also write a settings-only mod for the container C: drive (default: install/quest-profile.ini)')
    a = ap.parse_args()
    package = os.path.abspath(a.package)

    proxy = find(package, 'xinput1_3.dll')
    if not proxy or MARKER not in open(proxy, 'rb').read(1 << 16):
        sys.exit(f'{proxy or package} has no mod xinput1_3.dll (marker {MARKER!r} missing).')
    dll = find(package, 'batman_origins.dll')
    if not dll:
        sys.exit(f'{package} has no batman_origins.dll.')
    originsvr = find(package, 'OriginsVR')
    if not originsvr:
        sys.exit(f'{package} has no OriginsVR folder.')

    entries = [('xinput1_3.dll', proxy), ('batman_origins.dll', dll)]
    wipe = os.path.join(originsvr, 'bat-wipe.bin')
    if not os.path.isfile(wipe):
        sys.exit(f'{wipe} is missing: the menu transitions would have no animation.')
    entries.append(('OriginsVR/bat-wipe.bin', wipe))
    prompts = os.path.join(originsvr, 'quest_prompts.bin')
    if os.path.isfile(prompts):
        entries.append(('OriginsVR/quest_prompts.bin', prompts))
    else:
        print('Note: no OriginsVR/quest_prompts.bin, so the prompts stay on Xbox (the mod still runs).')

    out = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for rel, src in entries:
            z.write(src, f'{GAME_SUBDIR}/{rel}')
    with zipfile.ZipFile(out) as z:
        assert z.testzip() is None
        names = z.namelist()
        assert not any('\\' in n for n in names), 'backslash in an entry name'
    for n in names:
        print('  ', n)
    print(f'{out}: {len(names)} files, {os.path.getsize(out) / 1e6:.1f} MB, sha256 {sha(out)}')
    if a.settings:
        # The mod's settings live in %LOCALAPPDATA%, which a game-folder mod cannot reach. GameNative mods can target
        # the container's C: drive too, so this second, tiny mod writes the headset profile once.
        prof = os.path.abspath(a.settings)
        if not os.path.isfile(prof):
            sys.exit(f'{prof} is missing: point --settings at a profile, or leave the flag out.')
        text = open(prof, 'rb').read()
        if b'afw=1' not in text.lower():
            sys.exit(f'{prof} does not turn AFW on, so it is not the headset profile.')
        s_out = os.path.join(os.path.dirname(out), 'BatmanOriginsVR-Settings-GameNative.zip')
        with zipfile.ZipFile(s_out, 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('users/xuser/AppData/Local/Batman_Origins/settings.ini', text)
        with zipfile.ZipFile(s_out) as z:
            assert z.testzip() is None
            print('   ', z.namelist()[0], '(target: C: Drive)')
        print(f'{s_out}: settings mod, {os.path.getsize(s_out)} bytes, sha256 {sha(s_out)}')

    print('')
    print('In GameNative: open Batman: Arkham Origins > Mods > add a local mod, pick this zip, then switch it on.')
    if not a.settings:
        print('No settings mod: set AFW on and VR resolution about 0.55 in the VR menu, or add --with-settings.')
    print('Steps and log lines: quest/gamenative/mod-pack/QUEST-CHECKLIST.md.')


if __name__ == '__main__':
    main()
