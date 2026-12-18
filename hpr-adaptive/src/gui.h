/* ReShade v6.7.3 imgui_function_table_19250: field indices from
 * include/reshade_overlay.hpp. Exact table version required; no guessed fallback.
 * x64 ABI: reference to ImVec2 is a pointer. */
static const void *const *gui;
static bool gui_registered;
static const char gui_title[]="HPR Enhanced";
typedef void (*OverlayCallback)(H);
static void (*unregister_overlay_for)(H,const char*,OverlayCallback);
static void (*unregister_overlay)(const char*,OverlayCallback);
static void gui_text(const char *s){((void(*)(const char*,const char*))gui[103])(s,0);}
static void gui_section(const char*s){((void(*)(const char*))gui[110])(s);}
static bool gui_button(const char*s){const float size[2]={0,0};return ((bool(*)(const char*,const float*))gui[111])(s,size);}
static void gui_same(void){((void(*)(float,float))gui[81])(0,-1);}
static bool gui_check(const char*s,bool*v){return ((bool(*)(const char*,bool*))gui[115])(s,v);}
static bool gui_slider_max(const char*s,U*v,int max){int x=(int)*v;((void(*)(float))gui[61])(-1.0f);if(!((bool(*)(const char*,int*,int,int,const char*,int))gui[149])(s,&x,0,max,"%d%%",0))return false;
 if(x<0)x=0;if(x>max)x=max;U rounded=(U)((x+2)/5*5);if(rounded==*v)return false;*v=rounded;return true;}
static bool gui_slider(const char*s,U*v){return gui_slider_max(s,v,200);}
static void gui_overlay(H runtime){(void)runtime;if(!gui)return;
 /* Serialize against game-thread settings, patch tracking and capture. */
 AcquireSRWLockExclusive(&lock);
 bool changed=false, enabled=sharp!=0;
 gui_section("Image reconstruction");
 gui_text("Disable native sharpening for clean DLAA.");
 if(gui_check("Native sharpening",&enabled)){sharp=enabled?1:0;changed=true;}
 gui_text("Custom CAS: ReShade Home > HPR Enhanced - Adaptive CAS.");
 gui_section("Chromatic aberration");bool nca=nativeca!=0;if(gui_check("Native chromatic aberration",&nca)){nativeca=nca?1:0;changed=true;}
 gui_text("Custom CA (native sharpening and CA must be off)");changed=gui_slider_max("##hpr_ca",&customca,100)||changed;
 gui_section("Lighting (native)");gui_text("Exposure / light accumulation");changed=gui_slider("##hpr_exp",&exposure)||changed;gui_text("Bloom intensity");changed=gui_slider("##hpr_bloom",&bloom)||changed;
 gui_section("Color & lighting lab (pre-HUD)");
 gui_text("Native sharpening and CA must be off; 100% is neutral.");
 gui_text("Contrast");changed=gui_slider("##hpr_contrast",&contrast)||changed;
 gui_text("Vibrancy");changed=gui_slider("##hpr_vibrancy",&vibrancy)||changed;
 gui_text("Temperature (0 = cool, 200 = warm)");changed=gui_slider("##hpr_temp",&temperature)||changed;
 gui_text("Shadow lift");changed=gui_slider("##hpr_shadows",&shadows)||changed;
 gui_text("Highlight gain");changed=gui_slider("##hpr_highlights",&highlights)||changed;
 if(gui_button("Reset color lab")){contrast=vibrancy=temperature=shadows=highlights=100;changed=true;}
 gui_section("Native motion blur");gui_text("Motion blur intensity (experimental)");
 changed=gui_slider("##hpr_mb",&mb)||changed;
 gui_section("Vector Motion Blur (experimental)");
 if(gui_button(vmb==0?"Native / VMB OFF [selected]":"Native / VMB OFF")){vmb=0;changed=true;}gui_same();if(gui_button(vmb==1?"8 samples [selected]":"8 samples")){vmb=1;changed=true;}gui_same();if(gui_button(vmb==2?"16 samples [selected]":"16 samples")){vmb=2;changed=true;}
 gui_text("Shutter strength");changed=gui_slider_max("##hpr_shutter",&shutter,100)||changed;
 gui_text("Rejection mode");
 if(gui_button(reject_mode==0?"Global [selected]":"Global")){reject_mode=0;changed=true;}
 gui_same();if(gui_button(reject_mode==1?"Car proxy [selected]":"Car proxy")){reject_mode=1;changed=true;}
 gui_same();if(gui_button(reject_mode==2?"Off [selected]":"Off")){reject_mode=2;changed=true;}
 if(reject_mode==0){gui_text("Thin geometry edge rejection (0% = original baseline)");changed=gui_slider_max("##hpr_edge",&rejection,100)||changed;}
 if(reject_mode==1){
  gui_text("World rejection OFF. Car proxy is not an object-ID mask.");
  gui_text("Mask half-width (% of screen)");changed=gui_slider_max("##car_width",&car_width,50)||changed;
  gui_text("Mask half-height (% of screen)");changed=gui_slider_max("##car_height",&car_height,50)||changed;
  gui_text("Mask center Y (% from top)");changed=gui_slider_max("##car_y",&car_y,100)||changed;
  gui_text("Depth tolerance (0 = ellipse only)");changed=gui_slider("##car_depth",&car_depth)||changed;
  bool dbg=car_debug!=0;if(gui_check("Preview car mask (magenta)",&dbg)){car_debug=dbg?1:0;changed=true;}
  if(gui_button("Reset car mask")){car_width=18;car_height=22;car_y=72;car_depth=100;car_debug=0;changed=true;}
 }
 if(vmb){gui_text(fx_vmb_reported?"VMB bindings observed; check visual quality and log.":"Awaiting matching TAA velocity/depth bindings.");gui_text("Set native blur to 0 for comparison; CA/sharpening must be off.");}
 gui_section("Ambient occlusion");
 if(gui_button(hbao_mode==0?"Native SSAO [selected]":"Native SSAO")){hbao_mode=0;changed=true;}
 if(gui_button(hbao_mode==1?"HBAO Performance (24) [selected]":"HBAO Performance (24)")){hbao_mode=1;changed=true;}
 if(gui_button(hbao_mode==2?"HBAO Quality (48) [selected]":"HBAO Quality (48)")){hbao_mode=2;changed=true;}
 if(hbao_mode){gui_text("Contact HBAO: independent radius and distance, native filtering.");gui_text("HBAO strength");changed=gui_slider("##hpr_hbao_strength",&hbao_strength)||changed;gui_text("Contact radius (100% = 0.60 world units)");changed=gui_slider("##hpr_hbao_radius",&hbao_radius)||changed;gui_text("Distance limit (100% = 40 world units)");changed=gui_slider("##hpr_hbao_distance",&hbao_distance)||changed;gui_text(hb_reported?"HBAO pass observed; check visual quality.":"Awaiting HBAO pass / native fallback.");}
 gui_text("Native SSAO (also used for fallback)");gui_text("Strength");
 changed=gui_slider("##hpr_ao",&ao)||changed;gui_text("Radius");
 changed=gui_slider("##hpr_radius",&radius)||changed;
 if(gui_button("Clean DLAA defaults")){defaults(false);fov_stop();changed=true;}
 gui_same();if(gui_button("Restore native")){defaults(true);fov_stop();skip=false;changed=true;}
 if(changed){settings_save();settings_log();next_poll=GetTickCount64()+1000;}
 gui_section("Camera FOV (experimental projection)");
 gui_text("Session only. 100% = native; wider values scale the projection tangent.");
 if(gui_check("Enable experimental FOV",&fov_on)){fov_matches=fov_maps=fov_reported=0;say(fov_on?"FOV EXP enabled":"FOV EXP disabled");}
 int fp=(int)fov_scale;((void(*)(float))gui[61])(-1.0f);
 if(((bool(*)(const char*,int*,int,int,const char*,int))gui[149])("##fov_scale",&fp,100,150,"%d%%",0)){if(fp<100)fp=100;if(fp>150)fp=150;fov_scale=(U)((fp+2)/5*5);}
 reset_line();add("Eligible uploads: ");num(fov_maps);add(" | patched: ");num(fov_matches);gui_text(line);
 gui_text("Test parked with VMB/HBAO/native blur off. Wider view may expose culling or reprojection errors.");
 gui_section("Camera investigation (read-only)");
 gui_text("Capture stationary chase / hood views separately. Square shadow passes excluded; native AO and TAA b0 included.");
 if(gui_button("Arm camera capture (3.5s)"))cam_arm();
 gui_text(cam_active?"Capturing":cam_arm_at?"Armed - close overlay now":"Ready - no camera writes");
 reset_line();add("Last capture #");num(cam_serial);add(" buffers: ");num(cam_count);gui_text(line);
 gui_section("Shader diagnostics");
 if(gui_button("Capture frame"))armed=true;
 gui_same();if(gui_button("Change filter")){filter=(filter+1)%3;rebuild();}
 if(nf&&selected_id){reset_line();add(filter==0?"Small PS + CS":filter==1?"All PS":"CS only");add(" | ");num(sel+1);add("/");num(nf);add(" | ");id_text(selected_id);gui_text(line);
  if(gui_button("Previous")){skip=false;sel=(sel+nf-1)%nf;selected_id=filtered[sel];show_selection();}
  gui_same();if(gui_button("Next")){skip=false;sel=(sel+1)%nf;selected_id=filtered[sel];show_selection();}
  if(gui_button(skip?"Restore selected":"Suppress for 8s")){skip=!skip;skip_until=GetTickCount64()+8000;show_selection();}
  gui_same();if(gui_button("Bookmark"))mark();
 }else gui_text("Capture a frame to browse candidates.");
 if(gui_button("Restore all suppression")){skip=false;armed=false;show_selection();}
 ReleaseSRWLockExclusive(&lock);
}
static void setup_gui(H host){const void *const *(*get_table)(U)=(void*)GetProcAddress(host,"ReShadeGetImGuiFunctionTable");
 void (*reg_for)(H,const char*,OverlayCallback)=(void*)GetProcAddress(host,"ReShadeRegisterOverlayForAddon");
 void (*reg)(const char*,OverlayCallback)=(void*)GetProcAddress(host,"ReShadeRegisterOverlay");
 unregister_overlay_for=(void*)GetProcAddress(host,"ReShadeUnregisterOverlayForAddon");
 unregister_overlay=(void*)GetProcAddress(host,"ReShadeUnregisterOverlay");
 if(!get_table||(!reg_for&&!reg)||!(gui=get_table(19250))){say("GUI unavailable (requires ImGui table 19250); INI/hotkeys retained.");return;}
 if(reg_for)reg_for(mod,gui_title,gui_overlay);else reg(gui_title,gui_overlay);gui_registered=true;say("GUI registered: HPR Enhanced (ReShade overlay).");
}
static void cleanup_gui(void){if(gui_registered){if(unregister_overlay_for)unregister_overlay_for(mod,gui_title,gui_overlay);else if(unregister_overlay)unregister_overlay(gui_title,gui_overlay);gui_registered=false;}}
