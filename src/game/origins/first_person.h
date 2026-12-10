#pragma once
// FIRSTPERSON (JJ 2026-10-20: "add the same first person mode we have for the other arkham games ... add it to origins too").
// Batman City's mode (batman_city scene.cpp FIRSTPERSON / HEADCAM / FPGATE) with Origins' own engine offsets (RE_NOTES
// "FIRSTPERSON"): the camera at Batman's eyes, following his head bone, the look direction stays the game camera's.
#include <cstdint>

namespace bvr::bo::first_person {

void install(uintptr_t imageBase, const wchar_t* settingsPath); // settings + both-sticks double click
// Game thread, before the FIRST eye's CalcSceneView of a pair (the second eye reuses it). `blocked` = why the game's own
// camera must stay this frame (menu), or nullptr.
void update(void* localPlayer, const char* blocked);
// Game thread, the scene view constructor: the game camera's view matrix (row vectors) moved to his eyes. HEADAIM: headQ =
// this pair's recentred head orientation (OpenXR x, y, z, w); firstEye = the pair's first view (head aim decided once per pair).
// lastEye = the pair's last view (POVAIM writes the head's look for the next tick's aim only after both eyes have read the camera).
void apply(float view[4][4], float unitsPerMetre, const float headQ[4], bool firstEye, bool lastEye);
// AIMTRIGGER: the left trigger is held (or was within 0.3 s) - HEADAIM and HUDAIM.
bool left_trigger_now();
// ZOOMFOLLOW: the game's own lens of this pass (projection [0][0], before the headset lens replaces it)
void note_game_lens(float m00);
// LEANBACK: the final eye's world origin (headset movement included); pushed forward along the look if leaning back would bring it
// nearer than the set distance to his head. True = moved.
bool clamp_eye(float origin[3], float unitsPerMetre);
// ARMS: Batman's SkeletalMeshComponent (Pawn.Mesh) as last seen in gameplay, 0 if none.
uintptr_t batman_mesh();
bool active_pair(); // ARMS: this VR pair is drawn in first person from Batman's eyes
bool active_recent(); // HEADMENU: active_pair() AND drawn in the last 150 ms (not stale behind a menu)
bool eye_anchor(float out[3]); // BODYFOLLOW: this pair's lens point with the headset at the recentred spot (world)
void note_player(void* localPlayer); // ARMS: every camera update (VR or not) - keeps batman_mesh() current
// LEANPAIR (2026-11): the lean-back limit for the HEAD (the midpoint of both eyes): the shift to add to BOTH eyes, so the
// limit never squeezes the eyes onto one plane (broken stereo) and AFW's other eye gets the same shift.
bool lean_shift(const float headCentre[3], float unitsPerMetre, float shift[3]);
// AIMFIND: 20 s recording of the controller + the objects it points to, with the game camera's yaw / pitch (TESTS button).
void aim_finder_start();
unsigned aim_finder_seconds_left(); // 0 = idle
bool on();
void set_on(bool on);
void toggle();
void draw_ui();
void draw_camera_ui(); // CAMPOS: third-person camera position sliders (VIEW section)
bool command(const char* args); // after "fp "

} // namespace bvr::bo::first_person
