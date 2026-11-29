// Camera motion blur for Assassin's Creed Syndicate and Unity, as a ReShade
// add-on. It blurs the finished TXAA frame, before the HUD is drawn.
//
// How it works:
//   1. These games have no motion vectors. Their TXAA pass is a full-screen
//      draw with a tiny marker pixel shader (it names "TXAA_PV" and binds no
//      resources of its own); the NVIDIA driver does the resolve when it sees
//      it. The draw reads the multisampled colour (t0), the depth (t1) and last
//      frame's result (t2), with a 256-byte constant buffer (b0), and writes the
//      new frame to render target 0.
//   2. At that draw the add-on notes the render target and the depth texture,
//      and copies the constant buffer, which holds last frame's camera.
//   3. At the next draw (or when a deferred command list closes) the frame is
//      copied, blurred along the camera's motion rebuilt from depth the way the
//      game's own TXAA shader does it, and copied back. Pixels that do not
//      match last frame where the camera says they were (the player's
//      character, other people, carriages) are kept out of the blur.
//   Characters (people and horses) are marked in the scene's stencil buffer.
//   They can be blurred like the world, kept sharp, or kept sharp only while
//   they move by themselves; the overlay finds which stencil bits mark them.
//   4. The TXAA draw of the next frame reads this frame's result as its
//      history. Before it does, the unblurred copy is put back, so the blur is
//      never fed back into the game's own filter.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <imgui.h>
#include <reshade.hpp>

#include <d3d11_1.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <flow.h>
#include <motionblur.h> // generated from shaders/motionblur.hlsl: motionblur_cs

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_set>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace reshade::api;

#ifndef ACMB_GAME
#define ACMB_GAME "Syndicate and Unity"
#endif
// The stencil bits that mark characters. Found in Syndicate; Unity may differ.
#ifndef ACMB_MASK_DEFAULT
#define ACMB_MASK_DEFAULT 0
#endif

extern "C" __declspec(dllexport) const char *NAME = "Motion Blur (" ACMB_GAME ")";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
    "Camera motion blur, drawn on the finished TXAA frame before the HUD.";

static const char *SECTION = "ACSVectorExperiment";

//----------------------------------------------------------------------------
// Settings

static const int SAMPLES = 32; // taps along each blur

struct settings
{
    std::atomic<bool> enabled{false};
    std::atomic<float> strength{0.5f}; // 0..1, share of the top setting
    std::atomic<float> scale{0.5f};    // 0..1, share of the top setting; multiplies the strength
    std::atomic<float> limit{0.02f};   // longest blur, fraction of the screen height: 1, 2 or 3%
    std::atomic<int> char_mode{1};     // 0 = blur like the world, 1 = the one the camera follows stays sharp,
                                       // 2 = all that move by themselves stay sharp, 3 = always sharp
    std::atomic<int> mask_bits{ACMB_MASK_DEFAULT}; // stencil bits that mark characters, 0 = no mask
    std::atomic<bool> show_mask{false}; // show where the mask is
    std::atomic<bool> debug{false};     // show the motion instead of the image
};
static settings g_settings;

static void load_settings()
{
    int enabled = 0, strength = 50, scale = 50, limit = 2, char_mode = 1, mask = ACMB_MASK_DEFAULT, show_mask = 0, debug = 0;
    reshade::get_config_value(nullptr, SECTION, "Enabled", enabled);
    reshade::get_config_value(nullptr, SECTION, "MotionBlurPercent", strength);
    reshade::get_config_value(nullptr, SECTION, "MotionScalePercent", scale);
    reshade::get_config_value(nullptr, SECTION, "MotionBlurLimit", limit);
    reshade::get_config_value(nullptr, SECTION, "CharacterMode", char_mode);
    reshade::get_config_value(nullptr, SECTION, "CharacterStencil", mask);
    reshade::get_config_value(nullptr, SECTION, "ShowMask", show_mask);
    reshade::get_config_value(nullptr, SECTION, "Debug", debug);
    g_settings.enabled = enabled != 0;
    g_settings.strength = float(std::clamp(strength, 0, 100)) / 100.0f;
    g_settings.scale = float(std::clamp(scale, 10, 100)) / 100.0f;
    g_settings.limit = float(std::clamp(limit, 1, 3)) / 100.0f;
    g_settings.char_mode = std::clamp(char_mode, 0, 3);
    g_settings.mask_bits = std::clamp(mask, 0, 255);
    g_settings.show_mask = show_mask != 0;
    g_settings.debug = debug != 0;
}

//----------------------------------------------------------------------------
// Log, next to the add-on. Small on purpose.

static FILE *g_log = nullptr;
static std::mutex g_log_mutex;
static int g_log_lines = 0;

static void mb_log(const char *fmt, ...)
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (!g_log || g_log_lines >= 300)
        return;
    ++g_log_lines;
    char text[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    fprintf(g_log, "%s\n", text);
    fflush(g_log);
}

static void open_log(HMODULE module)
{
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return;
    std::wstring p(path, n);
    const size_t dot = p.find_last_of(L'.');
    if (dot != std::wstring::npos)
        p.resize(dot);
    p += L".log";
    g_log = _wfopen(p.c_str(), L"w");
}

//----------------------------------------------------------------------------
// The TXAA marker pixel shaders, found when the game creates them.

static std::unordered_set<void *> g_taa_ps, g_vector_ps, g_tonemap_ps;
static uint32_t crc(const void* data,size_t n){uint32_t c=~0u;auto p=static_cast<const unsigned char*>(data);for(size_t i=0;i<n;++i){c^=p[i];for(int j=0;j<8;++j)c=(c>>1)^(0xEDB88320u&(0u-(c&1u)));}return ~c;}
static std::shared_mutex g_taa_mutex;
static bool is_vector_ps(void* p){std::shared_lock<std::shared_mutex> lock(g_taa_mutex);return g_vector_ps.count(p)!=0;}
static unsigned g_taa_found = 0;

static bool is_taa_ps(void *ps)
{
    std::shared_lock<std::shared_mutex> lock(g_taa_mutex);
    return g_taa_ps.count(ps) != 0;
}

static bool contains(const void *data, size_t size, const char *needle)
{
    const size_t n = strlen(needle);
    if (size < n)
        return false;
    const char *p = static_cast<const char *>(data);
    return std::search(p, p + size, needle, needle + n) != p + size;
}

static void on_init_pipeline(device *dev, pipeline_layout, uint32_t count, const pipeline_subobject *subobjects,
                             pipeline pipe)
{
    if (dev->get_api() != device_api::d3d11 || pipe.handle == 0)
        return;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (subobjects[i].type != pipeline_subobject_type::pixel_shader || subobjects[i].count == 0)
            continue;
        const shader_desc *desc = static_cast<const shader_desc *>(subobjects[i].data);
        if(desc&&desc->code&&desc->code_size==7664&&crc(desc->code,desc->code_size)==0xCCAC4BDD){std::unique_lock<std::shared_mutex> lock(g_taa_mutex);g_tonemap_ps.insert(reinterpret_cast<void*>(pipe.handle));mb_log("Tone-map candidate detected");}
        if(desc&&desc->code&&((desc->code_size==676&&crc(desc->code,desc->code_size)==0x5BB5BF0A)||(desc->code_size==2724&&(crc(desc->code,desc->code_size)==0x01FF6051||crc(desc->code,desc->code_size)==0xD263AFB1||crc(desc->code,desc->code_size)==0xC4DCA4EC)))){std::unique_lock<std::shared_mutex> lock(g_taa_mutex);g_vector_ps.insert(reinterpret_cast<void*>(pipe.handle));mb_log("Extraction shader detected");}
        if (!desc || !desc->code || desc->code_size == 0 || !contains(desc->code, desc->code_size, "TXAA_PV"))
            continue;

        // The marker shaders bind nothing of their own; the real TXAA shaders
        // (the software path) bind textures and a constant buffer.
        bool marker = desc->code_size < 1000;
        ComPtr<ID3D11ShaderReflection> refl;
        if (SUCCEEDED(D3DReflect(desc->code, desc->code_size, __uuidof(ID3D11ShaderReflection),
                                 reinterpret_cast<void **>(refl.GetAddressOf()))) &&
            refl)
        {
            D3D11_SHADER_DESC sd = {};
            if (SUCCEEDED(refl->GetDesc(&sd)))
                marker = sd.BoundResources == 0;
        }
        if (!marker)
            continue;

        {
            std::unique_lock<std::shared_mutex> lock(g_taa_mutex);
            g_taa_ps.insert(reinterpret_cast<void *>(pipe.handle));
            ++g_taa_found;
        }
        mb_log("TXAA marker shader %p, %zu bytes", reinterpret_cast<void *>(pipe.handle), desc->code_size);
    }
}

static void on_destroy_pipeline(device *, pipeline pipe)
{
    std::unique_lock<std::shared_mutex> lock(g_taa_mutex);
    g_taa_ps.erase(reinterpret_cast<void *>(pipe.handle));g_vector_ps.erase(reinterpret_cast<void *>(pipe.handle));g_tonemap_ps.erase(reinterpret_cast<void *>(pipe.handle));
}

//----------------------------------------------------------------------------
// Direct3D 11 objects

static std::mutex g_state_mutex; // the add-on's own state; draws can come from several threads

static ComPtr<ID3D11Device> g_dev;
static ComPtr<ID3D11ComputeShader> g_cs;
static ComPtr<ID3D11Buffer> g_cb;
static ComPtr<ID3D11SamplerState> g_sampler;
static ComPtr<ID3D11Texture2D> g_src, g_dst;
static ComPtr<ID3D11ShaderResourceView> g_src_srv;
static ComPtr<ID3D11UnorderedAccessView> g_dst_uav;
static UINT g_width = 0, g_height = 0;
static DXGI_FORMAT g_tex_format = DXGI_FORMAT_UNKNOWN, g_view_format = DXGI_FORMAT_UNKNOWN;
static bool g_unsupported = false;

// A copy of the TXAA constant buffer (b0, 256 bytes), made at the TXAA draw.
static const UINT CB_BYTES = 256;
static ComPtr<ID3D11Buffer> g_cbcopy;
static bool g_cb_ok = false;

// What the TXAA draw gave us.
static ComPtr<ID3D11Texture2D> g_target;
static ComPtr<ID3D11ShaderResourceView> g_depth, g_history;
static ComPtr<ID3D11Texture2D> g_last_blurred; // the texture blurred last time, to put its original back

// The scene's multisampled depth-stencil, found by looking at what the game
// draws with. The candidate seen most often is the scene's.
struct ds_candidate
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> stencil;
    unsigned seen = 0;
};
static std::vector<ds_candidate> g_ds;
static ComPtr<ID3D11ShaderResourceView> g_stencil; // the stencil plane chosen at the TXAA draw
static unsigned g_draw_count = 0;
static DXGI_FORMAT g_target_view_format = DXGI_FORMAT_UNKNOWN;
static bool g_pending = false;
static ComPtr<ID3D11Texture2D> vector_copy,vector_pending;
static ComPtr<ID3D11ShaderResourceView> vector_srv;
static ID3D11DeviceContext* vector_ctx=nullptr;
static unsigned vector_count=0,vector_frame=~0u;
static int decode_mode=0;
static bool independent=true;
static thread_local bool inside_native=false;
static unsigned tone_draws=0, tone_skips=0;
static ComPtr<ID3D11ShaderResourceView> tone_srv;
static int rejection=60,near_protection=0;
static bool flow_enabled=true,flow_debug=false;
static int flow_strength=85,flow_radius=16;
static bool flow_sign=false;
static ComPtr<ID3D11ComputeShader> flow_cs;
static ComPtr<ID3D11Texture2D> flow_history,flow_field;
static ComPtr<ID3D11ShaderResourceView> flow_history_srv,flow_srv;
static ComPtr<ID3D11UnorderedAccessView> flow_uav;
static unsigned flow_frame=~0u,flow_runs=0,flow_resets=0;
static bool flow_ready=false;
static void reset_flow(){flow_history_srv.Reset();flow_srv.Reset();flow_uav.Reset();flow_history.Reset();flow_field.Reset();flow_frame=~0u;flow_ready=false;}
static bool reverse_depth=false;
static ID3D11DeviceContext *g_pending_ctx = nullptr; // the context the TXAA draw was on

struct statistics
{
    unsigned draws_immediate = 0, draws_deferred = 0, taa_draws = 0, blurs = 0;
    unsigned no_render_target = 0, no_depth = 0, not_2d = 0;
};
static statistics g_stats;
static unsigned g_frame = 0;

static DXGI_FORMAT strip_srgb(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8X8_UNORM;
    default: return f;
    }
}

// A typed format for a view of a texture the game may have made typeless.
static DXGI_FORMAT typed_format(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    default: return strip_srgb(f);
    }
}

static void release_resources()
{
    g_pending = false;
    reset_flow();flow_cs.Reset();
    tone_srv.Reset();vector_copy.Reset();vector_pending.Reset();vector_srv.Reset();vector_ctx=nullptr;vector_frame=~0u;
    g_pending_ctx = nullptr;
    g_target.Reset();
    g_depth.Reset();
    g_history.Reset();
    g_last_blurred.Reset();
    g_ds.clear();
    g_stencil.Reset();
    g_cbcopy.Reset();
    g_cb_ok = false;
    g_src_srv.Reset();
    g_dst_uav.Reset();
    g_src.Reset();
    g_dst.Reset();
    g_cs.Reset();
    g_cb.Reset();
    g_sampler.Reset();
    g_dev.Reset();
    g_width = g_height = 0;
    g_tex_format = g_view_format = DXGI_FORMAT_UNKNOWN;
    g_unsupported = false;
}

// Only a change of device drops what was captured; the first call just notes
// the device.
static void note_device(ID3D11Device *dev)
{
    if (g_dev.Get() != dev)
    {
        if (g_dev)
            release_resources();
        g_dev = dev;
    }
}

static bool ensure_resources(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC &desc, DXGI_FORMAT view_format)
{
    if (g_unsupported)
        return false;
    note_device(dev);

    if (!g_cs)
    {
        if (FAILED(dev->CreateComputeShader(motionblur_cs, sizeof(motionblur_cs), nullptr, g_cs.GetAddressOf())))
        {
            mb_log("could not create the compute shader");
            g_unsupported = true;
            return false;
        }
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = 64;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, g_cb.GetAddressOf())) ||
            FAILED(dev->CreateSamplerState(&sd, g_sampler.GetAddressOf())))
        {
            mb_log("could not create the constant buffer or sampler");
            g_unsupported = true;
            return false;
        }
    }

    if (g_src && g_width == desc.Width && g_height == desc.Height && g_tex_format == desc.Format &&
        g_view_format == view_format)
        return true;

    reset_flow();tone_srv.Reset();g_src_srv.Reset();
    g_dst_uav.Reset();
    g_src.Reset();
    g_dst.Reset();

    if (desc.ArraySize != 1 || desc.MipLevels != 1 || desc.SampleDesc.Count != 1)
    {
        mb_log("the frame texture is an array, has mips or is multisampled (%u/%u/%u), not supported", desc.ArraySize,
               desc.MipLevels, desc.SampleDesc.Count);
        g_unsupported = true;
        return false;
    }

    D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs2 = {};
    fs2.InFormat = view_format;
    if (FAILED(dev->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &fs2, sizeof(fs2))) ||
        !(fs2.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE))
    {
        mb_log("format %u cannot be written by a compute shader on this GPU", unsigned(view_format));
        g_unsupported = true;
        return false;
    }

    D3D11_TEXTURE2D_DESC td = desc;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.CPUAccessFlags = 0;
    td.MiscFlags = 0;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_TEXTURE2D_DESC ud = td;
    ud.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;

    D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = view_format;
    srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1;
    D3D11_UNORDERED_ACCESS_VIEW_DESC uav = {};
    uav.Format = view_format;
    uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, g_src.GetAddressOf())) ||
        FAILED(dev->CreateTexture2D(&ud, nullptr, g_dst.GetAddressOf())) ||
        FAILED(dev->CreateShaderResourceView(g_src.Get(), &srv, g_src_srv.GetAddressOf())) ||
        FAILED(dev->CreateUnorderedAccessView(g_dst.Get(), &uav, g_dst_uav.GetAddressOf())))
    {
        mb_log("could not create the working textures (%ux%u, format %u)", desc.Width, desc.Height,
               unsigned(desc.Format));
        g_src_srv.Reset();
        g_dst_uav.Reset();
        g_src.Reset();
        g_dst.Reset();
        g_unsupported = true;
        return false;
    }

    g_width = desc.Width;
    g_height = desc.Height;
    g_tex_format = desc.Format;
    g_view_format = view_format;
    mb_log("working textures ready: %ux%u, texture format %u, view format %u", g_width, g_height,
           unsigned(g_tex_format), unsigned(g_view_format));
    return true;
}

//----------------------------------------------------------------------------
// The scene's stencil

// Looks at the depth-stencil bound now. A multisampled one of screen size with
// a stencil plane we can read is a candidate for the scene's.
static void capture_vector(ID3D11DeviceContext* ctx){
 ComPtr<ID3D11RenderTargetView> rt;ctx->OMGetRenderTargets(1,rt.GetAddressOf(),nullptr);
 if(!rt)return;ComPtr<ID3D11Resource> res;rt->GetResource(res.GetAddressOf());ComPtr<ID3D11Texture2D> tex;if(FAILED(res.As(&tex)))return;
 D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);
 if(td.Format!=DXGI_FORMAT_R10G10B10A2_UNORM||td.SampleDesc.Count!=1||td.ArraySize!=1||td.MipLevels!=1||td.Width<640||td.Height<360)return;
 vector_pending=tex;vector_ctx=ctx;
 ComPtr<ID3D11ShaderResourceView> depth;ctx->PSGetShaderResources(0,1,depth.GetAddressOf());g_depth=depth;
}
static void finish_vector(ID3D11DeviceContext* ctx){
 if(vector_ctx!=ctx||!vector_pending)return;
 auto tex=vector_pending;vector_pending.Reset();vector_ctx=nullptr;
 D3D11_TEXTURE2D_DESC td{},old{};tex->GetDesc(&td);if(vector_copy)vector_copy->GetDesc(&old);
 ComPtr<ID3D11Device> dev;ctx->GetDevice(dev.GetAddressOf());note_device(dev.Get());
 if(!vector_copy||td.Width!=old.Width||td.Height!=old.Height){
  vector_copy.Reset();vector_srv.Reset();td.BindFlags=D3D11_BIND_SHADER_RESOURCE;td.Usage=D3D11_USAGE_DEFAULT;td.MiscFlags=td.CPUAccessFlags=0;
  if(FAILED(dev->CreateTexture2D(&td,nullptr,vector_copy.GetAddressOf()))||FAILED(dev->CreateShaderResourceView(vector_copy.Get(),nullptr,vector_srv.GetAddressOf()))){vector_copy.Reset();return;}
 }
 ctx->CopyResource(vector_copy.Get(),tex.Get());vector_frame=g_frame;if(++vector_count==1)mb_log("First extraction copied %ux%u",td.Width,td.Height);
}
//----------------------------------------------------------------------------
// The TXAA draw: note what it wrote and what it read.

// Copies the TXAA constant buffer. The copy is recorded in the command stream
// at the TXAA draw, so it holds what the game had there at that moment.
static void capture_constants(ID3D11DeviceContext *ctx)
{
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(dev.GetAddressOf());
    note_device(dev.Get());
    if (!g_cbcopy)
    {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = CB_BYTES;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, g_cbcopy.GetAddressOf())))
        {
            mb_log("could not create the constant buffer copy");
            g_cb_ok = false;
            return;
        }
    }
    ComPtr<ID3D11DeviceContext1> ctx1;
    if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(ctx1.GetAddressOf()))))
    {
        if (g_stats.taa_draws == 1)
            mb_log("no ID3D11DeviceContext1, cannot copy the constant buffer");
        g_cb_ok = false;
        return;
    }
    ComPtr<ID3D11Buffer> buf;
    UINT first = 0, num = 0;
    ctx1->PSGetConstantBuffers1(0, 1, buf.GetAddressOf(), &first, &num);
    bool ok = false;
    if (buf)
    {
        D3D11_BUFFER_DESC bd = {};
        buf->GetDesc(&bd);
        const UINT offset = first * 16;
        if (offset + CB_BYTES <= bd.ByteWidth)
        {
            D3D11_BOX box = {offset, 0, 0, offset + CB_BYTES, 1, 1};
            ctx->CopySubresourceRegion(g_cbcopy.Get(), 0, 0, 0, 0, buf.Get(), 0, &box);
            ok = true;
        }
    }
    if (ok != g_cb_ok && g_stats.taa_draws <= 3)
        mb_log("TXAA constant buffer: %s", ok ? "copied" : "not available");
    g_cb_ok = ok;
}

static void capture(ID3D11DeviceContext *ctx)
{
    ComPtr<ID3D11RenderTargetView> rtv;
    ctx->OMGetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    if (!rtv)
    {
        ++g_stats.no_render_target;
        return;
    }
    ComPtr<ID3D11Resource> res;
    rtv->GetResource(res.GetAddressOf());
    ComPtr<ID3D11Texture2D> tex;
    if (!res || FAILED(res.As(&tex)))
    {
        ++g_stats.not_2d;
        return;
    }
    ComPtr<ID3D11ShaderResourceView> depth;
    ctx->PSGetShaderResources(1, 1, depth.GetAddressOf());
    if (!depth)
    {
        ++g_stats.no_depth;
        return;
    }

    ComPtr<ID3D11ShaderResourceView> history;
    ctx->PSGetShaderResources(2, 1, history.GetAddressOf());

    // This draw reads last frame's result as its history. If that is the texture
    // blurred last time, put the unblurred picture back first, so the blur is
    // not fed into the game's own filter.
    if (history && g_last_blurred && g_src)
    {
        ComPtr<ID3D11Resource> hres;
        history->GetResource(hres.GetAddressOf());
        if (hres.Get() == static_cast<ID3D11Resource *>(g_last_blurred.Get()))
        {
            ctx->CopyResource(hres.Get(), g_src.Get());
            if (g_stats.taa_draws < 3)
                mb_log("history restored to the unblurred picture");
        }
    }

    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rtv->GetDesc(&rd);
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);

    g_stencil.Reset();
    unsigned best = 0;
    for (const ds_candidate &c : g_ds)
    {
        if (c.seen > best)
        {
            best = c.seen;
            g_stencil = c.stencil;
        }
    }

    g_target = tex;
    g_depth = depth;
    g_history = history;
    g_target_view_format = typed_format(rd.Format != DXGI_FORMAT_UNKNOWN ? rd.Format : td.Format);
    ++g_stats.taa_draws;
    // No camera constants required for this experiment.
    g_pending = true;
    g_pending_ctx = ctx;

    if (g_stats.taa_draws <= 3)
    {
        ComPtr<ID3D11Resource> dres;
        depth->GetResource(dres.GetAddressOf());
        ComPtr<ID3D11Texture2D> dtex;
        D3D11_TEXTURE2D_DESC dd = {};
        if (dres && SUCCEEDED(dres.As(&dtex)))
            dtex->GetDesc(&dd);
        mb_log("TXAA draw #%u (%s context): frame %ux%u format %u (view %u), depth %ux%u format %u", g_stats.taa_draws,
               ctx->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE ? "immediate" : "deferred", td.Width, td.Height,
               unsigned(td.Format), unsigned(g_target_view_format), dd.Width, dd.Height, unsigned(dd.Format));
    }
}

//----------------------------------------------------------------------------
// The blur

static bool ensure_flow(ID3D11Device* dev,const D3D11_TEXTURE2D_DESC& desc){
 if(!flow_cs&&FAILED(dev->CreateComputeShader(flow_cs_code,sizeof(flow_cs_code),nullptr,flow_cs.GetAddressOf())))return false;
 if(flow_history&&flow_field&&flow_history_srv&&flow_srv&&flow_uav)return true;
 reset_flow();
 D3D11_TEXTURE2D_DESC td=desc;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;td.CPUAccessFlags=td.MiscFlags=0;
 D3D11_TEXTURE2D_DESC fd=td;fd.Width=(td.Width+7)/8;fd.Height=(td.Height+7)/8;fd.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;fd.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
 if(FAILED(dev->CreateTexture2D(&td,nullptr,flow_history.GetAddressOf()))||FAILED(dev->CreateShaderResourceView(flow_history.Get(),nullptr,flow_history_srv.GetAddressOf()))||FAILED(dev->CreateTexture2D(&fd,nullptr,flow_field.GetAddressOf()))||FAILED(dev->CreateShaderResourceView(flow_field.Get(),nullptr,flow_srv.GetAddressOf()))||FAILED(dev->CreateUnorderedAccessView(flow_field.Get(),nullptr,flow_uav.GetAddressOf()))){reset_flow();return false;}
 return true;
}

static void blur_texture(ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, DXGI_FORMAT view_format, bool substitute=false)
{
    if (!tex || !vector_srv || vector_frame!=g_frame)
        return;
    const bool debug = g_settings.debug;
    // The shutter: the two sliders, each a share of the top setting (1.0).
    const float strength = g_settings.strength * g_settings.scale;
    if (strength <= 0.0f && !debug)
        return;

    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(dev.GetAddressOf());
    D3D11_TEXTURE2D_DESC desc = {};
    tex->GetDesc(&desc);
    if (!ensure_resources(dev.Get(), desc, view_format) || !g_cs)
        return;
    // A change of device can drop everything.
    if (!vector_srv || vector_frame!=g_frame)
        return;
    D3D11_TEXTURE2D_DESC vd{};vector_copy->GetDesc(&vd);if(vd.Width!=desc.Width||vd.Height!=desc.Height)return;
    // Telling the player from the others needs last frame's picture; without
    // it characters stay sharp.
    int char_mode = g_settings.char_mode;
    if ((char_mode == 1 || char_mode == 2) && !g_history)
        char_mode = 3;
    const bool history_needed = char_mode == 1 || char_mode == 2;

    bool depth_ok=false;
    if(g_depth){D3D11_SHADER_RESOURCE_VIEW_DESC sv{};g_depth->GetDesc(&sv);ComPtr<ID3D11Resource> dr;g_depth->GetResource(dr.GetAddressOf());ComPtr<ID3D11Texture2D> dt;if(dr&&SUCCEEDED(dr.As(&dt))){D3D11_TEXTURE2D_DESC dd{};dt->GetDesc(&dd);depth_ok=sv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D&&sv.Format==DXGI_FORMAT_R32_FLOAT&&dd.Width==desc.Width&&dd.Height==desc.Height&&dd.SampleDesc.Count==1;}}
    // Constants first, so that nothing is saved before a failure could leave.
    const bool use_flow=substitute&&flow_enabled&&decode_mode==0&&ensure_flow(dev.Get(),desc);
    const bool flow_valid=use_flow&&flow_frame!=~0u&&flow_frame+1==g_frame;
    const float constants[16] = {strength,
                                g_settings.limit.load(),
                                float(SAMPLES),
                                float(g_frame % 64),
                                debug ? 1.0f : 0.0f,
                                float(decode_mode),
                                0.0f,
                                0.0f,
                                rejection*.01f,
                                near_protection*.01f,
                                depth_ok?1.f:0.f,
                                reverse_depth?1.f:0.f,
                                flow_valid?flow_strength*.01f:0.f,
                                float(flow_radius),
                                flow_debug?1.f:0.f,
                                flow_sign? -1.f:1.f};
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
    {
        if (g_stats.blurs == 0)
            mb_log("could not update the constant buffer");
        return;
    }
    memcpy(mapped.pData, constants, sizeof(constants));
    ctx->Unmap(g_cb.Get(), 0);

    // Save what the compute stage has bound; the game's own state must come
    // back untouched.
    ComPtr<ID3D11ComputeShader> old_cs;
    ctx->CSGetShader(old_cs.GetAddressOf(), nullptr, nullptr);
    ID3D11ShaderResourceView *old_srv[5] = {};
    ctx->CSGetShaderResources(0, 5, old_srv);
    ID3D11UnorderedAccessView *old_uav = nullptr;
    ctx->CSGetUnorderedAccessViews(0, 1, &old_uav);
    ID3D11Buffer *old_cb[2] = {};
    ctx->CSGetConstantBuffers(0, 2, old_cb);
    ID3D11SamplerState *old_smp = nullptr;
    ctx->CSGetSamplers(0, 1, &old_smp);

    ctx->CopyResource(g_src.Get(), tex);

    if(flow_valid){
        ID3D11ShaderResourceView* inputs[5]={g_src_srv.Get(),vector_srv.Get(),nullptr,flow_history_srv.Get(),nullptr};
        ID3D11UnorderedAccessView* dst=flow_uav.Get();ID3D11Buffer* cb=g_cb.Get();ID3D11SamplerState* samp=g_sampler.Get();
        const UINT preserve=0xffffffffu;
        ctx->CSSetShader(flow_cs.Get(),nullptr,0);ctx->CSSetShaderResources(0,5,inputs);ctx->CSSetUnorderedAccessViews(0,1,&dst,&preserve);ctx->CSSetConstantBuffers(0,1,&cb);ctx->CSSetSamplers(0,1,&samp);
        ctx->Dispatch(((desc.Width+7)/8+7)/8,((desc.Height+7)/8+7)/8,1);
        ID3D11UnorderedAccessView* nil=nullptr;ctx->CSSetUnorderedAccessViews(0,1,&nil,&preserve);++flow_runs;
    }else if(use_flow)++flow_resets;
    ID3D11ShaderResourceView *srvs[5] = {g_src_srv.Get(), vector_srv.Get(), depth_ok?g_depth.Get():nullptr, nullptr,flow_valid?flow_srv.Get():nullptr};
    ID3D11UnorderedAccessView *uav = g_dst_uav.Get();
    ID3D11Buffer *cbs[2] = {g_cb.Get(), g_cbcopy.Get()};
    ID3D11SamplerState *smp = g_sampler.Get();
    const UINT keep = 0xFFFFFFFF;
    ctx->CSSetShader(g_cs.Get(), nullptr, 0);
    ctx->CSSetShaderResources(0, 5, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, &uav, &keep);
    ctx->CSSetConstantBuffers(0, 2, cbs);
    ctx->CSSetSamplers(0, 1, &smp);
    ctx->Dispatch((desc.Width + 7) / 8, (desc.Height + 7) / 8, 1);

    ctx->CSSetShader(old_cs.Get(), nullptr, 0);
    ctx->CSSetShaderResources(0, 5, old_srv);
    ctx->CSSetUnorderedAccessViews(0, 1, &old_uav, &keep);
    ctx->CSSetConstantBuffers(0, 2, old_cb);
    ctx->CSSetSamplers(0, 1, &old_smp);
    for (ID3D11ShaderResourceView *s : old_srv)
        if (s)
            s->Release();
    if (old_uav)
        old_uav->Release();
    for (ID3D11Buffer *b : old_cb)
        if (b)
            b->Release();
    if (old_smp)
        old_smp->Release();

    if(use_flow){ctx->CopyResource(flow_history.Get(),g_src.Get());flow_frame=g_frame;}else flow_frame=~0u;
    if(!substitute){ctx->CopyResource(tex, g_dst.Get());g_last_blurred = tex;}

    if (++g_stats.blurs == 1)
        mb_log("first blur ran (shutter %d%%, limit %d%%, stencil %s)", int(std::lround(strength * 100.0f)),
               int(std::lround(g_settings.limit * 100.0f)), g_stencil ? "found" : "not found yet");
}

//----------------------------------------------------------------------------
// Events

static bool d3d11_context(command_list *cmd, ID3D11DeviceContext **out)
{
    if (cmd->get_device()->get_api() != device_api::d3d11)
        return false;
    *out = reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native());
    return *out != nullptr;
}

static void process(command_list *cmd)
{
    ID3D11DeviceContext *ctx = nullptr;
    if (inside_native || !g_settings.enabled || !d3d11_context(cmd, &ctx))
        return;

    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (ctx->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
        ++g_stats.draws_immediate;
    else
        ++g_stats.draws_deferred;

    finish_vector(ctx);

    // The draw after a TXAA draw on the same context: the frame is finished
    // and untouched.
    if (g_pending && g_pending_ctx == ctx)
    {
        g_pending = false;
        g_pending_ctx = nullptr;
        blur_texture(ctx, g_target.Get(), g_target_view_format);
    }

    ComPtr<ID3D11PixelShader> ps;
    ctx->PSGetShader(ps.GetAddressOf(), nullptr, nullptr);
    if(ps&&is_vector_ps(ps.Get()))capture_vector(ctx);
    if (!independent && ps && is_taa_ps(ps.Get()))
        capture(ctx);
}

// A deferred context can end right after its TXAA draw, with no later draw to
// trigger the blur. Do it as the list closes.
static void on_close_command_list(command_list *cmd)
{
    ID3D11DeviceContext *ctx = nullptr;
    if (!g_settings.enabled || !d3d11_context(cmd, &ctx))
        return;
    std::lock_guard<std::mutex> lock(g_state_mutex);
    finish_vector(ctx);
    if (g_pending && g_pending_ctx == ctx)
    {
        g_pending = false;
        g_pending_ctx = nullptr;
        blur_texture(ctx, g_target.Get(), g_target_view_format);
    }
}

template<class F> static bool tone_draw(command_list* cmd,F issue){
 if(inside_native)return false;
 process(cmd);
 if(!independent||!g_settings.enabled)return false;
 ID3D11DeviceContext* ctx=nullptr;if(!d3d11_context(cmd,&ctx)||ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
 ComPtr<ID3D11PixelShader> ps;ctx->PSGetShader(ps.GetAddressOf(),nullptr,nullptr);
 {std::shared_lock<std::shared_mutex> l(g_taa_mutex);if(!ps||!g_tonemap_ps.count(ps.Get()))return false;}
 std::lock_guard<std::mutex> lock(g_state_mutex);
 if(!vector_srv||vector_frame!=g_frame){++tone_skips;return false;}
 if(flow_enabled&&flow_frame==g_frame)return false;
 ComPtr<ID3D11ShaderResourceView> original;ctx->PSGetShaderResources(0,1,original.GetAddressOf());
 if(!original)return false;
 D3D11_SHADER_RESOURCE_VIEW_DESC sv{};original->GetDesc(&sv);
 ComPtr<ID3D11Resource> res;original->GetResource(res.GetAddressOf());ComPtr<ID3D11Texture2D> tex;
 if(!res||FAILED(res.As(&tex)))return false;
 D3D11_TEXTURE2D_DESC td{},vd{};tex->GetDesc(&td);vector_copy->GetDesc(&vd);
 if(sv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D||sv.Texture2D.MostDetailedMip!=0||td.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||td.SampleDesc.Count!=1||td.Width!=vd.Width||td.Height!=vd.Height){++tone_skips;return false;}
 // Require idle compute stage, avoid clobbering unrelated UAVs or class instances.
 ComPtr<ID3D11ComputeShader> busy;ctx->CSGetShader(busy.GetAddressOf(),nullptr,nullptr);
 ComPtr<ID3D11UnorderedAccessView> u;ctx->CSGetUnorderedAccessViews(0,1,u.GetAddressOf());
 if(busy||u){++tone_skips;return false;}
 unsigned before=g_stats.blurs;inside_native=true;
 blur_texture(ctx,tex.Get(),sv.Format,true);
 if(g_stats.blurs==before){inside_native=false;++tone_skips;return false;}
 ComPtr<ID3D11Device> dev;ctx->GetDevice(dev.GetAddressOf());
 if(!tone_srv&&FAILED(dev->CreateShaderResourceView(g_dst.Get(),nullptr,tone_srv.GetAddressOf()))){inside_native=false;++tone_skips;return false;}
 ID3D11ShaderResourceView* replacement=tone_srv.Get();ctx->PSSetShaderResources(0,1,&replacement);
 issue(ctx);
 ID3D11ShaderResourceView* restore=original.Get();ctx->PSSetShaderResources(0,1,&restore);
 inside_native=false;
 if(++tone_draws==1)mb_log("First independent tone-map input substitution");
 return true;
}
static bool on_draw(command_list *cmd,uint32_t v,uint32_t n,uint32_t f,uint32_t i){
 if(v==0xffffffffu){process(cmd);return false;}
 return tone_draw(cmd,[&](ID3D11DeviceContext* ctx){ctx->DrawInstanced(v,n,f,i);});
}
static bool on_draw_indexed(command_list *cmd,uint32_t v,uint32_t n,uint32_t f,int32_t b,uint32_t i){
 return tone_draw(cmd,[&](ID3D11DeviceContext* ctx){ctx->DrawIndexedInstanced(v,n,f,b,i);});
}

static bool on_draw_indirect(command_list *cmd, indirect_command, resource, uint64_t, uint32_t, uint32_t)
{
    process(cmd);
    return false;
}

static bool on_dispatch(command_list *cmd, uint32_t, uint32_t, uint32_t)
{
    process(cmd);
    return false;
}

static void on_init_device(device *dev)
{
    if (dev->get_api() == device_api::d3d11)
        mb_log("Direct3D 11 device %p created", reinterpret_cast<void *>(dev->get_native()));
}

static void on_destroy_device(device *dev)
{
    // Other Direct3D 11 devices may come and go. Only our own resources, made
    // on one device, go with it.
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (dev->get_api() == device_api::d3d11 && g_dev && reinterpret_cast<void *>(dev->get_native()) == g_dev.Get())
    {
        mb_log("the device our resources were made on was destroyed");
        release_resources();
    }
}

static void on_init_effect_runtime(effect_runtime *)
{
    load_settings();
    mb_log("settings: %s, motion blur %d%%, scale %d%%, longest blur %d%%, characters %d, character stencil %d, debug %d",
           g_settings.enabled ? "on" : "off", int(std::lround(g_settings.strength * 100.0f)),
           int(std::lround(g_settings.scale * 100.0f)), int(std::lround(g_settings.limit * 100.0f)),
           g_settings.char_mode.load(), g_settings.mask_bits.load(), g_settings.debug ? 1 : 0);
}

static void on_present(effect_runtime *)
{
    std::lock_guard<std::mutex> lock(g_state_mutex);
    ++g_frame;
    vector_pending.Reset();vector_ctx=nullptr;
    g_pending = false; // nothing carries over from one frame to the next
    g_pending_ctx = nullptr;
    if(g_frame==300||g_frame==1800||g_frame%7200==0)mb_log("Flow passes %u, history seeds %u, tone substitutions %u, skips %u",flow_runs,flow_resets,tone_draws,tone_skips);
    if (g_frame == 300 || g_frame == 1800 || g_frame % 7200 == 0)
        mb_log("frame %u: %u TXAA shaders known, draws seen: %u immediate, %u deferred; TXAA draws %u, blurs %u; "
               "constant buffer %s; TXAA draw skipped: no render target %u, no depth %u, not a 2D texture %u",
               g_frame, g_taa_found, g_stats.draws_immediate, g_stats.draws_deferred, g_stats.taa_draws,
               g_stats.blurs, g_cb_ok ? "ok" : "missing", g_stats.no_render_target, g_stats.no_depth, g_stats.not_2d);
}

//----------------------------------------------------------------------------
// The overlay window

static void draw_window(effect_runtime *)
{
    bool enabled = g_settings.enabled;
    if (ImGui::Checkbox("Enabled", &enabled))
    {
        g_settings.enabled = enabled;
        reshade::set_config_value(nullptr, SECTION, "Enabled", enabled ? 1 : 0);
    }

    int blur = int(std::lround(g_settings.strength * 100.0f));
    if (ImGui::SliderInt("Motion blur", &blur, 0, 100, "%d%%"))
    {
        g_settings.strength = float(blur) / 100.0f;
        reshade::set_config_value(nullptr, SECTION, "MotionBlurPercent", blur);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Blurs along the camera's motion, on the finished frame before the HUD. "
                          "0 switches it off.");

    int scale = int(std::lround(g_settings.scale * 100.0f));
    if (ImGui::SliderInt("Overall scale", &scale, 10, 100, "%d%%"))
    {
        g_settings.scale = float(scale) / 100.0f;
        reshade::set_config_value(nullptr, SECTION, "MotionScalePercent", scale);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Multiplies the Motion blur slider.");

    int limit = std::clamp(int(std::lround(g_settings.limit * 100.0f)), 1, 3) - 1;
    if (ImGui::Combo("Longest blur", &limit, "Low\0Medium\0High\0"))
    {
        g_settings.limit = float(limit + 1) / 100.0f;
        reshade::set_config_value(nullptr, SECTION, "MotionBlurLimit", limit + 1);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The longest streak a fast camera turn can make, as a share of the screen height. "
                          "Higher settings smear more.");

    ImGui::Checkbox("Independent tone-map path",&independent);
    ImGui::Text("Tone-map substitutions: %u | skips: %u",tone_draws,tone_skips);
    ImGui::Combo("Velocity decoding (experimental)",&decode_mode,"Signed square\0Linear RG\0Raw channels\0");
    ImGui::Checkbox("Optical flow correction (experimental)",&flow_enabled);
    ImGui::SliderInt("Flow correction strength",&flow_strength,0,100,"%d%%");
    ImGui::SliderInt("Flow search radius",&flow_radius,4,32,"%d px");
    ImGui::Checkbox("Reverse camera prediction",&flow_sign); // bool-compatible below
    ImGui::Checkbox("Flow confidence debug",&flow_debug);
    ImGui::Text("Flow passes: %u | history seeds: %u",flow_runs,flow_resets);
    ImGui::SliderInt("Motion rejection",&rejection,0,100,"%d%%");
    ImGui::SliderInt("Near-surface protection",&near_protection,0,100,"%d%%");
    ImGui::Checkbox("Reverse depth (if needed)",&reverse_depth);
    ImGui::Text("Extraction copies: %u",vector_count);
    bool debug = g_settings.debug;
    if (ImGui::Checkbox("Show motion (debug)", &debug))
    {
        g_settings.debug = debug;
        reshade::set_config_value(nullptr, SECTION, "Debug", debug ? 1 : 0);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Replaces the image with the motion: red where things move sideways, green where they "
                          "move up or down, blue where something moves by itself.");

    ImGui::TextDisabled("%u TXAA draws, %u blurs, constants %s, stencil %s", g_stats.taa_draws, g_stats.blurs,
                        g_cb_ok ? "ok" : "missing", g_stencil ? "found" : "not found");
}

//----------------------------------------------------------------------------

extern "C" __declspec(dllexport) bool AddonInit(HMODULE module, HMODULE reshade_module)
{
    wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
    const wchar_t* name=wcsrchr(exe,L'\\');name=name?name+1:exe;
    if(_wcsicmp(name,L"ACS.exe")!=0)return false;
    if(!reshade::register_addon(module,reshade_module))return false;
    open_log(module);
    mb_log("ACS Vector Motion Blur v0.4 explicit initialization");
    reshade::register_event<reshade::addon_event::init_device>(on_init_device);
    mb_log("registered init_device");
    reshade::register_event<reshade::addon_event::destroy_device>(on_destroy_device);
    mb_log("registered destroy_device");
    reshade::register_event<reshade::addon_event::init_pipeline>(on_init_pipeline);
    mb_log("registered init_pipeline");
    reshade::register_event<reshade::addon_event::destroy_pipeline>(on_destroy_pipeline);
    mb_log("registered destroy_pipeline");
    reshade::register_event<reshade::addon_event::draw>(on_draw);
    mb_log("registered draw");
    reshade::register_event<reshade::addon_event::draw_indexed>(on_draw_indexed);
    mb_log("registered draw_indexed");
    reshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_indirect);
    mb_log("registered draw_or_dispatch_indirect");
    reshade::register_event<reshade::addon_event::dispatch>(on_dispatch);
    mb_log("registered dispatch");
    reshade::register_event<reshade::addon_event::close_command_list>(on_close_command_list);
    mb_log("registered close_command_list");
    reshade::register_event<reshade::addon_event::init_effect_runtime>(on_init_effect_runtime);
    mb_log("registered init_effect_runtime");
    reshade::register_event<reshade::addon_event::reshade_present>(on_present);
    mb_log("registered reshade_present");
    reshade::register_overlay("Vector Motion Blur",draw_window);
    mb_log("overlay registered; initialization complete");
    return true;
}
extern "C" __declspec(dllexport) void AddonUninit(HMODULE module, HMODULE reshade_module)
{
    reshade::unregister_overlay("Vector Motion Blur",draw_window);
    reshade::unregister_event<reshade::addon_event::reshade_present>(on_present);
    reshade::unregister_event<reshade::addon_event::init_effect_runtime>(on_init_effect_runtime);
    reshade::unregister_event<reshade::addon_event::close_command_list>(on_close_command_list);
    reshade::unregister_event<reshade::addon_event::dispatch>(on_dispatch);
    reshade::unregister_event<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_indirect);
    reshade::unregister_event<reshade::addon_event::draw_indexed>(on_draw_indexed);
    reshade::unregister_event<reshade::addon_event::draw>(on_draw);
    reshade::unregister_event<reshade::addon_event::destroy_pipeline>(on_destroy_pipeline);
    reshade::unregister_event<reshade::addon_event::init_pipeline>(on_init_pipeline);
    reshade::unregister_event<reshade::addon_event::destroy_device>(on_destroy_device);
    reshade::unregister_event<reshade::addon_event::init_device>(on_init_device);
    {std::lock_guard<std::mutex> lock(g_state_mutex);release_resources();}
    if(g_log){fclose(g_log);g_log=nullptr;}
    reshade::unregister_addon(module,reshade_module);
}
