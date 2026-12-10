#include "arms.h"
#include "first_person.h"
#include "menu_state.h"
#include "core/vr/openxr_input.h"
#include "core/input/xinput_bridge.h"
#include "core/util/log.h"
#include <windows.h>
#include <tlhelp32.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <MinHook.h>
#include <imgui.h>
#include <cmath>

namespace bvr::bo::arms {
namespace {
using W = uintptr_t;
constexpr W kSpaceBases = 0x27C, kSkelMesh = 0x1C4;

bool rd(W p, void* out, size_t n) {
    __try { memcpy(out, reinterpret_cast<const void*>(p), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
W word(W p) { W v = 0; return rd(p, &v, 4) ? v : 0; }
int sword(W p) { int v = 0; return rd(p, &v, 4) ? v : 0; }

W exeLo = 0, exeHi = 0;
void exe_range() {
    if (exeLo) return;
    exeLo = W(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exeLo);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(exeLo + dos->e_lfanew);
    exeHi = exeLo + nt->OptionalHeader.SizeOfImage;
}

// Bone names, exact: USkeletalMesh +0xA4 = NameIndexMap (TMap<FName,int>; MatchRefBone 0x86B030 reads element stride 20, value
// at +8, key FName at +0). RefSkeleton (for the parents) = the TArray whose element i carries bone i's FName at +0.
constexpr W kNameMap = 0xA4;
struct Skel { W data = 0; int num = 0; int stride = 0; int parentOff = -1; };
int g_nameOf[512];
bool bone_names(W skelMesh, int bones) {
    for (int i = 0; i < 512; ++i) g_nameOf[i] = -1;
    const W data = word(skelMesh + kNameMap);
    const int num = sword(skelMesh + kNameMap + 4);
    if (!data || num <= 0 || num > 4096) return false;
    int found = 0;
    for (int e = 0; e < num; ++e) {
        const int name = sword(data + W(e) * 20), idx = sword(data + W(e) * 20 + 8);
        if (idx >= 0 && idx < bones && idx < 512 && g_nameOf[idx] < 0) { g_nameOf[idx] = name; ++found; }
    }
    return found == bones;
}
bool find_skeleton(W skelMesh, int bones, Skel& out) {
    for (W off = 0x40; off < 0x400; off += 4) {
        const W data = word(skelMesh + off);
        const int num = sword(skelMesh + off + 4), max = sword(skelMesh + off + 8);
        if (num != bones || max < num || !data || off == kNameMap) continue;
        for (int stride = 0x20; stride <= 0x80; stride += 4) {
            bool ok = true;
            for (int i = 0; i < num && ok; ++i) ok = sword(data + W(i) * stride) == g_nameOf[i];
            if (!ok) continue;
            out = {data, num, stride, -1};
            for (int po = 8; po < stride; po += 4) {
                const int p0 = sword(data + po);
                if (p0 != 0 && p0 != -1) continue;
                bool par = true;
                for (int i = 1; i < num && par; ++i) { const int p = sword(data + W(i) * stride + po); par = p >= 0 && p < i; }
                if (par) { out.parentOff = po; break; }
            }
            return true;
        }
    }
    return false;
}

void bones() {
    const W mesh = first_person::batman_mesh();
    if (!mesh) { BVR_LOG("[arms] no Batman mesh yet (first person must have seen him in gameplay)"); return; }
    const W sb = word(mesh + kSpaceBases);
    const int n = sword(mesh + kSpaceBases + 4);
    const W sm = word(mesh + kSkelMesh);
    Skel s;
    if (!sb || n <= 0 || n > 500 || !bone_names(sm, n)) {
        BVR_LOG("[arms] mesh %08X: SpaceBases %08X x%d, SkeletalMesh %08X - bone name map unreadable", unsigned(mesh), unsigned(sb), n, unsigned(sm));
        return;
    }
    if (!find_skeleton(sm, n, s)) {
        BVR_LOG("[arms] mesh %08X: SpaceBases %08X x%d, SkeletalMesh %08X - skeleton array not found (names only)", unsigned(mesh), unsigned(sb), n, unsigned(sm));
    }
    BVR_LOG("[arms] mesh %08X: SpaceBases %08X x%d | SkeletalMesh %08X RefSkeleton %08X stride 0x%X parent at +0x%X", unsigned(mesh),
            unsigned(sb), n, unsigned(sm), unsigned(s.data), s.stride, s.parentOff);
    char t[64];
    for (int i = 0; i < n; ++i) {
        float a[8] = {};
        rd(sb + W(i) * 32, a, sizeof a);
        if (!menu_state::fname_text(g_nameOf[i], t, sizeof t)) strcpy_s(t, "?");
        BVR_LOG("[arms] bone %3d %-28s parent %3d | q %.3f %.3f %.3f %.3f | t %.1f %.1f %.1f | s %.2f", i, t,
                s.parentOff >= 0 ? sword(s.data + i * s.stride + s.parentOff) : -9, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    }
}

// ---- hardware watch (debug registers on every game thread) ----------------------------------------------------------
constexpr int kSites = 64;
struct Site { uint32_t eip; uint32_t ret[4]; std::atomic<uint32_t> n; };
Site g_sites[kSites];
std::atomic<int> g_siteN{0};
std::atomic<bool> g_watchBusy{false};
W g_watchAddr = 0; int g_watchRw = 0; DWORD g_watchMs = 1500;

LONG CALLBACK handler(EXCEPTION_POINTERS* ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT& c = *ep->ContextRecord;
    if (!(c.Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
    c.Dr6 = 0;
    const int n = g_siteN.load(std::memory_order_acquire) < kSites ? g_siteN.load(std::memory_order_acquire) : kSites;
    for (int i = 0; i < n; ++i)
        if (g_sites[i].eip == c.Eip) { g_sites[i].n.fetch_add(1, std::memory_order_relaxed); return EXCEPTION_CONTINUE_EXECUTION; }
    const int k = g_siteN.fetch_add(1, std::memory_order_acq_rel);
    if (k < kSites) {
        g_sites[k].eip = c.Eip;
        int r = 0;
        for (W p = c.Esp; p < c.Esp + 0x200 && r < 4; p += 4) {   // the first exe-code words on the stack = likely return addresses
            uint32_t v = 0;
            if (!rd(p, &v, 4)) break;
            if (v > exeLo + 0x1000 && v < exeLo + 0x1200000) g_sites[k].ret[r++] = v;
        }
        g_sites[k].n.store(1);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}
int arm(bool on) {
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    THREADENTRY32 te{sizeof te};
    int n = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (!t) continue;
        if (SuspendThread(t) != DWORD(-1)) {
            CONTEXT c{}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(t, &c)) {
                if (on) {
                    c.Dr0 = DWORD(g_watchAddr);
                    // Dr0: local enable, RW bits 16-17 (01 write, 11 read/write), LEN bits 18-19 (11 = 4 bytes)
                    c.Dr7 = (c.Dr7 & ~0x000F0003u) | 1u | ((g_watchRw ? 3u : 1u) << 16) | (3u << 18);
                } else {
                    c.Dr0 = 0; c.Dr7 &= ~0x000F0003u;
                }
                if (SetThreadContext(t, &c)) ++n;
            }
            ResumeThread(t);
        }
        CloseHandle(t);
    }
    CloseHandle(snap);
    return n;
}
DWORD WINAPI watch_thread(void*) {
    static PVOID h = AddVectoredExceptionHandler(1, handler);
    if (!h) { BVR_LOG("[arms] watch: no exception handler"); g_watchBusy.store(false); return 0; }
    g_siteN.store(0);
    BVR_LOG("[arms] watch %s on %08X armed on %d threads for %lu ms", g_watchRw ? "read/write" : "write", unsigned(g_watchAddr), arm(true), g_watchMs);
    Sleep(g_watchMs);
    const int threads = arm(false);
    Sleep(50);
    const int n = g_siteN.load() < kSites ? g_siteN.load() : kSites;
    BVR_LOG("[arms] watch done (%d threads): %d distinct instructions", threads, n);
    for (int i = 0; i < n; ++i) {
        const Site& s = g_sites[i];
        BVR_LOG("[arms]   after %08X x%u | stack: %08X %08X %08X %08X", s.eip, s.n.load(), s.ret[0], s.ret[1], s.ret[2], s.ret[3]);
    }
    g_watchBusy.store(false);
    return 0;
}
void watch(const char* a) {
    const W mesh = first_person::batman_mesh();
    const W sb = mesh ? word(mesh + kSpaceBases) : 0;
    const int n = mesh ? sword(mesh + kSpaceBases + 4) : 0;
    char mode[8] = {};
    int idx = -1; unsigned ms = 1500;
    if (sscanf_s(a, "%d %7s %u", &idx, mode, unsigned(sizeof mode), &ms) < 1 || idx < 0 || idx >= n || !sb) {
        BVR_LOG("[arms] usage: bo arms watch <bone 0..%d> [w|rw] [ms] (mesh %08X)", n - 1, unsigned(mesh));
        return;
    }
    if (g_watchBusy.exchange(true)) { BVR_LOG("[arms] a watch is already running"); return; }
    exe_range();
    g_watchAddr = sb + W(idx) * 32 + 16;  // the bone's translation x
    g_watchRw = !strcmp(mode, "rw");
    g_watchMs = ms < 100 ? 100 : ms > 10000 ? 10000 : ms;
    if (HANDLE t = CreateThread(nullptr, 0, watch_thread, nullptr, 0, nullptr)) CloseHandle(t);
    else g_watchBusy.store(false);
}
// ---- vector / quaternion helpers (UE3 FQuat x,y,z,w; v' = q v q*) ----------------------------------------------------
struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a) { return sqrtf(dot(a, a)); }
V3 norm(V3 a) { const float l = len(a); return l > 1e-6f ? a * (1.0f / l) : V3{0, 0, 0}; }
struct Q { float x, y, z, w; };
Q qmul(Q a, Q b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Q qnorm(Q q) { const float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); return l > 1e-8f ? Q{q.x / l, q.y / l, q.z / l, q.w / l} : Q{0, 0, 0, 1}; }
V3 qrot(Q q, V3 v) { const V3 u{q.x, q.y, q.z}; const V3 t = cross(u, v) * 2.0f; return v + t * q.w + cross(u, t); }
Q qarc(V3 a, V3 b) { // shortest rotation taking direction a to direction b
    a = norm(a); b = norm(b);
    const float d = dot(a, b);
    if (d < -0.9999f) { V3 ax = cross(V3{1, 0, 0}, a); if (len(ax) < 1e-3f) ax = cross(V3{0, 1, 0}, a); ax = norm(ax); return {ax.x, ax.y, ax.z, 0}; }
    const V3 c = cross(a, b);
    return qnorm({c.x, c.y, c.z, 1.0f + d});
}
Q qfrom_basis(V3 X, V3 Y, V3 Z) { // columns = rotated x / y / z axes
    const float m00 = X.x, m11 = Y.y, m22 = Z.z, tr = m00 + m11 + m22;
    Q q;
    if (tr > 0) { const float s = sqrtf(tr + 1) * 2; q = {(Y.z - Z.y) / s, (Z.x - X.z) / s, (X.y - Y.x) / s, s / 4}; }
    else if (m00 > m11 && m00 > m22) { const float s = sqrtf(1 + m00 - m11 - m22) * 2; q = {s / 4, (Y.x + X.y) / s, (Z.x + X.z) / s, (Y.z - Z.y) / s}; }
    else if (m11 > m22) { const float s = sqrtf(1 + m11 - m00 - m22) * 2; q = {(Y.x + X.y) / s, s / 4, (Z.y + Y.z) / s, (Z.x - X.z) / s}; }
    else { const float s = sqrtf(1 + m22 - m00 - m11) * 2; q = {(Z.x + X.z) / s, (Z.y + Y.z) / s, s / 4, (X.y - Y.x) / s}; }
    return qnorm(q);
}
Q qconj(Q q) { return {-q.x, -q.y, -q.z, q.w}; }
Q qweight(Q q, float w) { // nlerp from identity
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    return qnorm({q.x * w, q.y * w, q.z * w, 1.0f - w + q.w * w});
}

// ---- the arms, resolved by bone NAME (other suits may order bones differently) ------------------------------------------
struct Arm {
    bool ok = false;
    int upper = -1, fore = -1, hand = -1, mid = -1, index = -1, pinky = -1;
    int upperSub[48]{}, foreSub[48]{}, handSub[48]{};
    int nUpper = 0, nFore = 0, nHand = 0;
    int finger[5][4];             // FingerN, FingerN1, FingerN2, FingerNNub (N = 0 thumb .. 4 little)
    int twist[2] = {-1, -1};      // Foretwist (elbow side), Foretwist1 (wrist side)
};
Arm g_arm[2];                 // 0 left, 1 right
// HIDEHEAD: in first person his head and face bones are scaled to zero (the cowl collapses to a point) so the camera can sit at
// his real eyes - no cowl or face in view, nothing to clip into when leaning back, and hands at true arm's length.
int g_headBones[64]; int g_nHead = 0;
W g_armMesh = 0, g_armSkel = 0;
bool starts(const char* s, const char* p) { return !strncmp(s, p, strlen(p)); }
void resolve_arms(W mesh, int bones) {
    const W sm = word(mesh + kSkelMesh);
    if (mesh == g_armMesh && sm == g_armSkel) return;
    g_armMesh = mesh; g_armSkel = sm;
    g_arm[0] = Arm{}; g_arm[1] = Arm{};
    for (auto& a : g_arm) for (auto& f : a.finger) for (int& j : f) j = -1;
    g_nHead = 0;
    if (!bone_names(sm, bones)) { BVR_LOG("[arms] bone names unreadable - arms stay animated"); return; }
    char t[64];
    for (int i = 0; i < bones && g_nHead < 64; ++i)
        if (menu_state::fname_text(g_nameOf[i], t, sizeof t) &&
            (!strcmp(t, "Bip01_Head") || !strcmp(t, "Bip01_HeadNub") || starts(t, "FcFX_") || starts(t, "FcFx_")))
            g_headBones[g_nHead++] = i;
    BVR_LOG("[arms] head + face bones: %d (hidden in first person)", g_nHead);
    for (int side = 0; side < 2; ++side) {
        Arm& a = g_arm[side];
        const char* S = side ? "Bip01_R_" : "Bip01_L_";
        char p[48];
        auto is = [&](const char* suffix) { snprintf(p, sizeof p, "%s%s", S, suffix); return !strcmp(t, p); };
        for (int i = 0; i < bones; ++i) {
            if (!menu_state::fname_text(g_nameOf[i], t, sizeof t)) continue;
            if (is("UpperArm")) a.upper = i;
            else if (is("Forearm")) a.fore = i;
            else if (is("Hand")) a.hand = i;
            else if (is("Finger2")) a.mid = i;
            else if (is("Finger1")) a.index = i;
            else if (is("Finger4")) a.pinky = i;
            else if (is("Foretwist")) a.twist[0] = i;
            else if (is("Foretwist1")) a.twist[1] = i;
            for (int fN = 0; fN < 5; ++fN) {
                char nm[24];
                snprintf(nm, sizeof nm, "Finger%d", fN);   if (is(nm)) a.finger[fN][0] = i;
                snprintf(nm, sizeof nm, "Finger%d1", fN);  if (is(nm)) a.finger[fN][1] = i;
                snprintf(nm, sizeof nm, "Finger%d2", fN);  if (is(nm)) a.finger[fN][2] = i;
                snprintf(nm, sizeof nm, "Finger%dNub", fN); if (is(nm)) a.finger[fN][3] = i;
            }
            snprintf(p, sizeof p, "%sFinger", S);
            const bool finger = starts(t, p);
            const bool gun = side ? !strcmp(t, "Gundummy") : !strcmp(t, "Gundummy02");
            snprintf(p, sizeof p, "%sForetwist", S);
            const bool foreTwist = starts(t, p);
            snprintf(p, sizeof p, side ? "Bip01_RUpArmTwist" : "Bip01_LUpArmTwist");
            const bool upTwist = starts(t, p);
            snprintf(p, sizeof p, "%sHand", S);
            const bool hand = !strcmp(t, p);
            snprintf(p, sizeof p, "%sForearm", S);
            const bool fore = !strcmp(t, p);
            snprintf(p, sizeof p, "%sUpperArm", S);
            const bool upper = !strcmp(t, p);
            if ((finger || gun || hand) && a.nHand < 48) a.handSub[a.nHand++] = i;
            if ((finger || gun || hand || fore || foreTwist) && a.nFore < 48) a.foreSub[a.nFore++] = i;
            if ((finger || gun || hand || fore || foreTwist || upper || upTwist) && a.nUpper < 48) a.upperSub[a.nUpper++] = i;
        }
        a.ok = a.upper >= 0 && a.fore >= 0 && a.hand >= 0 && a.mid >= 0 && a.index >= 0 && a.pinky >= 0;
        BVR_LOG("[arms] %s arm: upper %d fore %d hand %d (fingers mid %d index %d pinky %d) | %d / %d / %d bones move%s", side ? "right" : "left",
                a.upper, a.fore, a.hand, a.mid, a.index, a.pinky, a.nUpper, a.nFore, a.nHand, a.ok ? "" : " - INCOMPLETE, arm stays animated");
    }
}

// ---- targets from the VR view (world space), handed over by scene.cpp once per pair ---------------------------------------
struct Target { bool valid = false; V3 pos{}; V3 fingers{}; V3 palmOut{}; bool bodyValid = false; V3 body{}; }; // body: [0] only
SRWLOCK g_tlock = SRWLOCK_INIT;
Target g_target[2];
ULONGLONG g_targetAt = 0;
std::atomic<bool> g_on{true};
std::atomic<bool> g_hideHead{true};
std::atomic<bool> g_bodyFollow{true};
V3 g_bodyOffLocal{};
std::atomic<int> g_hideTest{0};
std::atomic<int> g_testIk{0};
float g_weight[2] = {0, 0};
ULONGLONG g_lastPose = 0;
std::atomic<uint32_t> g_solved{0}, g_poseCalls{0}, g_poseBatman{0};
wchar_t g_settings[MAX_PATH] = {};

V3 bpos(W sb, int i) { const float* f = reinterpret_cast<const float*>(sb + W(i) * 32); return {f[4], f[5], f[6]}; }
void rotate_set(W sb, const int* set, int n, V3 pivot, Q d) {
    for (int k = 0; k < n; ++k) {
        float* f = reinterpret_cast<float*>(sb + W(set[k]) * 32);
        const Q q = qnorm(qmul(d, Q{f[0], f[1], f[2], f[3]}));
        const V3 p = pivot + qrot(d, V3{f[4], f[5], f[6]} - pivot);
        f[0] = q.x; f[1] = q.y; f[2] = q.z; f[3] = q.w; f[4] = p.x; f[5] = p.y; f[6] = p.z;
    }
}
// world -> component: LocalToWorld rows at +0x70 / +0x80 / +0x90, origin at +0xA0 (row vectors: world = local * M)
struct Frame { float m[3][3]; V3 o; float inv[3][3]; bool ok; };
bool frame_of(W mesh, Frame& F) {
    float r[16];
    if (!rd(mesh + 0x70, r, sizeof r)) return false;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) F.m[i][j] = r[i * 4 + j];
    F.o = {r[12], r[13], r[14]};
    const float (&m)[3][3] = F.m;
    const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                      m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (fabsf(det) < 1e-6f || !std::isfinite(det)) return false;
    const float id = 1.0f / det;
    F.inv[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * id; F.inv[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    F.inv[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id; F.inv[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * id;
    F.inv[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id; F.inv[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    F.inv[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * id; F.inv[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    F.inv[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    return F.ok = true;
}
V3 to_local_dir(const Frame& F, V3 w) { // row vector * inverse
    return {w.x * F.inv[0][0] + w.y * F.inv[1][0] + w.z * F.inv[2][0], w.x * F.inv[0][1] + w.y * F.inv[1][1] + w.z * F.inv[2][1],
            w.x * F.inv[0][2] + w.y * F.inv[1][2] + w.z * F.inv[2][2]};
}
V3 to_local(const Frame& F, V3 w) { return to_local_dir(F, w - F.o); }

// One arm: 2-bone IK of upper arm + forearm to the wrist target, then the hand turned to the controller. Component space.
// FINGERS: each finger rebuilt joint by joint from the hand's own finger direction, bent about the knuckle line toward the
// palm by curl (0 = open, 1 = fist). The thumb keeps the animation.
float g_tipF[2] = {}, g_tipP[2] = {}; // last middle fingertip (relative to the hand): along the fingers / toward the palm side
void curl_fingers(W sb, const Arm& a, V3 f, V3 palmOut, float trigger, float grip, float w, int side) {
    const V3 k = norm(cross(f, palmOut)); // rotating f about k turns it toward the palm side
    if (len(k) < 0.5f) return;
    static const float open[3] = {10, 15, 10}, closed[3] = {75, 95, 65}; // degrees per joint: knuckle, middle, tip
    for (int fN = 1; fN <= 4; ++fN) {
        const int* J = a.finger[fN];
        if (J[0] < 0 || J[1] < 0 || J[2] < 0 || J[3] < 0) continue;
        const float c = fN == 1 ? trigger : grip;
        float cum = 0;
        for (int j = 0; j < 3; ++j) {
            cum += (open[j] + (closed[j] - open[j]) * c) * 0.0174533f;
            const Q bend{k.x * sinf(cum * 0.5f), k.y * sinf(cum * 0.5f), k.z * sinf(cum * 0.5f), cosf(cum * 0.5f)};
            const V3 want = qrot(bend, f);
            const V3 P = bpos(sb, J[j]), N = bpos(sb, J[j + 1]);
            if (len(N - P) < 0.1f) continue;
            const int set[4] = {J[j], J[j + 1], J[2], J[3]};
            const int n = j == 0 ? 4 : j == 1 ? 3 : 2;
            const int* s = j == 0 ? J : j == 1 ? J + 1 : J + 2;
            (void)set;
            rotate_set(sb, s, n, P, qweight(qarc(N - P, want), w));
        }
    }
    if (a.finger[2][3] >= 0) {
        const V3 r = bpos(sb, a.finger[2][3]) - bpos(sb, a.hand);
        g_tipF[side] = dot(r, f); g_tipP[side] = dot(r, palmOut);
    }
}
// TWIST: the hand's roll about the forearm shared out along the forearm's twist bones (1/3, 2/3), so the wrist is not pinched.
void twist_forearm(W sb, const Arm& a, V3 axis, Q handDelta) {
    axis = norm(axis);
    const V3 v{handDelta.x, handDelta.y, handDelta.z};
    const V3 p = axis * dot(v, axis);
    const Q tw = qnorm(Q{p.x, p.y, p.z, handDelta.w});
    const float share[2] = {1.0f / 3.0f, 2.0f / 3.0f};
    for (int t = 0; t < 2; ++t) {
        if (a.twist[t] < 0) continue;
        float* f = reinterpret_cast<float*>(sb + W(a.twist[t]) * 32);
        const Q q = qnorm(qmul(qweight(tw, share[t]), Q{f[0], f[1], f[2], f[3]}));
        f[0] = q.x; f[1] = q.y; f[2] = q.z; f[3] = q.w;
    }
}
std::atomic<int> g_curlTest{-1}; // bo arms curl <0..100>: fixed curl for flat tests, -1 = the controllers
void solve(W sb, const Arm& a, bool right, V3 T, V3 fingersT, V3 palmT, float w, float trigger, float grip) {
    const V3 S = bpos(sb, a.upper), E = bpos(sb, a.fore), H = bpos(sb, a.hand);
    const float la = len(E - S), lb = len(H - E);
    if (la < 1 || lb < 1) return;
    T = H + (T - H) * w;                        // fade in / out
    V3 st = T - S;
    float d = len(st);
    const float dmax = (la + lb) * 0.995f, dmin = fabsf(la - lb) + 1.0f;
    if (d < 1e-3f) return;
    if (d > dmax) { T = S + st * (dmax / d); d = dmax; }
    if (d < dmin) { T = S + st * (dmin / d); d = dmin; }
    const V3 dir = norm(T - S);
    // elbow hint: down and outward (away from the body centre line), like a relaxed arm
    const V3 up{0, 0, 1};
    const V3 side = norm(V3{S.x, S.y, 0});           // component origin is between the feet: shoulder - centre = outward
    V3 pole = up * -1.0f + side * 0.6f;
    pole = norm(pole - dir * dot(pole, dir));
    if (len(pole) < 1e-3f) pole = norm(cross(dir, up));
    const float cosA = (la * la + d * d - lb * lb) / (2 * la * d);
    const float sinA = sqrtf(fmaxf(0.0f, 1 - cosA * cosA));
    const V3 E2 = S + dir * (la * cosA) + pole * (la * sinA);
    // upper arm: old elbow -> new elbow (everything below follows)
    rotate_set(sb, a.upperSub, a.nUpper, S, qweight(qarc(E - S, E2 - S), 1.0f));
    // forearm: hand -> target
    const V3 H1 = bpos(sb, a.hand);
    rotate_set(sb, a.foreSub, a.nFore, E2, qarc(H1 - E2, T - E2));
    // hand: finger direction + palm normal measured from his own finger bones, turned onto the controller's
    const V3 H2 = bpos(sb, a.hand);
    const V3 f = norm(bpos(sb, a.mid) - H2);
    const V3 s = norm(bpos(sb, a.index) - bpos(sb, a.pinky));
    // PALMFLIP (2026-11-21, "the hands are flipped"): cross(fingers, index-pinky) points OUT OF THE PALM of the right hand and
    // out of the BACK of the left (LIVE bone dump: the idle fists' fingertips curl along +cross right, -cross left). It was
    // negated the wrong way round, so each hand put its back where the controller's palm is (turned 180 deg about the fingers).
    V3 palm = norm(cross(f, s));
    if (!right) palm = palm * -1.0f;
    const V3 palmO = norm(palm - f * dot(palm, f));
    const V3 fT = norm(fingersT), pT0 = norm(palmT - fingersT * dot(palmT, fingersT) * (1.0f / fmaxf(1e-6f, dot(fingersT, fingersT))));
    if (len(f) < 0.5f || len(palmO) < 0.5f || len(fT) < 0.5f || len(pT0) < 0.5f) return;
    const Q cur = qfrom_basis(f, palmO, cross(f, palmO));
    const Q want = qfrom_basis(fT, pT0, cross(fT, pT0));
    const Q dHand = qweight(qmul(want, qconj(cur)), w);
    rotate_set(sb, a.handSub, a.nHand, H2, dHand);
    twist_forearm(sb, a, H2 - E2, dHand);
    // the hand's own finger direction / palm side after the turn, then the curl
    const V3 f2 = norm(bpos(sb, a.mid) - H2);
    V3 palm2 = norm(cross(f2, norm(bpos(sb, a.index) - bpos(sb, a.pinky))));
    if (!right) palm2 = palm2 * -1.0f;
    curl_fingers(sb, a, f2, norm(palm2 - f2 * dot(palm2, f2)), trigger, grip, w, right ? 1 : 0);
}

constexpr W kPoseFinish = 0xDAB7A0;
using PoseFn = uintptr_t(__fastcall*)(void* self, void* edx);
PoseFn g_origPose = nullptr;
// POSECACHE (2026-11-21, "the model glitches a lot"): the pose finish also runs on frames where the game did NOT rebuild the
// pose (it reuses last frame's SpaceBases - our edited ones). Our edits were then applied on top of themselves: the body shift
// added up and jumped, and the zero-scale head stayed baked in while the game sat paused. Now every call starts from the game's
// own pose: if the buffer is still exactly what we wrote last time, the game's original (saved before our edits) goes back
// first. frame_tick() does the same restore when the pose stops being finished at all (pause) and first person is not drawn.
constexpr int kMaxBones = 500;
float g_orig[kMaxBones * 8], g_out[kMaxBones * 8];
W g_cacheSb = 0; int g_cacheN = 0; bool g_haveOut = false, g_outEdited = false;
SRWLOCK g_poseLock = SRWLOCK_INIT;
std::atomic<uint32_t> g_stale{0}, g_restored{0};
std::atomic<ULONGLONG> g_lastBatmanPose{0};
V3 g_bodyTest{}; std::atomic<bool> g_bodyTestOn{false};
bool same_as_out(W sb, int n) {
    if (!g_haveOut || sb != g_cacheSb || n != g_cacheN) return false;
    __try { return memcmp(reinterpret_cast<const void*>(sb), g_out, size_t(n) * 32) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool copy_in(W sb, const float* src, int n) {
    __try { memcpy(reinterpret_cast<void*>(sb), src, size_t(n) * 32); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void apply_arms_edits(W mesh, W sb, int n, const Frame& F);
// MENUHOLD (2026-11-21, pause menu still headless): once paused, the game stops sending his pose to the renderer, so the
// last gameplay frame (head scaled away) stays on screen behind the menu - fixing the pose data then shows nothing. So Start /
// Back are held back from the game until it has drawn 2 poses without our edits (max 250 ms), then delivered: the frozen
// frame is his own full pose. A tap released meanwhile is replayed for 120 ms so the game still sees it.
constexpr uint16_t kMenuBits = 0x0010 | 0x0020; // XINPUT_GAMEPAD_START | BACK
std::atomic<ULONGLONG> g_holdSince{0};
std::atomic<int> g_cleanPoses{0};
std::atomic<uint32_t> g_menuHolds{0};
uint16_t g_heldBits = 0, g_prevRaw = 0; ULONGLONG g_replayUntil = 0;
void menu_filter(unsigned, uint16_t* buttons) {
    const uint16_t raw = *buttons;
    const ULONGLONG now = GetTickCount64();
    const bool pressed = (raw & kMenuBits) & ~(g_prevRaw & kMenuBits);
    g_prevRaw = raw;
    if (g_replayUntil) {
        if (now < g_replayUntil) { *buttons |= g_heldBits; return; }
        g_replayUntil = 0; g_heldBits = 0;
    }
    if (const ULONGLONG since = g_holdSince.load()) {
        g_heldBits |= raw & kMenuBits;
        if (g_cleanPoses.load() < 2 && now - since < 250) { *buttons &= ~kMenuBits; return; }
        g_holdSince.store(0);
        if (!(raw & g_heldBits)) { g_replayUntil = now + 120; *buttons |= g_heldBits; } // the tap is over: replay it
        else g_heldBits = 0;                                                          // still held: it just goes through
        return;
    }
    if (pressed && g_outEdited) {
        g_heldBits = raw & kMenuBits; g_cleanPoses.store(0); g_holdSince.store(now ? now : 1);
        *buttons &= ~kMenuBits;
        if (g_menuHolds.fetch_add(1) < 20) BVR_LOG("[arms] MENUHOLD: menu button held back until his own pose (head) is on screen");
    }
}
void apply_arms(W mesh) {
    const W sb = word(mesh + kSpaceBases);
    const int n = sword(mesh + kSpaceBases + 4);
    if (!sb || n <= 0 || n > kMaxBones) return;
    resolve_arms(mesh, n);
    Frame F{};
    if (!frame_of(mesh, F)) return;
    AcquireSRWLockExclusive(&g_poseLock);
    // per bone: a bone still holding exactly what we wrote was not rebuilt by the game - its own value goes back; a bone the
    // game rewrote is its new own value (the game may rebuild only part of the skeleton in a pass)
    float cur[kMaxBones * 8];
    if (!rd(sb, cur, size_t(n) * 32)) { ReleaseSRWLockExclusive(&g_poseLock); return; }
    const bool same = g_haveOut && sb == g_cacheSb && n == g_cacheN;
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        float* o = g_orig + i * 8; const float* c = cur + i * 8;
        if (same && !memcmp(c, g_out + i * 8, 32)) { if (memcmp(o, c, 32)) { ++kept; memcpy(cur + i * 8, o, 32); } }
        else memcpy(o, c, 32);
    }
    if (kept) { copy_in(sb, cur, n); g_stale.fetch_add(1, std::memory_order_relaxed); }
    g_cacheSb = sb; g_cacheN = n;
    if (g_holdSince.load()) g_cleanPoses.fetch_add(1); // MENUHOLD: his own pose this frame
    else apply_arms_edits(mesh, sb, n, F);
    g_haveOut = rd(sb, g_out, size_t(n) * 32);
    g_outEdited = g_haveOut && memcmp(g_out, g_orig, size_t(n) * 32) != 0;
    ReleaseSRWLockExclusive(&g_poseLock);
    g_lastBatmanPose.store(GetTickCount64(), std::memory_order_relaxed);
}
void apply_arms_edits(W mesh, W sb, int n, const Frame& F) {
    (void)mesh;
    Target t[2];
    ULONGLONG at;
    AcquireSRWLockShared(&g_tlock); t[0] = g_target[0]; t[1] = g_target[1]; at = g_targetAt; ReleaseSRWLockShared(&g_tlock);
    const ULONGLONG now = GetTickCount64();
    const float dt = g_lastPose ? fminf(0.1f, float(now - g_lastPose) / 1000.0f) : 0.0f;
    g_lastPose = now;
    const bool fresh = now - at < 150;
    const bool fpNow = first_person::active_recent() && !(menu_state::live() && menu_state::menu_open()); // HEADMENU
    // BODYFOLLOW (2026-11-21, "if I move forward IRL batman's body stays behind me"): the whole body slides level under the
    // headset (component-space translation of every bone, before the arms are solved so the shoulders come along).
    if (fpNow && fresh && t[0].bodyValid && g_bodyFollow.load(std::memory_order_relaxed)) {
        V3 off = to_local_dir(F, t[0].body);
        off.z = 0.0f;
        const float l = len(off), lim = 150.0f; // never more than ~1.5 m (a recentre fixes the rest)
        if (l > lim) off = off * (lim / l);
        g_bodyOffLocal = off;
        if (l > 0.01f) {
            __try { for (int i = 0; i < n; ++i) { float* f = reinterpret_cast<float*>(sb + W(i) * 32); f[4] += off.x; f[5] += off.y; } }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    } else g_bodyOffLocal = {0, 0, 0};
    if (g_bodyTestOn.load(std::memory_order_relaxed)) { // flat test: a fixed shift, to see that it does not add up
        __try { for (int i = 0; i < n; ++i) { float* f = reinterpret_cast<float*>(sb + W(i) * 32); f[4] += g_bodyTest.x; f[5] += g_bodyTest.y; } }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if ((g_hideHead.load(std::memory_order_relaxed) && fpNow) || g_hideTest.load(std::memory_order_relaxed)) {
        __try { for (int k = 0; k < g_nHead; ++k) reinterpret_cast<float*>(sb + W(g_headBones[k]) * 32)[7] = 0.0f; }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    const int test = g_testIk.load(std::memory_order_relaxed);
    for (int side = 0; side < 2; ++side) {
        const Arm& a = g_arm[side];
        if (!a.ok) continue;
        V3 T{}, fT{}, pT{};
        bool want = false;
        if (test) { // flat test: hands 45 UU in front of the shoulder (component +X?) and 20 up, palms facing each other
            const V3 S = bpos(sb, a.upper);
            T = S + V3{test == 1 ? 45.0f : 0.0f, test == 2 ? 45.0f : 0.0f, 10.0f};
            fT = test == 1 ? V3{1, 0, 0} : V3{0, 1, 0};
            pT = norm(V3{-S.x, -S.y, 0});
            want = true;
        } else if (g_on.load(std::memory_order_relaxed) && fpNow && fresh && t[side].valid) {
            T = to_local(F, t[side].pos); fT = to_local_dir(F, t[side].fingers); pT = to_local_dir(F, t[side].palmOut);
            want = true;
        }
        float& w = g_weight[side];
        w = want ? fminf(1.0f, w + dt * 4.0f) : fmaxf(0.0f, w - dt * 4.0f);
        if (w <= 0.0f || !want) continue;
        float grip = 0, trig = 0;
        vr::input_get_curl(side, &grip, &trig);
        const int ct = g_curlTest.load(std::memory_order_relaxed);
        if (ct >= 0) grip = trig = ct / 100.0f;
        __try { solve(sb, a, side == 1, T, fT, pT, w, trig, grip); g_solved.fetch_add(1, std::memory_order_relaxed); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}
uintptr_t __fastcall pose_detour(void* self, void* edx) {
    const uintptr_t r = g_origPose(self, edx);
    g_poseCalls.fetch_add(1, std::memory_order_relaxed);
    const W mesh = W(self);
    if (mesh && mesh == first_person::batman_mesh()) {
        g_poseBatman.fetch_add(1, std::memory_order_relaxed);
        apply_arms(mesh);
    }
    return r;
}
bool install_pose_hook() {
    static bool done = false, ok = false;
    if (done) return ok;
    done = true;
    exe_range();
    void* target = reinterpret_cast<void*>(exeLo + kPoseFinish - 0x400000);
    // the static disassembly's first instruction: cmp dword ptr [0x18000E8], 0 (83 3D E8 00 80 01 00)
    const unsigned char expect[] = {0x83, 0x3D};
    unsigned char got[3] = {};
    rd(W(target), got, 3);
    if (memcmp(got, expect, 2)) { BVR_LOG("[arms] pose hook: unexpected bytes %02X %02X %02X at %p - not hooked", got[0], got[1], got[2], target); return false; }
    ok = MH_CreateHook(target, reinterpret_cast<void*>(&pose_detour), reinterpret_cast<void**>(&g_origPose)) == MH_OK &&
         MH_EnableHook(target) == MH_OK;
    BVR_LOG("[arms] pose hook at %p: %s", target, ok ? "on - Batman's arms can follow the controllers" : "FAILED");
    return ok;
}
} // namespace

void install(const wchar_t* settingsPath) {
    if (settingsPath) wcscpy_s(g_settings, settingsPath);
    if (g_settings[0]) g_on.store(GetPrivateProfileIntW(L"arms", L"on", 1, g_settings) != 0);
    if (g_settings[0]) g_hideHead.store(GetPrivateProfileIntW(L"arms", L"hide_head", 1, g_settings) != 0);
    if (g_settings[0]) g_bodyFollow.store(GetPrivateProfileIntW(L"arms", L"body_follow", 1, g_settings) != 0);
    if (install_pose_hook()) input::set_button_filter2(menu_filter);
}
void set_targets(const bool valid[2], const float pos[2][3], const float fingers[2][3], const float palmOut[2][3]) {
    AcquireSRWLockExclusive(&g_tlock);
    for (int h = 0; h < 2; ++h) {
        g_target[h].valid = valid[h];
        g_target[h].pos = {pos[h][0], pos[h][1], pos[h][2]};
        g_target[h].fingers = {fingers[h][0], fingers[h][1], fingers[h][2]};
        g_target[h].palmOut = {palmOut[h][0], palmOut[h][1], palmOut[h][2]};
    }
    g_targetAt = GetTickCount64();
    ReleaseSRWLockExclusive(&g_tlock);
}
void set_body(bool valid, const float worldOffset[3]) {
    AcquireSRWLockExclusive(&g_tlock);
    g_target[0].bodyValid = valid;
    g_target[0].body = {worldOffset[0], worldOffset[1], worldOffset[2]};
    g_targetAt = GetTickCount64();
    ReleaseSRWLockExclusive(&g_tlock);
}
void frame_tick() {
    if (!g_outEdited) return;
    const bool fpNow = first_person::active_recent() && !(menu_state::live() && menu_state::menu_open());
    if (fpNow || g_hideTest.load(std::memory_order_relaxed) || g_testIk.load(std::memory_order_relaxed) || g_bodyTestOn.load()) return;
    if (GetTickCount64() - g_lastBatmanPose.load(std::memory_order_relaxed) < 100) return; // the pose hook still runs: it restores
    AcquireSRWLockExclusive(&g_poseLock);
    const W mesh = first_person::batman_mesh();
    const W sb = mesh ? word(mesh + kSpaceBases) : 0;
    const int n = mesh ? sword(mesh + kSpaceBases + 4) : 0;
    if (sb && same_as_out(sb, n) && copy_in(sb, g_orig, n)) {
        memcpy(g_out, g_orig, size_t(n) * 32); g_outEdited = false;
        const uint32_t k = g_restored.fetch_add(1, std::memory_order_relaxed);
        if (k < 20) BVR_LOG("[arms] POSECACHE: the game stopped finishing his pose (paused) - his own pose put back (head, body, arms)");
    }
    ReleaseSRWLockExclusive(&g_poseLock);
}
bool enabled() { return g_on.load(std::memory_order_relaxed); }
bool head_hidden() { return g_hideHead.load(std::memory_order_relaxed); }
void draw_ui() {
    bool on = g_on.load();
    if (ImGui::Checkbox("   Batman's arms follow your hands", &on)) {
        g_on.store(on);
        if (g_settings[0]) WritePrivateProfileStringW(L"arms", L"on", on ? L"1" : L"0", g_settings);
        BVR_LOG("[arms] arms follow the controllers: %s", on ? "ON" : "off");
    }
    bool bf = g_bodyFollow.load();
    if (ImGui::Checkbox("   Batman's body follows you when you walk or lean  (first person)", &bf)) {
        g_bodyFollow.store(bf);
        if (g_settings[0]) WritePrivateProfileStringW(L"arms", L"body_follow", bf ? L"1" : L"0", g_settings);
        BVR_LOG("[arms] body follows the headset: %s", bf ? "ON" : "off");
    }
    bool hh = g_hideHead.load();
    if (ImGui::Checkbox("   hide Batman's head in first person  (no cowl in view; camera at his eyes)", &hh)) {
        g_hideHead.store(hh);
        if (g_settings[0]) WritePrivateProfileStringW(L"arms", L"hide_head", hh ? L"1" : L"0", g_settings);
        BVR_LOG("[arms] hide head in first person: %s", hh ? "ON" : "off");
    }
}
bool command(const char* a) {
    if (!strcmp(a, "status")) { BVR_LOG("[arms] on %d | pose calls %u, Batman's %u, arms solved %u | weights L %.2f R %.2f | middle fingertip L along %.1f palm %.1f, R along %.1f palm %.1f | body shift %.1f %.1f | fp now %d | stale poses %u, restores %u", g_on.load() ? 1 : 0, g_poseCalls.load(), g_poseBatman.load(), g_solved.load(), g_weight[0], g_weight[1], g_tipF[0], g_tipP[0], g_tipF[1], g_tipP[1], g_bodyOffLocal.x, g_bodyOffLocal.y, first_person::active_recent() ? 1 : 0, g_stale.load(), g_restored.load()); return true; }
    if (!strncmp(a, "bodytest ", 9)) {
        float x = 0, y = 0;
        sscanf_s(a + 9, "%f %f", &x, &y);
        g_bodyTest = {x, y, 0}; g_bodyTestOn.store(x != 0 || y != 0);
        BVR_LOG("[arms] flat body shift test %.1f %.1f (0 0 = off)", x, y);
        return true;
    }
    if (!strncmp(a, "testik ", 7)) { g_testIk.store(atoi(a + 7)); BVR_LOG("[arms] flat IK test %d (0 off, 1 = +X ahead, 2 = +Y ahead)", g_testIk.load()); return true; }
    if (!strncmp(a, "curl ", 5)) { g_curlTest.store(atoi(a + 5)); BVR_LOG("[arms] finger curl test %d%% (-1 = controllers)", g_curlTest.load()); return true; }
    if (!strncmp(a, "hidetest ", 9)) { g_hideTest.store(atoi(a + 9)); BVR_LOG("[arms] flat head-hide test %d", g_hideTest.load()); return true; }
    if (!strcmp(a, "on")) { g_on.store(true); return true; }
    if (!strcmp(a, "off")) { g_on.store(false); return true; }
    if (!strcmp(a, "bones")) { bones(); return true; }
    if (!strncmp(a, "watch ", 6)) { watch(a + 6); return true; }
    BVR_LOG("[arms] usage: bo arms status | on | off | testik 0|1|2 | bones | watch <bone> [w|rw] [ms]");
    return true;
}
} // namespace bvr::bo::arms
