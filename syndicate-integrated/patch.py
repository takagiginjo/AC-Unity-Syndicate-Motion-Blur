from pathlib import Path
import shutil
root = Path("upstream/acsyndicate/src")
def edit(name, replacements):
    p = root / name
    s = p.read_text(encoding="utf-8-sig")
    for old, new in replacements:
        if s.count(old) != 1:
            raise RuntimeError(f"{name}: expected exactly one anchor: {old!r}, got {s.count(old)}")
        s = s.replace(old, new, 1)
    p.write_text(s, encoding="utf-8")
edit("core.cpp", [
    ('#include <shared_mutex>', '#include <shared_mutex>\n#include <algorithm>\n#include <wrl/client.h>\n#include "enhanced_mb_bytecode.h"'),
    ('float g_bias_strength = 1.0f;', 'float g_bias_strength = 1.0f;\nstd::atomic<int> g_enhanced_bias{100};'),
    ('float correction[4] = { g_jitter[0][0], g_jitter[0][1], g_bias_strength, 0 };', 'const float requested_bias = g_enhanced_bias.load(std::memory_order_relaxed) * .01f;\n\tif (g_bias_strength != requested_bias) { g_bias_strength = requested_bias; g_feature_needs_reset = true; log_line("Enhanced moving color bias %.2f", g_bias_strength); }\n\tfloat correction[4] = { g_jitter[0][0], g_jitter[0][1], g_bias_strength, 0 };'),
    ('g_sign = host->sign;', 'if (g_sign != host->sign) { g_sign = host->sign; g_feature_needs_reset = true; }'),
    ('// Motion vectors, DLSS and sharpening, from the colour texture at render size to',
     '#include "enhanced_mb.h"\n\n// Motion vectors, DLSS and sharpening, from the colour texture at render size to'),
    ('\tID3D11Resource *depth = nullptr;\n\t{\n\t\tconst std::lock_guard<std::mutex> lock(g_depth_mutex);\n\t\tg_depth_srv->GetResource(&depth);\n\t}\n\tbool done = false;',
     '\tID3D11Resource *depth = nullptr;\n\tMicrosoft::WRL::ComPtr<ID3D11ShaderResourceView> enhanced_depth, enhanced_marks;\n\t{\n\t\tconst std::lock_guard<std::mutex> lock(g_depth_mutex);\n\t\tg_depth_srv->GetResource(&depth);\n\t\tenhanced_depth = g_depth_srv;\n\t}\n\tbool done = false;'),
    ('\t\tcontext->CSSetShaderResources(0, 1, &g_depth_srv);\n\t}\n\t{\n\t\tID3D11UnorderedAccessView *const outputs[2]',
     '\t\tcontext->CSSetShaderResources(0, 1, &g_depth_srv);\n\t\tif (enhanced_depth.Get() != g_depth_srv) enhanced_depth.Reset();\n\t\tenhanced_marks = g_marks;\n\t}\n\t{\n\t\tID3D11UnorderedAccessView *const outputs[2]'),
    ('\t\t*view = g_output_srv;\n\t\treturn g_output;', '\t\t*view = g_output_srv;\n\t\treturn vector_mb::apply(context, g_output, view, enhanced_depth.Get(), enhanced_marks.Get(), eval.InReset != 0);'),
    ('\t*view = g_sharp_srv;\n\treturn g_sharp;', '\t*view = g_sharp_srv;\n\treturn vector_mb::apply(context, g_sharp, view, enhanced_depth.Get(), enhanced_marks.Get(), eval.InReset != 0);'),
    ('CORE_EXPORT void core_set_hotkeys(bool enabled)', 'CORE_EXPORT void core_set_vector_mb(int enabled, int shutter, int tolerance, int debug, int velocity_rejection, int mode, int strength, int near_depth, int world_depth, int quality) {\n\tvector_mb::enabled.store(enabled != 0);\n\tvector_mb::shutter.store(shutter < 0 ? 0 : shutter > 200 ? 200 : shutter);\n\tvector_mb::tolerance.store(tolerance < 1 ? 1 : tolerance > 50 ? 50 : tolerance);\n\tvector_mb::debug.store(debug < 0 || debug > 5 ? 0 : debug);\n\tvector_mb::motion_reject.store(velocity_rejection < 0 ? 0 : velocity_rejection > 100 ? 100 : velocity_rejection);\n\tvector_mb::mask_mode.store(mode < 0 || mode > 2 ? 0 : mode);\n\tvector_mb::mask_strength.store(strength < 0 ? 0 : strength > 100 ? 100 : strength);\n\tvector_mb::mask_near.store(near_depth < 1 ? 1 : near_depth > 100 ? 100 : near_depth);\n\tvector_mb::world_depth.store(world_depth < 0 ? 0 : world_depth > 100 ? 100 : world_depth);\n\tvector_mb::quality.store(quality < 0 || quality > 2 ? 1 : quality);\n}\nCORE_EXPORT void core_set_mark_threshold(int value) { vector_mb::mark_threshold.store(std::clamp(value,1,100)); }\nCORE_EXPORT void core_set_mask_tightness(int value) { vector_mb::mask_tightness.store(std::clamp(value,0,100)); }\nCORE_EXPORT void core_set_enhanced_bias(int value) { g_enhanced_bias.store(value < 0 ? 0 : value > 100 ? 100 : value); }\nCORE_EXPORT void core_set_bleak(int p,int i,int c,int d,int b,int t,int vignette,int vignette_start,int ca_start,int exposure,int contrast,int saturation,int temperature,int bloom_radius) { bleak::preset.store(std::clamp(p,0,4)); bleak::intensity.store(std::clamp(i,0,200)); bleak::ca.store(std::clamp(c,0,300)); bleak::domain.store(std::clamp(d,0,1)); bleak::bloom.store(std::clamp(b,0,200)); bleak::threshold.store(std::clamp(t,0,100)); bleak::vignette.store(std::clamp(vignette,0,100)); bleak::vignette_start.store(std::clamp(vignette_start,0,95)); bleak::ca_start.store(std::clamp(ca_start,0,95)); bleak::exposure.store(std::clamp(exposure,-200,200)); bleak::contrast.store(std::clamp(contrast,0,200)); bleak::saturation.store(std::clamp(saturation,0,200)); bleak::temperature.store(std::clamp(temperature,-100,100)); bleak::bloom_radius.store(std::clamp(bloom_radius,25,300)); }\nCORE_EXPORT unsigned core_vector_mb_frames() { return vector_mb::frames.load(); }\n\nCORE_EXPORT void core_set_hotkeys(bool enabled)'),
    ('\tstop_character_motion();\n\tstop_video_vsr();','\tstop_character_motion();\n\tstop_video_vsr();\n\tvector_mb::reset();')
])
edit("host.h", [
    ('extern "C" bool core_has_video_vsr();','extern "C" bool core_has_video_vsr();\nextern "C" void core_set_vector_mb(int,int,int,int,int,int,int,int,int,int);\nextern "C" void core_set_mark_threshold(int);\nextern "C" void core_set_mask_tightness(int);\nextern "C" void core_set_enhanced_bias(int);\nextern "C" void core_set_bleak(int,int,int,int,int,int,int,int,int,int,int,int,int,int);\nextern "C" unsigned core_vector_mb_frames();')
])
edit("loader.cpp", [
    ('bool g_hotkeys_enabled = true;', 'bool g_hotkeys_enabled = true;\n#ifdef ACS_SINGLE\nbool g_mb_enabled = true;\nint g_mb_shutter = 50, g_mb_depth = 10, g_mb_debug = 0, g_mb_velocity = 50, g_mb_mask=2, g_mb_protection=100, g_mb_near=15, g_mb_world_depth=0, g_mb_quality=1;\nint g_mb_bias=100, g_mb_mark_threshold=25, g_mb_mask_tightness=35;\nint g_bleak_p=3,g_bleak_i=0,g_bleak_c=0,g_bleak_d=0,g_bleak_b=0,g_bleak_t=75;\nint g_bleak_vignette=0,g_bleak_vignette_start=45,g_bleak_ca_start=30,g_bleak_exposure=0,g_bleak_contrast=100,g_bleak_saturation=100,g_bleak_temperature=0,g_bleak_bloom_radius=100;\nvoid update_mb() { core_set_bleak(g_bleak_p,g_bleak_i,g_bleak_c,g_bleak_d,g_bleak_b,g_bleak_t,g_bleak_vignette,g_bleak_vignette_start,g_bleak_ca_start,g_bleak_exposure,g_bleak_contrast,g_bleak_saturation,g_bleak_temperature,g_bleak_bloom_radius); core_set_enhanced_bias(g_mb_bias); core_set_mark_threshold(g_mb_mark_threshold); core_set_mask_tightness(g_mb_mask_tightness); core_set_vector_mb(g_mb_enabled, g_mb_shutter, g_mb_depth, g_mb_debug, g_mb_velocity,g_mb_mask,g_mb_protection,g_mb_near,g_mb_world_depth,g_mb_quality); }\n#endif'),
    ('\tif (ImGui::Checkbox("Enable hotkeys", &g_hotkeys_enabled))',
     '''#ifdef ACS_SINGLE
    ImGui::Separator();
    ImGui::TextUnformatted("Syndicate Enhanced | Post-DLSS Vector MB");
    bool mb_changed = ImGui::Checkbox("Vector Motion Blur", &g_mb_enabled);
    const char *mb_quality[]={"Performance (8)","Quality (16)","Original (32)"};
    mb_changed |= ImGui::Combo("MB quality",&g_mb_quality,mb_quality,3);
    mb_changed |= ImGui::SliderInt("Shutter speed (%)", &g_mb_shutter, 0, 200);
    mb_changed |= ImGui::SliderInt("Depth tolerance (%)", &g_mb_depth, 1, 50);
    mb_changed |= ImGui::SliderInt("World depth rejection (%)",&g_mb_world_depth,0,100);
    ImGui::TextUnformatted("0% = no depth rejection for any geometry; 100% = original gate.");
    mb_changed |= ImGui::SliderInt("Velocity rejection (%)", &g_mb_velocity, 0, 100);
    const char *mask_modes[]={"Off","All native moving marks","Near player candidate"};
    mb_changed |= ImGui::Combo("Character mask mode",&g_mb_mask,mask_modes,3);
    mb_changed |= ImGui::SliderInt("Character protection (%)",&g_mb_protection,0,100);
    mb_changed |= ImGui::SliderInt("Candidate near depth (x1000)",&g_mb_near,1,100);
    mb_changed |= ImGui::SliderInt("Moving mark threshold (%)",&g_mb_mark_threshold,1,100);
    ImGui::TextDisabled("25 = Unity-style mask experiment; 50 = original ACS threshold.");
    mb_changed |= ImGui::SliderInt("Player mask tightness (%)",&g_mb_mask_tightness,0,100);
    ImGui::TextDisabled("0 = previous mask; higher narrows near-player candidate only.");
    const char *mb_modes[] = {"Normal", "Velocity", "Depth", "Rejection coverage","Character mask","Native moving marks"};
    mb_changed |= ImGui::Combo("Blur diagnostic", &g_mb_debug, mb_modes, 6);
    if (g_mb_debug == 3) ImGui::TextUnformatted("Blue: low motion | red: rejected | green: accepted");
    ImGui::Separator(); ImGui::TextUnformatted("DLSS temporal stability");
    mb_changed |= ImGui::SliderInt("Moving object current-color bias (%)", &g_mb_bias, 0, 100);
    ImGui::TextDisabled("Lower bias allows more temporal history; may increase ghosting.");
    ImGui::Separator(); ImGui::TextUnformatted("Bleak London | scene LUT");
    const char* bleak_names[]={"Weather","Morning","Midday","Evening","Night"};
    const char* bleak_domains[]={"Direct RGB","Linear RGB (sRGB conversion)"};
    mb_changed |= ImGui::Combo("Atmosphere",&g_bleak_p,bleak_names,5);
    mb_changed |= ImGui::SliderInt("LUT intensity (%)",&g_bleak_i,0,200);
    mb_changed |= ImGui::SliderInt("CA (pixels x100)",&g_bleak_c,0,300);
    mb_changed |= ImGui::Combo("LUT input",&g_bleak_d,bleak_domains,2);
    mb_changed |= ImGui::SliderInt("Soft bloom intensity (%)",&g_bleak_b,0,200);
    mb_changed |= ImGui::SliderInt("Soft bloom threshold (%)",&g_bleak_t,0,100);
    mb_changed |= ImGui::SliderInt("Vignette strength (%)",&g_bleak_vignette,0,100);
    mb_changed |= ImGui::SliderInt("Vignette onset (%)",&g_bleak_vignette_start,0,95);
    mb_changed |= ImGui::SliderInt("CA onset (%)",&g_bleak_ca_start,0,95);
    mb_changed |= ImGui::SliderInt("Scene brightness (stops x100)",&g_bleak_exposure,-200,200);
    mb_changed |= ImGui::SliderInt("Contrast (%)",&g_bleak_contrast,0,200);
    mb_changed |= ImGui::SliderInt("Saturation (%)",&g_bleak_saturation,0,200);
    mb_changed |= ImGui::SliderInt("Warm / cool tint",&g_bleak_temperature,-100,100);
    mb_changed |= ImGui::SliderInt("Bloom radius (%)",&g_bleak_bloom_radius,25,300);
    if (mb_changed) {
        update_mb();
        reshade::set_config_value(nullptr, "BleakLondon", "Preset", g_bleak_p);
        reshade::set_config_value(nullptr, "BleakLondon", "Intensity", g_bleak_i);
        reshade::set_config_value(nullptr, "BleakLondon", "CA", g_bleak_c);
        reshade::set_config_value(nullptr, "BleakLondon", "Domain", g_bleak_d);
        reshade::set_config_value(nullptr, "BleakLondon", "Bloom", g_bleak_b);
        reshade::set_config_value(nullptr, "BleakLondon", "BloomThreshold", g_bleak_t);
        reshade::set_config_value(nullptr, "BleakLondon", "Vignette", g_bleak_vignette);
        reshade::set_config_value(nullptr, "BleakLondon", "VignetteStart", g_bleak_vignette_start);
        reshade::set_config_value(nullptr, "BleakLondon", "CAStart", g_bleak_ca_start);
        reshade::set_config_value(nullptr, "BleakLondon", "Exposure", g_bleak_exposure);
        reshade::set_config_value(nullptr, "BleakLondon", "Contrast", g_bleak_contrast);
        reshade::set_config_value(nullptr, "BleakLondon", "Saturation", g_bleak_saturation);
        reshade::set_config_value(nullptr, "BleakLondon", "Temperature", g_bleak_temperature);
        reshade::set_config_value(nullptr, "BleakLondon", "BloomRadius", g_bleak_bloom_radius);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "MovingColorBias", g_mb_bias);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "Enabled", g_mb_enabled);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "Quality", g_mb_quality);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "Shutter", g_mb_shutter);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "DepthTolerance", g_mb_depth);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "VelocityRejection", g_mb_velocity);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "CharacterMaskMode", g_mb_mask);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "CharacterProtection", g_mb_protection);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "CharacterNearDepth", g_mb_near);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "MarkThreshold", g_mb_mark_threshold);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "MaskTightness", g_mb_mask_tightness);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "WorldDepthRejection", g_mb_world_depth);
    }
    ImGui::Text("Optimized | DLSS motion field | blur passes %u", core_vector_mb_frames());
    ImGui::TextDisabled("Candidate is not a unique player ID; inspect mask diagnostics");
#endif
\tif (ImGui::Checkbox("Enable hotkeys", &g_hotkeys_enabled))'''),
    ('\t\tg_host.sharpness = 0.5f; // unless saved', '''\t\tg_host.sharpness = 0.0f; // unless saved
#ifdef ACS_SINGLE
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "Enabled", g_mb_enabled);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "Quality", g_mb_quality);
        g_mb_quality=std::clamp(g_mb_quality,0,2);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "Shutter", g_mb_shutter);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "DepthTolerance", g_mb_depth);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "VelocityRejection", g_mb_velocity);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "CharacterMaskMode", g_mb_mask);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "CharacterProtection", g_mb_protection);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "CharacterNearDepth", g_mb_near);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "MarkThreshold", g_mb_mark_threshold);
        g_mb_mark_threshold=std::clamp(g_mb_mark_threshold,1,100);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "MaskTightness", g_mb_mask_tightness);
        g_mb_mask_tightness=std::clamp(g_mb_mask_tightness,0,100);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "WorldDepthRejection", g_mb_world_depth);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "MovingColorBias", g_mb_bias);
        reshade::get_config_value(nullptr, "BleakLondon", "Preset", g_bleak_p);
        reshade::get_config_value(nullptr, "BleakLondon", "Intensity", g_bleak_i);
        reshade::get_config_value(nullptr, "BleakLondon", "CA", g_bleak_c);
        reshade::get_config_value(nullptr, "BleakLondon", "Domain", g_bleak_d);
        reshade::get_config_value(nullptr, "BleakLondon", "Bloom", g_bleak_b);
        reshade::get_config_value(nullptr, "BleakLondon", "BloomThreshold", g_bleak_t);
        reshade::get_config_value(nullptr, "BleakLondon", "Vignette", g_bleak_vignette);
        reshade::get_config_value(nullptr, "BleakLondon", "VignetteStart", g_bleak_vignette_start);
        reshade::get_config_value(nullptr, "BleakLondon", "CAStart", g_bleak_ca_start);
        reshade::get_config_value(nullptr, "BleakLondon", "Exposure", g_bleak_exposure);
        reshade::get_config_value(nullptr, "BleakLondon", "Contrast", g_bleak_contrast);
        reshade::get_config_value(nullptr, "BleakLondon", "Saturation", g_bleak_saturation);
        reshade::get_config_value(nullptr, "BleakLondon", "Temperature", g_bleak_temperature);
        reshade::get_config_value(nullptr, "BleakLondon", "BloomRadius", g_bleak_bloom_radius);
        update_mb();
#endif'''),
    ('extern "C" __declspec(dllexport) const char *NAME = "AC Syndicate DLSS";',
     'extern "C" __declspec(dllexport) const char *NAME = "AC Syndicate DLSS + Enhanced";')
])
shutil.copyfile("syndicate-integrated/enhanced_mb.h", root / "enhanced_mb.h")

shutil.copyfile("color-lab/bleak_london.h", root / "bleak_london.h")

shutil.copyfile("syndicate-integrated/atmosphere_capture.h", root / "atmosphere_capture.h")
edit("loader.cpp", [
    ("bool handle(command_list *cmd_list)","bool handle(command_list *cmd_list, bool atmosphere_fullscreen=false)"),
    ("\tCORE_READ_LOCK;\n\treturn g_draw != nullptr && g_draw(context, hash, &g_host);","\tif(atmosphere_fullscreen) atmosphere_capture::draw(context,hash);\n\tCORE_READ_LOCK;\n\treturn g_draw != nullptr && g_draw(context, hash, &g_host);"),
    ("bool on_draw(command_list *cmd_list, uint32_t, uint32_t, uint32_t, uint32_t) { return handle(cmd_list); }","bool on_draw(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t, uint32_t) { return handle(cmd_list, instances==1&&(n==3||n==4||n==6)); }"),
    ("bool on_draw_indexed(command_list *cmd_list, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) { return handle(cmd_list); }","bool on_draw_indexed(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t, int32_t, uint32_t) { return handle(cmd_list,instances==1&&n==6); }"),
    ("\t\tg_shaders[handle.handle] = hash;","\t\tg_shaders[handle.handle] = hash;\n\t\tatmosphere_capture::remember(hash,desc->code,desc->code_size);"),
    ("void on_present(effect_runtime *runtime)\n{","void on_present(effect_runtime *runtime)\n{\n\tatmosphere_capture::poll();\n    static bool fog_loaded=false;\n    if(!fog_loaded){fog_loaded=true;\n        reshade::get_config_value(nullptr,\"BleakLondonFog\",\"Density\",fog_density::density);\n        if(fog_density::density<0)fog_density::density=0;if(fog_density::density>1000)fog_density::density=1000;\n        reshade::get_config_value(nullptr,\"BleakLondonFog\",\"Profile\",fog_density::profile);\n        if(fog_density::profile<0)fog_density::profile=0;if(fog_density::profile>100)fog_density::profile=100;\n        reshade::get_config_value(nullptr,\"BleakLondonFog\",\"Albedo\",fog_density::albedo);\n        if(fog_density::albedo<0)fog_density::albedo=0;if(fog_density::albedo>100)fog_density::albedo=100;\n        reshade::get_config_value(nullptr,\"BleakLondonFog\",\"Smog\",fog_density::smog);\n        if(fog_density::smog<0)fog_density::smog=0;if(fog_density::smog>100)fog_density::smog=100;\n    }\n")
])
loader = root / "loader.cpp"
loader.write_text('#include "atmosphere_capture.h"\n'+loader.read_text(encoding="utf-8-sig"),encoding="utf-8")

shutil.copyfile("syndicate-integrated/native_atmosphere.h", root / "native_atmosphere.h")
edit("loader.cpp", [
    ("#include \"atmosphere_capture.h\"","#include \"atmosphere_capture.h\"\n#include \"native_atmosphere.h\""),
    ("\tif(atmosphere_fullscreen) atmosphere_capture::draw(context,hash);","\tnative_atmosphere::current_hash=hash;\n\tif(atmosphere_fullscreen) atmosphere_capture::draw(context,hash);"),
    ("bool on_draw(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t, uint32_t) { return handle(cmd_list, instances==1&&(n==3||n==4||n==6)); }","bool on_draw(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t first, uint32_t start) {\n if(native_atmosphere::inside)return false;\n bool full=instances==1&&(n==3||n==4||n==6);\n if(handle(cmd_list,full))return true;\n if(!full||cmd_list->get_device()->get_api()!=device_api::d3d11)return false;\n auto*c=reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());\n return native_atmosphere::run(c,native_atmosphere::current_hash,[&]{c->DrawInstanced(n,instances,first,start);});\n}"),
    ("bool on_draw_indexed(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t, int32_t, uint32_t) { return handle(cmd_list,instances==1&&n==6); }","bool on_draw_indexed(command_list *cmd_list, uint32_t n, uint32_t instances, uint32_t first, int32_t base, uint32_t start) {\n if(native_atmosphere::inside)return false;\n bool full=instances==1&&n==6;if(handle(cmd_list,full))return true;\n if(!full||cmd_list->get_device()->get_api()!=device_api::d3d11)return false;\n auto*c=reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());\n return native_atmosphere::run(c,native_atmosphere::current_hash,[&]{c->DrawIndexedInstanced(n,instances,first,base,start);});\n}"),
    ("    ImGui::Text(\"Optimized | DLSS motion field | blur passes %u\", core_vector_mb_frames());","    ImGui::Text(\"Optimized | DLSS motion field | blur passes %u\", core_vector_mb_frames());\n    ImGui::Separator(); ImGui::TextUnformatted(\"Native atmosphere | experimental\");\n    ImGui::SliderInt(\"Mie haze RGB (%)\",&native_atmosphere::mie,0,300);\n    ImGui::SliderInt(\"Rayleigh scattering RGB (%)\",&native_atmosphere::rayleigh,0,300);\n    ImGui::SliderInt(\"Native tone factor (%)\",&native_atmosphere::tone,0,200);\n    ImGui::SliderInt(\"Fog sunlight RGB (%)\",&native_atmosphere::fog_light,0,200);\n    if(ImGui::Button(\"Reset native atmosphere\")) native_atmosphere::mie=native_atmosphere::rayleigh=native_atmosphere::tone=native_atmosphere::fog_light=100;\n    ImGui::Text(\"Native overrides: %u\",native_atmosphere::applied.load());\n    ImGui::TextDisabled(\"Experimental: active sliders may cause GPU readback stalls. Not saved.\");")
])

edit("loader.cpp", [
    ("\t\t\tif (desc->code == nullptr || desc->code_size == 0) continue;","\t\t\tif (desc->code == nullptr || desc->code_size == 0) continue;\n\t\t\tif(subobjects[i].type==pipeline_subobject_type::compute_shader) atmosphere_capture::remember_cs(handle.handle,desc->code,desc->code_size);"),
    ("\tg_shaders.erase(handle.handle);","\tg_shaders.erase(handle.handle);\n\tatmosphere_capture::forget_cs(handle.handle);"),
    ("bool on_draw_indirect(command_list *cmd_list, indirect_command type, resource, uint64_t, uint32_t, uint32_t)\n{\n\treturn type != indirect_command::dispatch && handle(cmd_list);\n}","bool on_dispatch_atmosphere(command_list *cmd_list,uint32_t x,uint32_t y,uint32_t z){\n if(cmd_list->get_device()->get_api()==device_api::d3d11) atmosphere_capture::dispatch(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),x,y,z);\n return false;\n}\nbool on_draw_indirect(command_list *cmd_list, indirect_command type, resource, uint64_t, uint32_t, uint32_t)\n{\n if(type==indirect_command::dispatch){on_dispatch_atmosphere(cmd_list,0,0,0);return false;}\n return handle(cmd_list);\n}"),
    ("\t\treshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_indirect);","\t\treshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_indirect);\n\t\treshade::register_event<reshade::addon_event::dispatch>(on_dispatch_atmosphere);")
])

shutil.copyfile("syndicate-integrated/fog_density.h", root / "fog_density.h")
edit("loader.cpp", [
    ("#include \"native_atmosphere.h\"","#include \"native_atmosphere.h\"\n#include \"fog_density.h\""),
    ("bool on_dispatch_atmosphere(command_list *cmd_list,uint32_t x,uint32_t y,uint32_t z){\n if(cmd_list->get_device()->get_api()==device_api::d3d11) atmosphere_capture::dispatch(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),x,y,z);\n return false;\n}","bool on_dispatch_atmosphere(command_list *cmd_list,uint32_t x,uint32_t y,uint32_t z){\n if(fog_density::inside||cmd_list->get_device()->get_api()!=device_api::d3d11)return false;\n auto*c=reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());\n atmosphere_capture::dispatch(c,x,y,z);\n if(fog_density::neutral())return false;\n Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader;c->CSGetShader(shader.GetAddressOf(),nullptr,nullptr);if(!shader)return false;\n uint32_t hash=0;{\n std::lock_guard<std::mutex> lock(atmosphere_capture::mutex);\n auto it=atmosphere_capture::compute_hashes.find(reinterpret_cast<uint64_t>(shader.Get()));if(it!=atmosphere_capture::compute_hashes.end())hash=it->second;\n }\n return fog_density::run(c,hash,x,y,z);\n}"),
    ("    ImGui::Text(\"Native overrides: %u\",native_atmosphere::applied.load());","    ImGui::Text(\"Native overrides: %u\",native_atmosphere::applied.load());\n    ImGui::Separator(); ImGui::TextUnformatted(\"Native volumetric fog | experimental\");\n    bool fog_changed=ImGui::SliderInt(\"Fog density (%)\",&fog_density::density,0,1000);\n    fog_changed|=ImGui::SliderInt(\"JtR density profile (%)\",&fog_density::profile,0,100);\n    fog_changed|=ImGui::SliderInt(\"JtR fog albedo (%)\",&fog_density::albedo,0,100);\n    fog_changed|=ImGui::SliderInt(\"JtR smog colour (%)\",&fog_density::smog,0,100);\n    if(ImGui::Button(\"Reset fog profile\")){fog_density::density=100;fog_density::profile=fog_density::albedo=fog_density::smog=0;fog_changed=true;}\n    if(fog_changed){\n        reshade::set_config_value(nullptr,\"BleakLondonFog\",\"Density\",fog_density::density);\n        reshade::set_config_value(nullptr,\"BleakLondonFog\",\"Profile\",fog_density::profile);\n        reshade::set_config_value(nullptr,\"BleakLondonFog\",\"Albedo\",fog_density::albedo);\n        reshade::set_config_value(nullptr,\"BleakLondonFog\",\"Smog\",fog_density::smog);\n    }\n    ImGui::Text(\"Fog matched %u | applied %u | skipped %u\",fog_density::matches.load(),fog_density::applied.load(),fog_density::failed.load());\n    ImGui::TextDisabled(\"Density 100% and profile/colours 0% = current game weather. Saved. GPU readback may stall.\");")
])

shutil.copyfile("syndicate-integrated/lighting_director.h",root / "lighting_director.h")
edit("loader.cpp",[
    ("#include \"fog_density.h\"","#include \"fog_density.h\"\n#include \"lighting_director.h\""),
    ("if(fog_density::inside||cmd_list->get_device()->get_api()!=device_api::d3d11)return false;","if(fog_density::inside||lighting_director::inside||cmd_list->get_device()->get_api()!=device_api::d3d11)return false;"),
    ("if(fog_density::neutral())return false;","if(fog_density::neutral()&&lighting_director::sun==100&&lighting_director::sky==100)return false;"),
    ("return fog_density::run(c,hash,x,y,z);","if(lighting_director::run(c,hash,x,y,z))return true;\n return fog_density::run(c,hash,x,y,z);"),
    ("    ImGui::Text(\"Native overrides: %u\",native_atmosphere::applied.load());","    ImGui::Text(\"Native overrides: %u\",native_atmosphere::applied.load());\n    ImGui::Separator(); ImGui::TextUnformatted(\"Native lighting director | experimental\");\n    bool lighting_changed=ImGui::SliderInt(\"Sun radiance (%)\",&lighting_director::sun,0,200);\n    lighting_changed|=ImGui::SliderInt(\"Sky radiance (%)\",&lighting_director::sky,0,200);\n    if(ImGui::Button(\"Reset native lighting\")){lighting_director::sun=lighting_director::sky=100;lighting_changed=true;}\n    if(lighting_changed){reshade::set_config_value(nullptr,\"BleakLondonLighting\",\"Sun\",lighting_director::sun);reshade::set_config_value(nullptr,\"BleakLondonLighting\",\"Sky\",lighting_director::sky);}\n    ImGui::Text(\"Lighting applied %u | skipped %u\",lighting_director::applied.load(),lighting_director::skipped.load());\n    ImGui::TextDisabled(\"Native sky generation; visual response may depend on weather.\");"),
    ("\tatmosphere_capture::poll();","\tatmosphere_capture::poll();\n static bool lighting_loaded=false;\n if(!lighting_loaded){lighting_loaded=true;reshade::get_config_value(nullptr,\"BleakLondonLighting\",\"Sun\",lighting_director::sun);reshade::get_config_value(nullptr,\"BleakLondonLighting\",\"Sky\",lighting_director::sky);\n if(lighting_director::sun<0||lighting_director::sun>200)lighting_director::sun=100;\n if(lighting_director::sky<0||lighting_director::sky>200)lighting_director::sky=100;}")
])

shutil.copyfile("syndicate-integrated/player_probe.h",root / "player_probe.h")
edit("loader.cpp",[
    ("#include \"lighting_director.h\"","#include \"lighting_director.h\"\n#include \"player_probe.h\""),
    ("\t\t\tif(subobjects[i].type==pipeline_subobject_type::compute_shader) atmosphere_capture::remember_cs(handle.handle,desc->code,desc->code_size);","\t\t\tif(subobjects[i].type==pipeline_subobject_type::compute_shader) atmosphere_capture::remember_cs(handle.handle,desc->code,desc->code_size);\n\t\t\tif(subobjects[i].type==pipeline_subobject_type::vertex_shader) player_probe::remember(handle.handle,desc->code,desc->code_size);"),
    ("\tatmosphere_capture::forget_cs(handle.handle);","\tatmosphere_capture::forget_cs(handle.handle);\n\tplayer_probe::forget(handle.handle);"),
    (" if(native_atmosphere::inside)return false;\n bool full=instances==1&&(n==3||n==4||n==6);"," if(native_atmosphere::inside)return false;\n if(cmd_list->get_device()->get_api()==device_api::d3d11) player_probe::capture(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),n,instances,first,0,false);\n bool full=instances==1&&(n==3||n==4||n==6);"),
    (" if(native_atmosphere::inside)return false;\n bool full=instances==1&&n==6;"," if(native_atmosphere::inside)return false;\n if(cmd_list->get_device()->get_api()==device_api::d3d11) player_probe::capture(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),n,instances,first,base,true);\n bool full=instances==1&&n==6;"),
    ("\tatmosphere_capture::poll();","\tatmosphere_capture::poll();\n player_probe::poll();"),
    ("    ImGui::TextUnformatted(\"Syndicate Enhanced | Post-DLSS Vector MB\");","    ImGui::TextUnformatted(\"Syndicate Enhanced | Post-DLSS Vector MB\");\n    ImGui::TextDisabled(\"Ctrl+F5: player identity capture (two frames)\");")
])

edit("loader.cpp",[
    ("if(type==indirect_command::dispatch){on_dispatch_atmosphere(cmd_list,0,0,0);return false;}\n return handle(cmd_list);","if(type==indirect_command::dispatch){on_dispatch_atmosphere(cmd_list,0,0,0);return false;}\n if(cmd_list->get_device()->get_api()==device_api::d3d11&&player_probe::recording.load()) player_probe::capture(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),0,0,0,0,false,true);\n return handle(cmd_list);"),
    ("Ctrl+F5: player identity capture (two frames)","Ctrl+F5: player identity capture (eight frames)")
])

edit("loader.cpp",[
    (" if(cmd_list->get_device()->get_api()==device_api::d3d11) player_probe::capture(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()),n,instances,first,base,true);"," if(cmd_list->get_device()->get_api()==device_api::d3d11){auto*ctx=reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());player_probe::capture(ctx,n,instances,first,base,true);if(instances==1&&player_probe::hide(ctx,n,first,base))return true;}"),
    ("    ImGui::TextDisabled(\"Ctrl+F5: player identity capture (eight frames)\");","    ImGui::TextDisabled(\"Ctrl+F5: targeted player identity capture (eight frames)\");\n    player_probe::overlay();")
])
