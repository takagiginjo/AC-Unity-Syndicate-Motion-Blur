// Unity Enhanced experimental post-DLAA blur. Original upstream hook remains MIT.
using Microsoft::WRL::ComPtr;
#include "bleak_london.h"
namespace enhanced {
static bool enabled=true; static float shutter=50.f, reject=10.f, motion_reject=50.f; static int debug=0; static int quality=1;
static int mask_mode=2; static float mask_strength=100.f,mask_near=15.f,world_depth=0.f;
static bool frame_valid=false, reported=false;
static const char* status="Waiting for DLAA delivery";
static unsigned last_status_frame=0;
static void note(const char* reason){if(strcmp(status,reason)!=0 || g_frame-last_status_frame>=600){status=reason;last_status_frame=g_frame;logf("Unity Enhanced: %s",reason);}}
static ComPtr<ID3D11VertexShader> vs;
static ComPtr<ID3D11PixelShader> ps;
static ComPtr<ID3D11SamplerState> sampler;
static ComPtr<ID3D11Buffer> cb;
static ComPtr<ID3D11Texture2D> scratch;
static ComPtr<ID3D11ShaderResourceView> color;
static UINT width=0,height=0; static DXGI_FORMAT fmt=DXGI_FORMAT_UNKNOWN, viewfmt=DXGI_FORMAT_UNKNOWN;
static std::wstring settings(){return wide(g_root+"UnityEnhanced.ini");}
static void load(){
 auto p=settings(); bleak::preset=std::clamp((int)GetPrivateProfileIntW(L"BleakLondon",L"Preset",3,p.c_str()),0,4); bleak::intensity=std::clamp((int)GetPrivateProfileIntW(L"BleakLondon",L"Intensity",0,p.c_str()),0,100); bleak::ca=std::clamp((int)GetPrivateProfileIntW(L"BleakLondon",L"CA",0,p.c_str()),0,300); bleak::domain=std::clamp((int)GetPrivateProfileIntW(L"BleakLondon",L"Domain",0,p.c_str()),0,1); enabled=GetPrivateProfileIntW(L"MotionBlur",L"Enabled",1,p.c_str())!=0;
 quality=std::clamp((int)GetPrivateProfileIntW(L"MotionBlur",L"Quality",1,p.c_str()),0,2);
 shutter=(float)GetPrivateProfileIntW(L"MotionBlur",L"Shutter",50,p.c_str());
 reject=(float)GetPrivateProfileIntW(L"MotionBlur",L"DepthTolerance",10,p.c_str());
 motion_reject=std::clamp((float)GetPrivateProfileIntW(L"MotionBlur",L"VelocityRejection",50,p.c_str()),0.f,100.f);
 mask_mode=std::clamp((int)GetPrivateProfileIntW(L"MotionBlur",L"CharacterMaskMode",2,p.c_str()),0,2);
 mask_strength=std::clamp((float)GetPrivateProfileIntW(L"MotionBlur",L"CharacterProtection",100,p.c_str()),0.f,100.f);
 mask_near=std::clamp((float)GetPrivateProfileIntW(L"MotionBlur",L"CharacterNearDepth",15,p.c_str()),1.f,100.f);
 world_depth=std::clamp((float)GetPrivateProfileIntW(L"MotionBlur",L"WorldDepthRejection",0,p.c_str()),0.f,100.f);
 shutter=std::clamp(shutter,0.f,200.f); reject=std::clamp(reject,1.f,50.f);
}
static void save(){
 auto p=settings(); WritePrivateProfileStringW(L"BleakLondon",L"Preset",std::to_wstring(bleak::preset.load()).c_str(),p.c_str()); WritePrivateProfileStringW(L"BleakLondon",L"Intensity",std::to_wstring(bleak::intensity.load()).c_str(),p.c_str()); WritePrivateProfileStringW(L"BleakLondon",L"CA",std::to_wstring(bleak::ca.load()).c_str(),p.c_str()); WritePrivateProfileStringW(L"BleakLondon",L"Domain",std::to_wstring(bleak::domain.load()).c_str(),p.c_str()); WritePrivateProfileStringW(L"MotionBlur",L"Enabled",enabled?L"1":L"0",p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"Quality",std::to_wstring(quality).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"Shutter",std::to_wstring((int)shutter).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"DepthTolerance",std::to_wstring((int)reject).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"VelocityRejection",std::to_wstring((int)motion_reject).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"CharacterMaskMode",std::to_wstring(mask_mode).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"CharacterProtection",std::to_wstring((int)mask_strength).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"CharacterNearDepth",std::to_wstring((int)mask_near).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"WorldDepthRejection",std::to_wstring((int)world_depth).c_str(),p.c_str());
}
static void overlay(effect_runtime*){
 bool changed=ImGui::Checkbox("Vector Motion Blur",&enabled);
 changed|=ImGui::Combo("MB quality",&quality,"Performance (8)\0Quality (16)\0Original (32)\0");
 changed|=ImGui::SliderFloat("Shutter speed (%)",&shutter,0.f,200.f,"%.0f");
 changed|=ImGui::SliderFloat("Depth tolerance (%)",&reject,1.f,50.f,"%.0f");
 changed|=ImGui::SliderFloat("World depth rejection (%)",&world_depth,0.f,100.f,"%.0f");
 ImGui::TextUnformatted("0% = no depth rejection for any geometry; 100% = original gate.");
 changed|=ImGui::SliderFloat("Velocity rejection (%)",&motion_reject,0.f,100.f,"%.0f");
 const char* modes[]={"Off","All native moving marks","Near player candidate"};
 changed|=ImGui::Combo("Character mask mode",&mask_mode,modes,3);
 changed|=ImGui::SliderFloat("Character protection (%)",&mask_strength,0.f,100.f,"%.0f");
 changed|=ImGui::SliderFloat("Candidate near depth (x1000)",&mask_near,1.f,100.f,"%.0f");
 ImGui::Separator(); ImGui::TextUnformatted("Bleak London | scene LUT");
 const char* bleak_names[]={"Weather","Morning","Midday","Evening","Night"};
 const char* bleak_domains[]={"Direct RGB","Linear RGB (sRGB conversion)"};
 int bp=bleak::preset.load(),bi=bleak::intensity.load(),bc=bleak::ca.load(),bdm=bleak::domain.load();
 bool bleak_changed=ImGui::Combo("Atmosphere",&bp,bleak_names,5);
 bleak_changed|=ImGui::SliderInt("LUT intensity (%)",&bi,0,100);
 bleak_changed|=ImGui::SliderInt("CA (pixels x100)",&bc,0,300);
 bleak_changed|=ImGui::Combo("LUT input",&bdm,bleak_domains,2);
 if(bleak_changed){bleak::preset=bp;bleak::intensity=bi;bleak::ca=bc;bleak::domain=bdm;changed=true;}
 ImGui::TextDisabled("Requires BleakLondon.rgba beside the addon; restart after installing.");
 if(changed)save();
 ImGui::RadioButton("Normal",&debug,0); ImGui::SameLine();
 ImGui::RadioButton("Velocity",&debug,1); ImGui::SameLine();
 ImGui::RadioButton("Depth",&debug,2);
 ImGui::RadioButton("Rejection coverage",&debug,3);
 ImGui::RadioButton("Character mask",&debug,4); ImGui::SameLine(); ImGui::RadioButton("Native moving marks",&debug,5);
 ImGui::TextUnformatted("Post-DLAA | Optimized vector blur");
 ImGui::TextUnformatted("White = protected candidate; raw marks are not player IDs.");
 if(debug==3)ImGui::TextUnformatted("Blue: low motion | red: rejected | green: accepted");
 ImGui::TextUnformatted(status);
}
static void reset(){bleak::reset();vs.Reset();ps.Reset();sampler.Reset();cb.Reset();scratch.Reset();color.Reset();width=height=0;fmt=viewfmt=DXGI_FORMAT_UNKNOWN;reported=false;frame_valid=false;status="Waiting for DLAA delivery";last_status_frame=0;}
static const char* shader=R"HLSL(
Texture2D<float4> Scene:register(t0);
Texture2D<float2> Motion:register(t1);
Texture2D<float> Depth:register(t2);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float2 Size;float Shutter;float Tolerance;float Debug;float VelocityRejection;float MaskMode;float MaskStrength;float NearCut;float MaskAvailable;float MarkThreshold;float WorldDepthRejection;float Samples;float3 Pad;}
struct V{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
V VS(uint id:SV_VertexID){V o;float2 p=float2((id<<1)&2,id&2);o.uv=p;o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}
int2 coord(float2 uv){return clamp(int2(uv*Size),int2(0,0),int2(Size)-1);}
bool finite2(float2 v){return all(isfinite(v));}


Texture2D<float4> Marks:register(t3);
// Native moving-geometry alpha is not a player ID. Candidate mode selects
// the near, central subset of actual marked geometry, not a screen rectangle.
float rawMark(int2 p){return step(MarkThreshold,Marks.Load(int3(p,0)).a);}
float characterMask(int2 p,float2 uv,float z){
 [branch] if(MaskMode<.5||MaskAvailable<.5||!isfinite(z))return 0;
 float marked=rawMark(p);
 [branch] if(marked==0)return 0;
 if(MaskMode<1.5)return marked;
 float nearWeight=smoothstep(NearCut*.5,NearCut,z);
 float radius=length((uv-float2(.5,.60))/float2(.42,.65));
 return marked*nearWeight*(1-smoothstep(.75,1.0,radius));
}

// Global depth gate is independent of moving marks and character protection.
float mb_weight(float z,float d,float2 v,float2 m,float tol,float rejection,float depthStrength,float a){
 float dw=1;
 [branch] if(depthStrength>0){float dd=abs(z-d)/max(max(abs(z),abs(d)),1e-5);float gate=1-smoothstep(tol*.55,tol,dd);dw=lerp(1.0,gate*gate,saturate(depthStrength));}
 [branch] if(rejection<=0)return dw;
 float b=length(m);
 float cosine=dot(v,m)/max(a*b,1e-4);
 float direction=1-smoothstep(-.15,.75,cosine);
 float mag=abs(a-b)/max(max(a,b),1.0);
 float magnitude=smoothstep(.55,.98,mag);
 float stationary=1-smoothstep(.35,1.5,b);
 float conflict=max(direction*.85,max(magnitude*.6,stationary*.85));
 float vw=1-saturate(rejection)*conflict;
 return dw*vw;
}

float4 PS(V i):SV_Target{
 float2 uv=i.pos.xy/Size;int2 p=coord(uv);
 float4 orig=Scene.Load(int3(p,0));float2 v=Motion.Load(int3(p,0));float z=Depth.Load(int3(p,0));
 if(!finite2(v)||!isfinite(z))return orig;
 float cm=characterMask(p,uv,z);
 if(Debug>4.5)return float4((MaskAvailable>.5?rawMark(p):0).xxx,1);
 if(Debug>3.5)return float4(cm.xxx,1);
 float protect=cm*MaskStrength;
 if(Debug<.5&&protect>=.999)return orig;
 if(Debug>1.5&&Debug<2.5)return float4(saturate(log2(1+max(0,z)*1000)/10).xxx,1);
 if(Debug>0.5&&Debug<1.5)return float4(saturate(0.5+v/64),saturate(length(v)/32),1);
 float speed=length(v);if(speed<0.75||Shutter<=0)return Debug>2.5?float4(0,0,1,1):orig;
 float2 delta=v*(Shutter/100);delta*=min(1.0,96.0/max(length(delta),0.001));delta/=Size;
 float4 sum=orig;float weight=1;
 int n=(int)Samples;float invN=1.0/n;
 [loop]for(int k=0;k<n;k++){
  float t=(k+0.5)*invN-0.5;float2 q=uv+delta*t;
  if(any(q<0)||any(q>=1))continue;
  int2 qp=coord(q);float d=Depth.Load(int3(qp,0));float2 m=Motion.Load(int3(qp,0));
  if(!isfinite(d)||!finite2(m))continue;
  float depthStrength=WorldDepthRejection;
  float w=mb_weight(z,d,v,m,Tolerance,VelocityRejection,depthStrength,speed);
  [branch] if(MaskMode>.5&&MaskAvailable>.5&&MaskStrength>0)w*=1-MaskStrength*saturate(abs(cm-characterMask(qp,q,d)));
  [branch] if(w<=0)continue;
  sum+=Scene.Load(int3(qp,0))*w;weight+=w;
 }
 if(Debug>2.5){float coverage=saturate((weight-1)*invN);return float4(1-coverage,coverage,0,1);}
 return float4(lerp((sum/weight).rgb,orig.rgb,protect),orig.a);
}
)HLSL";
static bool init(ID3D11Device* d){
 if(vs&&ps&&sampler&&cb)return true;
 ComPtr<ID3DBlob> vb,pb,err;
 HRESULT hr=D3DCompile(shader,strlen(shader),"UnityEnhanced",nullptr,nullptr,"VS","vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&vb,&err);
 if(FAILED(hr)){note("Vertex shader compilation failed");logf("Enhanced VS compile failed: %s",err?(const char*)err->GetBufferPointer():"");return false;}
 err.Reset();hr=D3DCompile(shader,strlen(shader),"UnityEnhanced",nullptr,nullptr,"PS","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&pb,&err);
 if(FAILED(hr)){note("Pixel shader compilation failed");logf("Enhanced PS compile failed: %s",err?(const char*)err->GetBufferPointer():"");return false;}
 if(FAILED(d->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),nullptr,vs.ReleaseAndGetAddressOf()))||
    FAILED(d->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),nullptr,ps.ReleaseAndGetAddressOf())))return false;
 D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;
 D3D11_BUFFER_DESC bd{};bd.ByteWidth=64;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
 return SUCCEEDED(d->CreateSamplerState(&sd,sampler.ReleaseAndGetAddressOf()))&&SUCCEEDED(d->CreateBuffer(&bd,nullptr,cb.ReleaseAndGetAddressOf()));
}
static ID3D11ShaderResourceView* binding(effect_runtime* rt,const char* name){
 auto t=rt->find_texture_variable("DLSS5_Feed.fx",name);if(!t.handle)return nullptr;
 resource_view v{},s{};rt->get_texture_binding(t,&v,&s);return reinterpret_cast<ID3D11ShaderResourceView*>(v.handle);
}
static bool same_size(ID3D11ShaderResourceView* v,UINT w,UINT h){
 if(!v)return false;ComPtr<ID3D11Resource> r;v->GetResource(&r);ComPtr<ID3D11Texture2D> t;
 if(FAILED(r.As(&t)))return false;D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
 D3D11_SHADER_RESOURCE_VIEW_DESC vd{};v->GetDesc(&vd);
 if(vd.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D)return false;
 const UINT mip=vd.Texture2D.MostDetailedMip;
 return std::max(1u,d.Width>>mip)==w&&std::max(1u,d.Height>>mip)==h&&d.SampleDesc.Count==1;
}
static void apply(effect_runtime* rt,ID3D11DeviceContext* ctx,resource_view target){
 const bool do_blur=debug!=0||(enabled&&shutter>0); const bool do_grade=debug==0&&bleak::active();
 if(!do_blur&&!do_grade){note("Motion blur and grade disabled");return;}
 if(!frame_valid){note("Camera history invalid / cut");return;}
 if(!target.handle){note("No TAA output RTV");return;}
 auto* out=reinterpret_cast<ID3D11RenderTargetView*>(target.handle);
 ComPtr<ID3D11Resource> res;out->GetResource(&res);ComPtr<ID3D11Texture2D> tex;if(FAILED(res.As(&tex))){note("TAA output is not Texture2D");return;}
 D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);D3D11_RENDER_TARGET_VIEW_DESC rd{};out->GetDesc(&rd);
 UINT mip=0,slice=0;
 if(rd.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)mip=rd.Texture2D.MipSlice;
 else if(rd.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY&&rd.Texture2DArray.ArraySize==1){mip=rd.Texture2DArray.MipSlice;slice=rd.Texture2DArray.FirstArraySlice;}
 else {note("Unsupported TAA output view dimension");return;}
 if(td.SampleDesc.Count!=1||mip>=td.MipLevels||slice>=td.ArraySize){note("Unsupported TAA target subresource");return;}
 const UINT w=std::max(1u,td.Width>>mip),h=std::max(1u,td.Height>>mip);
 const UINT src_sub=D3D11CalcSubresource(mip,slice,td.MipLevels);
 auto* mv=binding(rt,"DLSS5_MV");auto* depth=binding(rt,"DLSS5_Depth");
 if(!mv||!depth){note("DLAA guide SRV missing");return;}
 if(!same_size(mv,w,h)||!same_size(depth,w,h)){
  if(strcmp(status,"DLAA guide size/view mismatch")!=0)logf("Enhanced target %ux%u mip %u slice %u format %u view %u runtime %ux%u",w,h,mip,slice,(unsigned)td.Format,(unsigned)rd.ViewDimension,g_width,g_height);
  note("DLAA guide size/view mismatch");return;
 }
 ID3D11ShaderResourceView* marks=nullptr;
 const uint64_t mr=g_motion_res.load();
 if(mr&&mr==g_bound_motion){auto rv=motion_view(rt->get_device(),mr);marks=reinterpret_cast<ID3D11ShaderResourceView*>(rv.handle);if(!same_size(marks,w,h))marks=nullptr;}
 ComPtr<ID3D11Device> d;ctx->GetDevice(&d);if(!init(d.Get())){note("Blur shader/state initialization failed");return;}
 if(!scratch||!color||width!=w||height!=h||fmt!=td.Format||viewfmt!=rd.Format){
  scratch.Reset();color.Reset();D3D11_TEXTURE2D_DESC s{};s.Width=w;s.Height=h;s.MipLevels=1;s.ArraySize=1;s.Format=td.Format;s.SampleDesc.Count=1;s.Usage=D3D11_USAGE_DEFAULT;s.BindFlags=D3D11_BIND_SHADER_RESOURCE;
  HRESULT hr=d->CreateTexture2D(&s,nullptr,&scratch);
  if(FAILED(hr)){if(strcmp(status,"Scratch texture creation failed")!=0)logf("Enhanced scratch HRESULT %08x format %u",(unsigned)hr,(unsigned)td.Format);note("Scratch texture creation failed");return;}
  D3D11_SHADER_RESOURCE_VIEW_DESC sv{};sv.Format=rd.Format;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sv.Texture2D.MipLevels=1;
  hr=d->CreateShaderResourceView(scratch.Get(),&sv,&color);
  if(FAILED(hr)){if(strcmp(status,"Scratch SRV creation failed")!=0)logf("Enhanced SRV HRESULT %08x format %u",(unsigned)hr,(unsigned)rd.Format);note("Scratch SRV creation failed");return;}
  width=w;height=h;fmt=td.Format;viewfmt=rd.Format;
  logf("Enhanced output %ux%u resource %u view %u mips %u array %u subresource %u",w,h,(unsigned)td.Format,(unsigned)rd.Format,td.MipLevels,td.ArraySize,src_sub);
 }
 // The caller has swapped to an isolated D3D11 context state.
 ctx->ClearState();ctx->CopySubresourceRegion(scratch.Get(),0,0,0,0,tex.Get(),src_sub,nullptr);
 float p[16]={(float)width,(float)height,shutter,reject/100.f,(float)debug,motion_reject/100.f,float(mask_mode),mask_strength/100.f,mask_near*.001f,marks?1.f:0.f,.25f,world_depth*.01f,quality==0?8.f:quality==2?32.f:16.f,0.f,0.f,0.f};ctx->UpdateSubresource(cb.Get(),0,nullptr,p,0,0);
 D3D11_VIEWPORT vp{0,0,(float)width,(float)height,0,1};ctx->RSSetViewports(1,&vp);
 ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
 ID3D11Buffer* b=cb.Get();ctx->PSSetConstantBuffers(0,1,&b);ID3D11SamplerState* sm=sampler.Get();ctx->PSSetSamplers(0,1,&sm);
 ID3D11ShaderResourceView* srvs[]={color.Get(),mv,depth,marks};ctx->PSSetShaderResources(0,4,srvs);ctx->OMSetRenderTargets(1,&out,nullptr);
 if(do_blur)ctx->Draw(3,0);
 if(do_grade){
  ctx->OMSetRenderTargets(0,nullptr,nullptr);ID3D11ShaderResourceView* nulls[4]={};ctx->PSSetShaderResources(0,4,nulls);
  if(do_blur)ctx->CopySubresourceRegion(scratch.Get(),0,0,0,0,tex.Get(),src_sub,nullptr);
  bleak::pixel(ctx,d.Get(),color.Get(),out,w,h,wide(g_root+"BleakLondon.rgba"));
 }
 ctx->ClearState();
 if(!reported){reported=true;logf("Unity Enhanced: optimized post-DLAA blur executed %ux%u",width,height);}
 note(marks?"Post-DLAA vector blur | native marks available":"Post-DLAA vector blur | native marks missing (mask bypass)");
}
}
