# Batman Origins VR on a Quest, standalone — design note (2026-12-10)

Status: **idea plus groundwork. Nothing here has run in a headset.** The Windows build is the only one with
live evidence. Treat every step below as to be proven.

## The shape

This is not a native Quest port and cannot be: the game is a closed-source 32-bit Windows program. The
realistic route is to run the Windows game **and this mod** inside [GameNative](https://github.com/utkarshdalal/GameNative)'s
XR build on the headset. GameNative brings the headset's OpenXR out to the Windows side, so the mod's
own OpenXR session has something to talk to.

## What GameNative already gives us (checked 2026-12-10)

- Wine + DXVK + an x86 translator, with Steam login and game download inside the app.
- XR builds (`gamenative-v1.4.1-legacy-xr.apk`) that ship a **32-bit and a 64-bit Windows OpenXR runtime**,
  plus OpenComposite for OpenVR titles. Version 1.3 fixed 32-bit VR games.
- A **game-fix registry**, applied per game (source + id) before every launch, with a DLL-inclusion fix type.
- Per-game mods (Nexus integration, enable / disable), **Import Files**, and known container configs applied
  automatically.
- Licence **GPL-3.0**: a fork is allowed, and the fork must also be GPL-3 with its source published.
- Their compatibility data lists *Batman: Arkham Origins* (GOG) as running flat, but on only 8 sessions, so
  read it as "it boots".

## Why this mod fits that route

- It is **32-bit OpenXR** and **D3D11**. No SteamVR and no OpenComposite are needed.
- **DLSS must be off.** There is no NVIDIA NGX on a headset; `dlss_bridge.cpp` logs `[dlss] helper not found`
  and carries on, so the `BatmanOriginsDLSS` folder is simply left out.
- **AFW is the stereo mode for a mobile GPU**: one eye drawn, the other rebuilt from it.
- The **Quest button prompts** already exist in `assets/quest_prompts.bin`, so the prompts match the controller.

## Ways to make it one click, cheapest first

1. **Mod pack, no fork (the chosen route).** GameNative has a mod list per game: it imports a `.zip`, copies the
   files into the game folder when the mod is on, and removes them when it is off. `tools/make-mod-pack.py` builds that
   zip and `quest/gamenative/mod-pack/README.md` has the steps, including the one `WINEDLLOVERRIDES` entry Wine may
   need for the proxy DLL. Nothing of theirs changes, nothing needs accepting, and the player can switch VR on and off.
2. **Upstream game fix (small pull request).** `GameFixesRegistry` is keyed by game source and id, and one of
   its fix types copies DLLs into a folder before launch. A fix for Arkham Origins (Steam 209000) would put
   the mod's DLLs in `SinglePlayer\Binaries\Win32` on every launch, so the mod installs itself and improves
   with each GameNative release. Needs the maintainer's agreement, and ships our binaries inside their GPL
   app — the mod is MIT, so that is allowed with its licence text. The private prompt data stays optional.
3. **Upstream known config.** Container settings for this title (resolution, FSR, FPS cap) applied
   automatically by the app.

None of these bundle the game. The Steam login and download stay the player's own.

## Groundwork in this repository

- `install/quest-profile.ini`: a headset profile — render scale 0.55, AFW on, DLSS off, reflections once,
  first person off, level horizon on.
- `tools/install-quest.py`: a copy-only installer that needs no PowerShell (a container may not have it). It
  checks the game exe, copies the mod's files, skips the DLSS helper, writes `originsvr_manifest.json`, and
  puts the Quest profile in place when the data folder has no settings.
- `tools/prompts/`: the recipe for the Quest prompts, so the data file can be rebuilt.
- `quest/gamenative/mod-pack/` and `tools/make-mod-pack.py`: the pack GameNative imports as a mod, a second tiny mod
  for the headset profile (`--with-settings`, written to `C: Drive`), and the script that builds both. Tested on a test
  tree: the zip carries the four files under `SinglePlayer/Binaries/Win32/`, and a wrong proxy, a missing transition
  recording or a profile without AFW is refused. The on-device checklist is `mod-pack/QUEST-CHECKLIST.md`.
- `quest/gamenative/fix-upstream/`: the alternative, a game fix (`STEAM_209000.kt`) with its pull request text
  (`PR.md`). It compiles (kotlinc 2.5.0, against GameNative's real `GameFix.kt`) and its logic passed ten checks on a
  fake tree, but it has not run in the Gradle project or on a headset. It applies in XR builds only.

## Test plan, in order

| # | Do | Pass looks like | Stop if |
|---|---|---|---|
| 1 | Install the XR build, log in to Steam, install Origins, start it **flat** | The game reaches the main menu | It does not boot: nothing else can work |
| 2 | `python tools/install-quest.py --game "<...>/Binaries/Win32" --package "<release>" --data "<...>/Batman_Origins"` | Files copied, manifest written | The exe hash is refused (then the build is wrong) |
| 3 | Start the game in VR mode, then read `batman_origins.log` | A VR session is created, both eyes drawn | "no OpenXR runtime" or a session failure: the 32-bit bridge does not take it |
| 4 | In the headset: both-stick menu, Y counter, first person, AFW on, read the FPS | Menu opens, Y counters, view is steady | Low FPS: lower `resolution_scale` and try again |
| 5 | Only after 4 passes | — | Propose the game fix upstream |

## Open questions

- Does GameNative's 32-bit OpenXR runtime accept D3D11 swapchains and textures from the mod?
- Frame pacing at 72 / 90 Hz; the mod's pacer was measured against Virtual Desktop and SteamVR.
- Input: how Touch arrives at the game (XInput) and at the mod (its own OpenXR actions).
- Do Steam updates keep foreign files in `Binaries\Win32`? The manifest detects a changed file either way.
- Does the container have PowerShell? If not, skip the mod's own launchers and start the exe directly.
