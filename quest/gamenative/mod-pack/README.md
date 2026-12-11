# Batman Origins VR as a GameNative mod

This is the player route: the mod is imported into GameNative's own mod list for Batman: Arkham Origins, switched on,
and GameNative copies its files into the game folder. Switch it off and GameNative takes them out again. No fork of
GameNative, no pull request, no build of their app.

The game fix in `../fix-upstream/` does the same thing automatically on every launch, but it needs the maintainer to
accept a pull request and their release to carry our files. Try this first; it answers the same question (does the
mod run under their OpenXR bridge?) without asking anyone.

## The pack

`tools/make-mod-pack.py` builds `BatmanOriginsVR-GameNative.zip` from an unpacked release or a build output:

```
SinglePlayer/Binaries/Win32/xinput1_3.dll
SinglePlayer/Binaries/Win32/batman_origins.dll
SinglePlayer/Binaries/Win32/OriginsVR/bat-wipe.bin
SinglePlayer/Binaries/Win32/OriginsVR/quest_prompts.bin    (optional; without it the prompts stay on Xbox)
```

Paths are relative to the game folder (the one with `SinglePlayer` in it), which is what GameNative's mod page uses
when a mod is enabled. NVIDIA's DLSS helper is not in the pack: there is no DLSS on a headset.

Nothing of the game is replaced. The two DLLs are new files in the game folder, and the two data files are the mod's
own folder. Disabling the mod removes exactly those four files.

## Steps

1. Install **Batman: Arkham Origins** in GameNative and start it once (the game makes its settings on the first run).
2. GameNative: the game's page > **Mods** > add a **local mod** > pick `BatmanOriginsVR-GameNative.zip` > switch it on.
3. **Check the DLL override.** Wine can load its own `xinput1_3.dll` instead of the one in the game folder, and then
   nothing happens. GameNative adds overrides by itself for `dinput8`, `winhttp`, `version`, `winmm`, `dsound`,
   `dwmapi` and `dwrite` (see `utils/ModDllOverrides.kt`), but **not** `xinput1_3`. Add it once in the container's
   environment variables:

   ```
   WINEDLLOVERRIDES=xinput1_3=n,b
   ```

   If a later GameNative release adds `xinput1_3` to that list, this step is no longer needed.
4. **Two settings once.** The mod starts with desktop defaults (full render scale, AFW off). Either open the in-headset
   VR menu (hold both thumbsticks) and set **AFW on**, **VR resolution about 0.55**, **reflections once**; or copy
   `../../install/quest-profile.ini` to
   `C:\users\xuser\AppData\Local\Batman_Origins\settings.ini` with GameNative's **Import Files** (the container's user
   is `xuser`).
5. Start the game in VR and read the log: `C:\users\xuser\AppData\Local\Batman_Origins\batman_origins.log`. Look for
   the OpenXR runtime line and for `[dlss] helper not found` (that one is expected and harmless).

## Flat play

The mod is meant for VR, but the files are in the game folder for every launch while it is switched on. If a flat
launch misbehaves, switch the mod off before playing flat and on again for VR. That is the advantage of the mod route
over a game fix: you choose per session.

## Rebuilding the pack

```
python tools/make-mod-pack.py --package "<unpacked release>" --out dist/BatmanOriginsVR-GameNative.zip
```

It refuses a package that is missing the mod's proxy (checked by the marker inside `xinput1_3.dll`), the game DLL or
the menu transition recording.

## Not tested

Nothing here has run on a headset. The zip has been built and its entries checked on a test tree; the import, the
override and the OpenXR bridge are untested.
