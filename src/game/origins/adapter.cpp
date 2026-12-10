#include "game/igame_adapter.h"
#include "scene.h"
#include "window.h"
#include "startup.h"
#include "dlss_bridge.h"
#include "core/framework/command.h"
#include "core/input/dinput_block.h"
#include "core/input/xinput_bridge.h"
#include <cstring>
#include <windows.h>
#include "core/gfx/texture_swap.h"
namespace bvr::bo {
class OriginsAdapter final : public bvr::game::IGameAdapter {
public:
    uint32_t capabilities() const override {
        return scene::hook_live() ? bvr::game::CAP_CAMERA_OVERRIDE | bvr::game::CAP_SCENE_REENTRY : 0;
    }
    bool init(const bvr::pattern_scan::ProcessImage&) override {
        command::enable_present_pump();
        // 2026-11 Quest/VDXR fix: Batman's Xbox layout for the Touch controllers (was BioShock's swapped map),
        // and the gadget modifier is either the right-stick click or the left thumbrest.
        input::set_pad_profile(input::PadProfile::Origins);
        input::set_ammo_mod(input::AmmoMod::Both);
        { // 2026-11 Quest/VDXR fix: Quest button prompts, swapped in memory (a modified BmGame.upk is refused by the game)
            wchar_t path[MAX_PATH]{}; HMODULE self = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(&bvr::texture_swap::install), &self) && GetModuleFileNameW(self, path, MAX_PATH)) {
                if (wchar_t* slash = wcsrchr(path, L'\\')) { *slash = 0; wcscat_s(path, L"\\OriginsVR\\quest_prompts.bin"); bvr::texture_swap::install(path); }
            }
        }
        dlss_bridge::install_early();
        window::install();
        startup::install();
        input::dinput_block::install();
        return scene::install();
    }
    void setFov(float) override {}
    void drawDebugUi() override { scene::draw_ui(); }
    bool handleCommand(const char* cmd,const char* args) override {
        return _stricmp(cmd,"bo")==0 && scene::handle_command(args);
    }
};
bvr::game::IGameAdapter* create_adapter() { static OriginsAdapter adapter; return &adapter; }
}
