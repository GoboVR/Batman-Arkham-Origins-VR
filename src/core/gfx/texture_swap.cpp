#include "core/gfx/texture_swap.h"
#include "core/util/log.h"
#include <windows.h>
#include <d3d11.h>
#include <MinHook.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace bvr::texture_swap {
namespace {
struct Entry {
    uint32_t w = 0, h = 0, fmt = 0, bytes = 0;
    uint64_t hash = 0;
    std::vector<uint8_t> data;
    char name[33] = {};
    std::atomic<uint32_t> hits{0};
};
std::vector<Entry*> g_entries;

using CreateTex2DFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*,
                                                  ID3D11Texture2D**);
using UpdateSubFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, const D3D11_BOX*, const void*, UINT, UINT);
using MapFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE*);
using UnmapFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
CreateTex2DFn g_origCreate = nullptr;

// Context hooks (slots 14 Map, 15 Unmap, 48 UpdateSubresource) on the GAME's immediate context: its vtable can differ from a
// throwaway device's (device flags pick the implementation), so they go in at the game's first CreateTexture2D. The frame
// inspector hooks the same slots later and is chained behind ours (MinHook allows one hook per function).
struct CtxHook {
    void* target = nullptr;
    void* orig = nullptr;
    std::atomic<void*> next{nullptr};
};
CtxHook g_map, g_unmap, g_update;
std::atomic<bool> g_ctxHooked{false};
std::once_flag g_ctxOnce;

std::atomic<uint32_t> g_candidates{0}, g_unmatchedLogs{0}, g_createInit{0}, g_createEmpty{0}, g_descLogs{0};
std::atomic<uint32_t> g_viaUpdate{0}, g_viaMap{0};

// Pending maps of candidate textures (resource -> pointer) until their Unmap.
struct Pending { ID3D11Resource* res; void* data; UINT pitch; UINT w, h; DXGI_FORMAT fmt; };
std::mutex g_pendMutex;
std::vector<Pending> g_pending;

uint64_t fnv(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ull) {
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
bool block_format(uint32_t f) { return f == DXGI_FORMAT_BC3_UNORM || f == DXGI_FORMAT_BC3_UNORM_SRGB || f == DXGI_FORMAT_BC3_TYPELESS; }
bool same_family(uint32_t a, uint32_t b) { return a == b || (block_format(a) && block_format(b)); }
bool size_known(UINT w, UINT h, DXGI_FORMAT f) {
    for (Entry* e : g_entries) if (e->w == w && e->h == h && same_family(e->fmt, f)) return true;
    return false;
}
Entry* match(UINT w, UINT h, DXGI_FORMAT f, const void* data, UINT pitch, const char* lane) {
    const uint32_t rowBytes = (w / 4) * 16, rows = h / 4;
    if (!data || pitch < rowBytes) return nullptr;
    g_candidates.fetch_add(1, std::memory_order_relaxed);
    uint64_t hv = 1469598103934665603ull;
    __try {
        for (uint32_t r = 0; r < rows; ++r) hv = fnv(static_cast<const uint8_t*>(data) + size_t(r) * pitch, rowBytes, hv);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    for (Entry* e : g_entries)
        if (e->w == w && e->h == h && same_family(e->fmt, f) && e->hash == hv) {
            if (e->hits.fetch_add(1, std::memory_order_relaxed) < 3) BVR_LOG("[texswap] %s replaced (%s, %ux%u)", e->name, lane, w, h);
            return e;
        }
    if (g_unmatchedLogs.fetch_add(1, std::memory_order_relaxed) < 8)
        BVR_LOG("[texswap] %ux%u fmt %u via %s: hash %016llX is not one of ours", w, h, unsigned(f), lane, (unsigned long long)hv);
    return nullptr;
}
bool tex_desc(ID3D11Resource* r, D3D11_TEXTURE2D_DESC& d) {
    if (!r) return false;
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    r->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return false;
    static_cast<ID3D11Texture2D*>(r)->GetDesc(&d);
    return true;
}

void STDMETHODCALLTYPE update_detour(ID3D11DeviceContext* ctx, ID3D11Resource* dst, UINT sub, const D3D11_BOX* box,
                                     const void* data, UINT rowPitch, UINT depthPitch) {
    auto next = reinterpret_cast<UpdateSubFn>(g_update.next.load(std::memory_order_acquire));
    D3D11_TEXTURE2D_DESC d{};
    if (data && sub == 0 && tex_desc(dst, d) && size_known(d.Width, d.Height, d.Format)) {
        g_viaUpdate.fetch_add(1, std::memory_order_relaxed);
        const bool whole = !box || (box->left == 0 && box->top == 0 && box->right == d.Width && box->bottom == d.Height);
        if (whole)
            if (Entry* e = match(d.Width, d.Height, d.Format, data, rowPitch, "UpdateSubresource"))
                return next(ctx, dst, sub, box, e->data.data(), (e->w / 4) * 16, e->bytes);
    }
    next(ctx, dst, sub, box, data, rowPitch, depthPitch);
}

HRESULT STDMETHODCALLTYPE map_detour(ID3D11DeviceContext* ctx, ID3D11Resource* r, UINT sub, D3D11_MAP type, UINT flags,
                                     D3D11_MAPPED_SUBRESOURCE* out) {
    auto next = reinterpret_cast<MapFn>(g_map.next.load(std::memory_order_acquire));
    const HRESULT hr = next(ctx, r, sub, type, flags, out);
    D3D11_TEXTURE2D_DESC d{};
    if (SUCCEEDED(hr) && out && out->pData && sub == 0 && type != D3D11_MAP_READ && tex_desc(r, d) && size_known(d.Width, d.Height, d.Format)) {
        g_viaMap.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(g_pendMutex);
        if (g_pending.size() < 64) g_pending.push_back({r, out->pData, out->RowPitch, d.Width, d.Height, d.Format});
    }
    return hr;
}

void copy_rows(void* dst, UINT pitch, const Entry* e) {
    const uint32_t rowBytes = (e->w / 4) * 16;
    __try {
        for (uint32_t row = 0; row < e->h / 4; ++row)
            memcpy(static_cast<uint8_t*>(dst) + size_t(row) * pitch, e->data.data() + size_t(row) * rowBytes, rowBytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void STDMETHODCALLTYPE unmap_detour(ID3D11DeviceContext* ctx, ID3D11Resource* r, UINT sub) {
    auto next = reinterpret_cast<UnmapFn>(g_unmap.next.load(std::memory_order_acquire));
    if (sub == 0) {
        Pending p{};
        bool found = false;
        {
            std::lock_guard<std::mutex> lk(g_pendMutex);
            for (size_t i = 0; i < g_pending.size(); ++i)
                if (g_pending[i].res == r) { p = g_pending[i]; g_pending.erase(g_pending.begin() + i); found = true; break; }
        }
        if (found)
            if (Entry* e = match(p.w, p.h, p.fmt, p.data, p.pitch, "Map/Unmap")) copy_rows(p.data, p.pitch, e);
    }
    next(ctx, r, sub);
}

bool hook_slot(void** vt, int slot, void* detour, CtxHook& h, const char* name) {
    h.target = vt[slot];
    if (MH_CreateHook(h.target, detour, &h.orig) != MH_OK || MH_EnableHook(h.target) != MH_OK) {
        BVR_LOG("[texswap] %s hook FAILED", name);
        h.target = nullptr;
        return false;
    }
    h.next.store(h.orig, std::memory_order_release);
    return true;
}

void hook_game_context(ID3D11Device* dev) {
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if (!ctx) return;
    void** vt = *reinterpret_cast<void***>(ctx);
    const bool a = hook_slot(vt, 48, reinterpret_cast<void*>(&update_detour), g_update, "UpdateSubresource");
    const bool b = hook_slot(vt, 14, reinterpret_cast<void*>(&map_detour), g_map, "Map");
    const bool c = hook_slot(vt, 15, reinterpret_cast<void*>(&unmap_detour), g_unmap, "Unmap");
    ctx->Release();
    g_ctxHooked.store(a || b || c);
    BVR_LOG("[texswap] game's context hooked: UpdateSubresource %d, Map %d, Unmap %d", a, b, c);
}

HRESULT STDMETHODCALLTYPE create_detour(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* d, const D3D11_SUBRESOURCE_DATA* init,
                                        ID3D11Texture2D** out) {
    std::call_once(g_ctxOnce, [dev] { hook_game_context(dev); });
    if (d && size_known(d->Width, d->Height, d->Format)) {
        (init ? g_createInit : g_createEmpty).fetch_add(1, std::memory_order_relaxed);
        if (g_descLogs.fetch_add(1, std::memory_order_relaxed) < 4)
            BVR_LOG("[texswap] game creates %ux%u fmt %u: mips %u, usage %u, bind 0x%X, cpu 0x%X, misc 0x%X, data %s", d->Width, d->Height,
                    unsigned(d->Format), d->MipLevels, unsigned(d->Usage), d->BindFlags, d->CPUAccessFlags, d->MiscFlags, init ? "yes" : "no");
        if (init)
            if (Entry* e = match(d->Width, d->Height, d->Format, init[0].pSysMem, init[0].SysMemPitch, "CreateTexture2D")) {
                const UINT n = (d->MipLevels ? d->MipLevels : 1) * (d->ArraySize ? d->ArraySize : 1);
                std::vector<D3D11_SUBRESOURCE_DATA> copy(init, init + n);
                copy[0].pSysMem = e->data.data();
                copy[0].SysMemPitch = (e->w / 4) * 16;
                copy[0].SysMemSlicePitch = e->bytes;
                return g_origCreate(dev, d, copy.data(), out);
            }
    }
    return g_origCreate(dev, d, init, out);
}

bool load(const wchar_t* path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb") || !f) return false;
    char magic[8]; uint32_t count = 0;
    bool ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "BVRTXSW1", 8) && fread(&count, 4, 1, f) == 1 && count < 64;
    for (uint32_t i = 0; ok && i < count; ++i) {
        auto* e = new Entry;
        uint32_t hdr[4];
        ok = fread(hdr, 4, 4, f) == 4 && fread(&e->hash, 8, 1, f) == 1 && hdr[3] == (hdr[0] / 4) * (hdr[1] / 4) * 16 && hdr[3] <= (1u << 24);
        if (ok) {
            e->w = hdr[0]; e->h = hdr[1]; e->fmt = hdr[2]; e->bytes = hdr[3];
            e->data.resize(e->bytes);
            ok = fread(e->data.data(), 1, e->bytes, f) == e->bytes && fread(e->name, 1, 32, f) == 32;
        }
        if (ok) g_entries.push_back(e); else delete e;
    }
    fclose(f);
    return ok && !g_entries.empty();
}
} // namespace

bool install(const wchar_t* dataFile) {
    if (!load(dataFile)) { BVR_LOG("[texswap] no replacement textures (%ls) - the game's own pictures stay", dataFile); return false; }
    ID3D11Device* dev = nullptr;
    const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, nullptr)) || !dev) {
        BVR_LOG("[texswap] no throwaway device - pictures stay");
        return false;
    }
    void* createTarget = (*reinterpret_cast<void***>(dev))[5]; // ID3D11Device::CreateTexture2D
    dev->Release();
    if (MH_CreateHook(createTarget, reinterpret_cast<void*>(&create_detour), reinterpret_cast<void**>(&g_origCreate)) != MH_OK ||
        MH_QueueEnableHook(createTarget) != MH_OK || MH_ApplyQueued() != MH_OK) {
        BVR_LOG("[texswap] CreateTexture2D hook FAILED - pictures stay");
        return false;
    }
    BVR_LOG("[texswap] %u replacement textures loaded; CreateTexture2D %p hooked (context hooks follow at the game's first texture)",
            unsigned(g_entries.size()), createTarget);
    return true;
}

bool chain(int slot, void* gameTarget, void* detour, void** next) {
    CtxHook* h = slot == 48 ? &g_update : slot == 14 ? &g_map : slot == 15 ? &g_unmap : nullptr;
    if (!h || !h->target || h->target != gameTarget) return false;
    *next = h->orig;
    h->next.store(detour, std::memory_order_release);
    BVR_LOG("[texswap] frame inspector's slot %d chained after the texture swap", slot);
    return true;
}

void status_line(char* out, size_t n) {
    int k = snprintf(out, n, "texswap: context hooked %d | candidates %u (created with data %u / empty %u, uploads %u, maps %u)",
                     g_ctxHooked.load() ? 1 : 0, g_candidates.load(), g_createInit.load(), g_createEmpty.load(), g_viaUpdate.load(),
                     g_viaMap.load());
    for (Entry* e : g_entries)
        if (k > 0 && size_t(k) < n) k += snprintf(out + k, n - k, ", %s %u", e->name, e->hits.load());
}
} // namespace bvr::texture_swap
