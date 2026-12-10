// TEXSWAP (2026-11 Ally/Quest): replace specific game textures IN MEMORY as the game uploads them, by an exact hash
// of the original pixel data. No game file is touched (Origins refuses a modified BmGame.upk: "Game corruption
// detected!"). Used for the Quest button prompts (OriginsVR\quest_prompts.bin, made by tools/patch_prompts.py).
//
// Data file: "BVRTXSW1", u32 count, then per entry: u32 width, u32 height, u32 dxgiFormat, u32 bytes,
// u64 fnv1a64(original mip 0, rows packed), bytes of replacement mip 0 (rows packed), char name[32].
#pragma once
#include <cstddef>

namespace bvr::texture_swap {
// Before the game creates its device: loads the data file and hooks ID3D11Device::CreateTexture2D (shared code, found
// through a throwaway device); the game's own context (Map / Unmap / UpdateSubresource) is hooked at its first texture.
// No file / no entries = no hooks.
bool install(const wchar_t* dataFile);
// The frame inspector hooks the same context slots (14 Map, 15 Unmap, 48 UpdateSubresource) later, and MinHook allows
// one hook per function. If this module owns that slot's function, the inspector's detour is called after ours:
// returns true and sets *next to the real function.
bool chain(int slot, void* gameTarget, void* detour, void** next);
void status_line(char* out, size_t n);
}
