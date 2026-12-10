#pragma once
// ARMS (2026-11, player: "I wish when I moved my hands batman's hands moved"). Stage 1: probes.
//   bo arms bones          Batman's skeleton: bone index, name, parent, component-space position (SpaceBases)
//   bo arms watch <i> [w|rw] [ms]   hardware watch on SpaceBases[i]: which game code writes / reads it each frame
// SpaceBases (component space): USkeletalMeshComponent +0x27C data / +0x280 count, 32 bytes per bone
// (FQuat rotation, then translation xyz + scale) - from GetBoneMatrix 0x84C1F0 (static disassembly).
namespace bvr::bo::arms {
bool command(const char* args);
void install(const wchar_t* settingsPath);   // hooks the pose finish (0xDAB7A0); reads [arms] on
// Once per VR pair (scene.cpp): the controllers in GAME WORLD space - wrist point, finger direction, palm-out direction.
void set_targets(const bool valid[2], const float pos[2][3], const float fingers[2][3], const float palmOut[2][3]);
// Once per VR pair: how far the headset is from the lens point the game camera put it at (world, game units) - BODYFOLLOW.
void set_body(bool valid, const float worldOffset[3]);
void frame_tick();   // every camera update (game thread): puts his own pose back when the game stops finishing it (pause)
bool enabled();
bool head_hidden();   // HIDEHEAD setting: first person then puts the lens at his real eyes
void draw_ui();
}
