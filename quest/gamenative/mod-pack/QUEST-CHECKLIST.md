# On the Quest: checklist

Do it in this order. The stock game first, then the mod. Stop at the first step that fails and keep the log.

The mod's log is `C:\users\xuser\AppData\Local\Batman_Origins\batman_origins.log` inside the container
(GameNative's user is `xuser`). The mod writes it fresh on every launch and keeps the last run as
`batman_origins.prev.log`.

## 0. Before you start

- [ ] Delete `...\AppData\Local\Batman_Origins\` if it is there from an older try. A missing log is the main sign
      that the proxy DLL did not load, so start clean.
- [ ] Have the two zips: `BatmanOriginsVR-GameNative.zip` and `BatmanOriginsVR-Settings-GameNative.zip`
      (`python tools/make-mod-pack.py --package "<unpacked release>" --with-settings`).

## 1. Stock game, no mod

- [ ] Origins is installed in GameNative and **no mod is switched on**.
- [ ] Start it flat. Expect the normal desktop game: intro videos, then the main menu.
- [ ] The game responds to mouse and keyboard (or the touch controls). No black screen, no error box.
- [ ] `...\Batman_Origins\` stays empty or does not appear. The mod has not run yet.
- [ ] Quit the game from its own menu.

If this fails, the problem is GameNative and Origins, not the mod. Send me the message on screen.

## 2. The mod

- [ ] Mods > add a local mod > `BatmanOriginsVR-GameNative.zip`. If GameNative asks where to install, pick
      **Game Directory**.
- [ ] Add a second local mod > `BatmanOriginsVR-Settings-GameNative.zip`, target **C: Drive**. This writes the headset
      profile once (`afw=1`, VR resolution about 0.55).
- [ ] Switch both on. Check the mod page: the first mod lists 4 files, the second lists `settings.ini`.
- [ ] Start the game **in VR** (`XR_BUILD` GameNative, from the headset).

Signs that it worked, in this order:

1. `batman_origins.log` exists. Then the proxy loaded.
2. `batman_origins 0.1.7 starting` near the top.
3. `xr: runtime chosen by the launcher: C:\...\*.json | game running as administrator: no`.
   A path that ends in a 32-bit JSON is right. `none (the PC's own)` is not.
4. `xr: session created on the game device - waiting for READY`.
5. `xr: session running - game is now paced by the headset`. You should see the game in the headset by now.
6. `[texswap] game's context hooked: UpdateSubresource 1, Map 1, Unmap 1` and later
   `[texswap] Substitution_I... replaced (...)`. That is the Quest button prompts.
7. `[bo bats] local City recording loaded: 1024x512, ... frames, ... ms`. That is the menu transition recording
   (`OriginsVR\bat-wipe.bin`).

Lines that are normal on the Quest, not faults:

- `[dlss] helper not found: ...` and `[dlss] available: helper files NO, NVIDIA graphics card NO`.
- `[texswap] no replacement textures (...)` means `quest_prompts.bin` is not in `OriginsVR\`; the mod still runs,
  the prompts stay on Xbox.

## 3. If the override is wrong

**The log file does not appear at all.** Then the game loaded Wine's own `xinput1_3.dll`, not ours. Do this:

- [ ] Open the container's settings in GameNative and find **Environment variables**.
- [ ] Add exactly: `WINEDLLOVERRIDES=xinput1_3=n,b`. Save.
- [ ] Launch again. The log should appear within a few seconds of the game window.
- [ ] To undo, delete that line. Do not leave it if you go back to the stock game, in case another mod wants its own
      `xinput1_3`.

**The log exists, but there is no `xr:` line.** The mod is running flat. Check, in the same log:

- `xr: [native OpenXR] no 32-bit OpenXR runtime reachable (<number>)`: the container has no 32-bit runtime for the
  game. Look for `XR_RUNTIME_JSON` in the environment variables, and that its JSON names a 32-bit runtime.
- `xr: [native OpenXR] runtime lacks XR_KHR_D3D11_enable`: the runtime is the wrong one (usually the 64-bit JSON).
- `xr: WARNING - the game runs as administrator...`: the game was started as administrator. Windows' loader then
  ignores `XR_RUNTIME_JSON`. Start it as the normal user.

**The game shows an error or exits at once.** Send me the log and the last screen. A missing `OriginsVR\bat-wipe.bin`
or `batman_origins.dll` shows up here, and the mod page tells you which files it placed.

## 4. Send me

- [ ] The log file, the log before it (`batman_origins.prev.log`) if it exists.
- [ ] A photo or screenshot of the mod page (which files each mod placed).
- [ ] The exact `WINEDLLOVERRIDES` line, if you added one.
