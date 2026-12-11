# GameNative pull request: Batman Origins VR on Steam 209000

> This is the alternative to the mod pack (`../mod-pack/`). The mod pack needs no pull request and is the one to try
> first; this fix makes the install automatic on every launch and ships with GameNative releases.

Two files: `app/src/main/java/app/gamenative/gamefixes/STEAM_209000.kt` (new) and one line in
`GameFixesRegistry.kt`. No other code changes.

## Title

Game fix: install Batman Origins VR for Batman: Arkham Origins (209000)

## What it does

Before a launch of Batman: Arkham Origins, it puts the [Batman Origins VR](https://github.com/junglejuz/Batman-Arkham-Origins-VR)
mod's files into `SinglePlayer\Binaries\Win32` in the game's own install folder:

| File | Why |
|---|---|
| `xinput1_3.dll` | the mod's proxy: the game loads it from its own folder and it loads the mod |
| `batman_origins.dll` | the mod: its own OpenXR session, both eyes, HUD, first person |
| `OriginsVR\bat-wipe.bin` | the recorded menu transition animation the mod replays |
| `OriginsVR\quest_prompts.bin` | Quest button pictures, swapped in memory (optional, cosmetic) |

It also writes a headset-tuned `settings.ini` once into `<prefix>\drive_c\users\<user>\AppData\Local\Batman_Origins\`,
and only when the player has none: AFW stereo on, DLSS off, render scale 0.55, reflections drawn once, level
horizon on. Anything the player changes later in the in-headset VR menu is kept.

No game file is edited: no exe, no package, no shader, no settings. So a Steam verify or update can only drop our
two files, and the next launch puts them back. The copy is skipped when the destination already has the same size,
so a launch with nothing to do does no work.

It runs in the **XR builds only** (`BuildConfig.XR_BUILD`, which is true for `legacyXr` and `modernXr`); on a normal
build nothing is copied, because that build has no Windows OpenXR runtime for the mod to use.

It is careful about three things:

- **Game exe check.** The mod supports one retail build (`SHA-256 1c373ed6…e5c2`). Any other build is left alone
  and logged as a warning, because the mod would not hook correctly anyway.
- **No payload, no change.** If `filesDir/batman_origins_vr/` is not shipped, the fix logs one line and returns.
  A build without the payload behaves exactly as before.
- **No NVIDIA helper.** The mod's DLSS helper is 64-bit and NVIDIA-only. On a headset there is no DLSS, so this fix
  leaves it out; the mod logs `[dlss] helper not found` and runs with DLSS off.

## The payload

The mod is **MIT licensed** (its repository says so), so its files may be redistributed with the licence text. This
PR expects them at `filesDir/batman_origins_vr/`, the same place the other fixes keep redistributables:

```
batman_origins_vr/xinput1_3.dll
batman_origins_vr/batman_origins.dll
batman_origins_vr/OriginsVR/bat-wipe.bin
batman_origins_vr/OriginsVR/quest_prompts.bin
```

Size: about 2 MB for the two DLLs, 262 KB for the Quest prompts, and the transition recording on top. If you would
rather not ship binaries, the alternative is to have the player import these four files once with **Import Files**
into `SinglePlayer\Binaries\Win32`; the fix then only repairs them after an update.

`OriginsVR\quest_prompts.bin` comes from the game's own texture atlases, repainted, so it is game content: it can be
left out (the prompts then stay on Xbox), and the mod does not need it to run.

## The gate, and why it is not per launch

`GameFixesRegistry.applyFor` runs at `XServerScreen.kt:4698`, before
`WindowsVrRuntimeService.afterContainerEnvironmentMerged` adds `XR_RUNTIME_JSON` at `XServerScreen.kt:4772`, so a fix
cannot tell at that moment whether this launch is a VR one. The gate is therefore the build flavour. If you want it
per launch, the smallest change is to pass the session's VR state into `applyFor` (or call it after the environment
merge) and check that instead; say the word and I will add it to this PR. Until then, an XR build playing Origins
flat also sees the two DLLs, which is what the flat-launch risk below is about.

## Registry line

```kotlin
STEAM_Fix_209000,
```

## Why this mod needs a fix at all

It is a normal 32-bit Win32 OpenXR mod, so it fits what the XR builds already provide: GameNative's 32-bit Windows
OpenXR runtime is the runtime it talks to, DXVK is the D3D11 device it hooks, and no SteamVR or OpenComposite is
involved. It needs the XR build; the standard build has no runtime and the mod will report that it found none.

## Risks and open questions (please read before merging)

1. **Flat launches in an XR build.** The files are only installed by an XR build, but such a build can also play
   Origins flat. The mod's own Windows tests show a normal launch stays flat, yet a runtime is always present in the
   XR container, so a flat start may open a VR session. Needs a device test; see the gate section for the per-launch
   change if it turns out to matter.
2. **No device test yet.** Nothing in this PR has run on a headset. The equivalent copy step is tested on Linux
   against a copy of the game folder, and the mod itself has live Windows evidence; the XR bridge path is unproven.
3. **Another xinput proxy.** If a player already has a different `xinput1_3.dll` there (another mod), this fix
   replaces it, as the mod's own installer does after saving a copy. Say if you would rather it refused.
4. **Steam updates.** Steam does not usually delete unknown files in the game folder, and the fix repairs them if it
   does. A file that changed size but kept the same size would not be replaced until the next real update.
5. **Version bumps.** The payload is copied as-is; a new mod release means new payload files in the app. Nothing in
   the fix needs to change.

## Testing done

- **Compiled** with kotlinc 2.5.0 against this repository's real `GameFix.kt` and the real `GameSource` enum (copied
  verbatim from `data/LibraryItem.kt`), with small stubs for `android.content.Context`, `com.winlator.container.Container`,
  `timber.log.Timber` and `app.gamenative.BuildConfig`. No errors, no warnings.
- **Ran** the compiled class on a fake tree (a prefix with one user, a game folder with a copy of the real retail exe,
  and a payload): files copied, profile written, second run did nothing, a deleted file was repaired, another game build
  was left alone, no payload was harmless. The same test with `XR_BUILD = false` copied nothing and wrote no profile.
- Not tested: a compile inside the Gradle project (Android SDK not on this machine), any run on Android, any headset.
