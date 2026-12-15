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
    ('#include <shared_mutex>', '#include <shared_mutex>\n#include <wrl/client.h>\n#include "enhanced_mb_bytecode.h"'),
    ('// Motion vectors, DLSS and sharpening, from the colour texture at render size to',
     '#include "enhanced_mb.h"\n\n// Motion vectors, DLSS and sharpening, from the colour texture at render size to'),
    ('\tID3D11Resource *depth = nullptr;\n\t{\n\t\tconst std::lock_guard<std::mutex> lock(g_depth_mutex);\n\t\tg_depth_srv->GetResource(&depth);\n\t}\n\tbool done = false;',
     '\tID3D11Resource *depth = nullptr;\n\tMicrosoft::WRL::ComPtr<ID3D11ShaderResourceView> enhanced_depth;\n\tMicrosoft::WRL::ComPtr<ID3D11Buffer> enhanced_pass;\n\t{\n\t\tconst std::lock_guard<std::mutex> lock(g_depth_mutex);\n\t\tg_depth_srv->GetResource(&depth);\n\t\tenhanced_depth = g_depth_srv;\n\t}\n\tbool done = false;'),
    ('\t\tcontext->CSSetShaderResources(0, 1, &g_depth_srv);\n\t}\n\t{\n\t\tID3D11UnorderedAccessView *const outputs[2]',
     '\t\tcontext->CSSetShaderResources(0, 1, &g_depth_srv);\n\t\tif (enhanced_depth.Get() != g_depth_srv) enhanced_depth.Reset();\n\t\tenhanced_pass = g_pass_copy;\n\t}\n\t{\n\t\tID3D11UnorderedAccessView *const outputs[2]'),
    ('\t\t*view = g_output_srv;\n\t\treturn g_output;', '\t\t*view = g_output_srv;\n\t\treturn vector_mb::apply(context, g_output, view, enhanced_depth.Get(), enhanced_pass.Get(), temporal, correction, eval.InReset != 0);'),
    ('\t*view = g_sharp_srv;\n\treturn g_sharp;', '\t*view = g_sharp_srv;\n\treturn vector_mb::apply(context, g_sharp, view, enhanced_depth.Get(), enhanced_pass.Get(), temporal, correction, eval.InReset != 0);'),
    ('CORE_EXPORT void core_set_hotkeys(bool enabled)', 'CORE_EXPORT void core_set_vector_mb(int enabled, int shutter, int tolerance, int debug, int velocity_rejection) {\n\tvector_mb::enabled.store(enabled != 0);\n\tvector_mb::shutter.store(shutter < 0 ? 0 : shutter > 200 ? 200 : shutter);\n\tvector_mb::tolerance.store(tolerance < 1 ? 1 : tolerance > 50 ? 50 : tolerance);\n\tvector_mb::debug.store(debug < 0 || debug > 3 ? 0 : debug);\n\tvector_mb::near_fade.store(velocity_rejection < 1 ? 1 : velocity_rejection > 200 ? 200 : velocity_rejection);\n}\nCORE_EXPORT unsigned core_vector_mb_frames() { return vector_mb::frames.load(); }\n\nCORE_EXPORT void core_set_hotkeys(bool enabled)'),
    ('\tstop_character_motion();\n\tstop_video_vsr();','\tstop_character_motion();\n\tstop_video_vsr();\n\tvector_mb::reset();')
])
edit("host.h", [
    ('extern "C" bool core_has_video_vsr();','extern "C" bool core_has_video_vsr();\nextern "C" void core_set_vector_mb(int,int,int,int,int);\nextern "C" unsigned core_vector_mb_frames();')
])
edit("loader.cpp", [
    ('bool g_hotkeys_enabled = true;', 'bool g_hotkeys_enabled = true;\n#ifdef ACS_SINGLE\nbool g_mb_enabled = true;\nint g_mb_shutter = 50, g_mb_depth = 10, g_mb_debug = 0, g_mb_velocity = 35;\nvoid update_mb() { core_set_vector_mb(g_mb_enabled, g_mb_shutter, g_mb_depth, g_mb_debug, g_mb_velocity); }\n#endif'),
    ('\tif (ImGui::Checkbox("Enable hotkeys", &g_hotkeys_enabled))',
     '''#ifdef ACS_SINGLE
    ImGui::Separator();
    ImGui::TextUnformatted("Syndicate Enhanced | Classic depth-faded Camera MB");
    bool mb_changed = ImGui::Checkbox("Classic Camera Motion Blur", &g_mb_enabled);
    mb_changed |= ImGui::SliderInt("Shutter speed (%)", &g_mb_shutter, 0, 200);
    mb_changed |= ImGui::SliderInt("Depth tolerance (%)", &g_mb_depth, 1, 50);
    mb_changed |= ImGui::SliderInt("Near-depth cutoff (x1000)", &g_mb_velocity, 1, 200);
    const char *mb_modes[] = {"Normal", "Camera motion", "Depth fade", "Rejection coverage"};
    mb_changed |= ImGui::Combo("Blur diagnostic", &g_mb_debug, mb_modes, 4);
    if (g_mb_debug == 3) ImGui::TextUnformatted("Blue: low motion | red: rejected | green: accepted");
    if (mb_changed) {
        update_mb();
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "Enabled", g_mb_enabled);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "Shutter", g_mb_shutter);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "DepthTolerance", g_mb_depth);
        reshade::set_config_value(nullptr, "SyndicateIntegrated", "NearDepthFade", g_mb_velocity);
    }
    ImGui::Text("32 taps | camera + depth | blur passes %u", core_vector_mb_frames());
    ImGui::TextDisabled("Lower cutoff protects more foreground; white fade diagnostic = blur allowed");
#endif
\tif (ImGui::Checkbox("Enable hotkeys", &g_hotkeys_enabled))'''),
    ('\t\tg_host.sharpness = 0.5f; // unless saved', '''\t\tg_host.sharpness = 0.0f; // unless saved
#ifdef ACS_SINGLE
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "Enabled", g_mb_enabled);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "Shutter", g_mb_shutter);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "DepthTolerance", g_mb_depth);
        reshade::get_config_value(nullptr, "SyndicateIntegrated", "NearDepthFade", g_mb_velocity);
        update_mb();
#endif'''),
    ('extern "C" __declspec(dllexport) const char *NAME = "AC Syndicate DLSS";',
     'extern "C" __declspec(dllexport) const char *NAME = "AC Syndicate DLSS + Enhanced";')
])
shutil.copyfile("syndicate-integrated/enhanced_mb.h", root / "enhanced_mb.h")
