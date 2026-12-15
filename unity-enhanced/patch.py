from pathlib import Path
import shutil
root=Path("upstream")
p=root/"src/acu_hook.cpp"
s=p.read_text(encoding="utf-8-sig")
def sub(old,new):
 global s
 if s.count(old)!=1: raise RuntimeError("Unexpected upstream anchor: "+old)
 s=s.replace(old,new,1)
sub('#include <reshade.hpp>', '#include <algorithm>\n#include <wrl/client.h>\n#define ImTextureID ImU64\n#include <imgui.h>\n#include <reshade.hpp>')
sub('void set_uniforms(effect_runtime *rt) {','#include "unity_enhanced.inl"\nvoid set_uniforms(effect_runtime *rt) {\n\tenhanced::frame_valid = false;')
sub('if (cur.valid && last.valid) {','if (cur.valid && last.valid) {\n\t\tenhanced::frame_valid = true;')
sub('if (invert(cur.view, iv) && invert(cur.proj, ip)) m = mul(mul(mul(last.proj, last.view), iv), ip);','if (invert(cur.view, iv) && invert(cur.proj, ip)) m = mul(mul(mul(last.proj, last.view), iv), ip); else enhanced::frame_valid = false;')
sub('*g_reset = 1; logf("camera cut");','*g_reset = 1; enhanced::frame_valid = false; logf("camera cut");')
sub('\tif (g_u[4].handle) rt->set_uniform_value_float(g_u[4], &g_cfg.mask, 1);', '\tfor(int row=0;row<4;++row)for(int col=0;col<4;++col) enhanced::reprojection[row*4+col]=(float)m.m[row][col];\n\tif (g_u[4].handle) rt->set_uniform_value_float(g_u[4], &g_cfg.mask, 1);')
sub('\t*g_armed = 1;\n\trt->render_effects(cmd, resource_view{g_rtv0}, resource_view{0});\n\t*g_armed = 0;', '\tconst resource_view enhanced_target{g_rtv0};\n\tconst LONG enhanced_before = g_done ? *g_done : 0;\n\t*g_armed = 1;\n\trt->render_effects(cmd, enhanced_target, resource_view{0});\n\t*g_armed = 0;\n\tif (!ctx1 || !old) enhanced::note("Isolated D3D11 context unavailable");\n\telse if (!g_done) enhanced::note("DLAA delivery counter unavailable");\n\telse if (*g_done == enhanced_before) enhanced::note("Waiting for new DLAA delivery");\n\telse enhanced::apply(rt, ctx, enhanced_target);')
sub('void on_destroy_device(device *d) { if (d == g_main_device && g_state) { g_state->Release(); g_state = nullptr; } }','void on_destroy_device(device *d) { if (d == g_main_device) { enhanced::reset(); if (g_state) { g_state->Release(); g_state = nullptr; } } }')
sub('\t\tread_config();\n\t\treshade::register_event<reshade::addon_event::create_sampler>', '\t\tread_config();\n\t\tenhanced::load();\n\t\treshade::register_overlay("Unity Enhanced", enhanced::overlay);\n\t\treshade::register_event<reshade::addon_event::create_sampler>')
sub('\t\treshade::unregister_addon(mod);','\t\treshade::unregister_overlay("Unity Enhanced", enhanced::overlay);\n\t\treshade::unregister_addon(mod);')
# Restore render target tracking after our own native draws.
sub('\tif (ctx1 && old) { ctx1->SwapDeviceContextState(old, nullptr); old->Release(); }','\tif (ctx1 && old) { ctx1->SwapDeviceContextState(old, nullptr); old->Release(); }\n\tg_rtv0 = enhanced_target.handle;')
p.write_text(s,encoding="utf-8")
shutil.copyfile("unity-enhanced/unity_enhanced.inl",root/"src/unity_enhanced.inl")
