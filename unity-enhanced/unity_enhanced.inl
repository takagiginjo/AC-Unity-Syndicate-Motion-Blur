// Unity Enhanced experimental post-DLAA blur. Original upstream hook remains MIT.
using Microsoft::WRL::ComPtr;
namespace enhanced {
static bool enabled=true; static float shutter=50.f, reject=10.f, near_fade=35.f; static int debug=0;
static float reprojection[16]={};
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
 auto p=settings(); enabled=GetPrivateProfileIntW(L"MotionBlur",L"Enabled",1,p.c_str())!=0;
 shutter=(float)GetPrivateProfileIntW(L"MotionBlur",L"Shutter",50,p.c_str());
 reject=(float)GetPrivateProfileIntW(L"MotionBlur",L"DepthTolerance",10,p.c_str());
 near_fade=std::clamp((float)GetPrivateProfileIntW(L"MotionBlur",L"NearDepthFade",35,p.c_str()),1.f,200.f);
 shutter=std::clamp(shutter,0.f,200.f); reject=std::clamp(reject,1.f,50.f);
}
static void save(){
 auto p=settings(); WritePrivateProfileStringW(L"MotionBlur",L"Enabled",enabled?L"1":L"0",p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"Shutter",std::to_wstring((int)shutter).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"DepthTolerance",std::to_wstring((int)reject).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"NearDepthFade",std::to_wstring((int)near_fade).c_str(),p.c_str());
}
static void overlay(effect_runtime*){
 bool changed=ImGui::Checkbox("Classic Camera Motion Blur",&enabled);
 changed|=ImGui::SliderFloat("Shutter speed (%)",&shutter,0.f,200.f,"%.0f");
 changed|=ImGui::SliderFloat("Depth tolerance (%)",&reject,1.f,50.f,"%.0f");
 changed|=ImGui::SliderFloat("Near-depth cutoff (x1000)",&near_fade,1.f,200.f,"%.0f");
 ImGui::TextUnformatted("Lower cutoff = stronger / wider foreground protection.");
 if(changed)save();
 ImGui::RadioButton("Normal",&debug,0); ImGui::SameLine();
 ImGui::RadioButton("Camera motion",&debug,1); ImGui::SameLine();
 ImGui::RadioButton("Depth fade",&debug,2);
 ImGui::RadioButton("Rejection coverage",&debug,3);
 ImGui::TextUnformatted("32 samples | Classic camera + depth fade | Post-DLAA");
 if(debug==3)ImGui::TextUnformatted("Blue: low motion | red: rejected | green: accepted");
 ImGui::TextUnformatted(status);
}
static void reset(){vs.Reset();ps.Reset();sampler.Reset();cb.Reset();scratch.Reset();color.Reset();width=height=0;fmt=viewfmt=DXGI_FORMAT_UNKNOWN;reported=false;frame_valid=false;status="Waiting for DLAA delivery";last_status_frame=0;}
static const char* shader=R"HLSL(
Texture2D<float4> Scene:register(t0);
Texture2D<float> Depth:register(t2);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float2 Size;float Shutter;float Tolerance;float Debug;float NearCut;float2 Pad;float4 M[4];}
struct V{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
V VS(uint id:SV_VertexID){V o;float2 p=float2((id<<1)&2,id&2);o.uv=p;o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}

float depthFade(float z,float nearCut){
 // Both guides use reverse-Z device depth. Larger depth means nearer geometry.
 return 1-smoothstep(nearCut*.25,nearCut,z);
}
float depthWeight(float a,float b,float tolerance,float nearCut){
 if(!isfinite(b)||b<0||b>1)return 0;
 float gap=abs(a-b)/max(max(abs(a),abs(b)),1e-6);
 float similar=1-smoothstep(tolerance*.5,tolerance,gap);
 // Far scenery can blur continuously; reject nearer foreground crossing into it.
 float foreground=saturate((depthFade(a,nearCut)-depthFade(b,nearCut))*2);
 return similar*(1-foreground);
}
float3 gather(float2 uv,float2 travel,float z,float2 outputSize,uint2 depthSize,float tolerance,float nearCut,float3 center,out float coverage){
 float3 sum=0;float total=0,possible=0;
 [loop]for(int k=0;k<32;k++){
  float t=(k+.5)/32.0-.5;
  float2 q=uv+travel*t/outputSize;
  if(any(q<0)||any(q>=1))continue;
  float kernel=1-.25*abs(t)*2;possible+=kernel;
  float d=Depth.Load(int3(clamp(int2(q*depthSize),0,int2(depthSize)-1),0));
  float w=depthWeight(z,d,tolerance,nearCut)*kernel;
  if(w<=.001)continue;
  // Smooth colour sampling for continuous surfaces, point sampling near
  // foreground silhouettes to avoid mixing the protected character with scenery.
  float3 c;
  if(depthFade(d,nearCut)<.95)c=Scene.Load(int3(clamp(int2(q*outputSize),0,int2(outputSize)-1),0)).rgb;
  else c=Scene.SampleLevel(LinearClamp,q,0).rgb;
  sum+=c*w;total+=w;
 }
 coverage=saturate(total/max(possible,.001));
 return total>1e-5?lerp(center,sum/total,smoothstep(.04,.30,coverage)):center;
}

float4 PS(V i):SV_Target{
 float2 uv=i.pos.xy/Size;int2 p=int2(i.pos.xy);
 float4 orig=Scene.Load(int3(p,0));float z=Depth.Load(int3(p,0));
 if(!isfinite(z)||z<0||z>1)return orig;
 float fade=depthFade(z,NearCut);
 if(Debug>1.5&&Debug<2.5)return float4(fade.xxx,1);
 float4 clip=float4(uv*float2(2,-2)+float2(-1,1),z,1);
 float4 prev=float4(dot(M[0],clip),dot(M[1],clip),dot(M[2],clip),dot(M[3],clip));
 if(!all(isfinite(prev))||prev.w<=1e-6)return orig;
 float2 motion=(prev.xy/prev.w*float2(.5,-.5)+.5-uv)*Size;
 if(!all(isfinite(motion)))return orig;
 if(Debug>.5&&Debug<1.5)return float4(saturate(.5+motion/64),saturate(length(motion)/32),1);
 float2 travel=motion*(Shutter/100);
 travel*=min(1,96.0*Size.y/1080/max(length(travel),.001))*fade;
 if(length(travel)<.35||Shutter<=0)return Debug>2.5?float4(0,0,1,1):orig;
 float coverage;float3 result=gather(uv,travel,z,Size,uint2(Size),Tolerance,NearCut,orig.rgb,coverage);
 if(Debug>2.5)return float4(1-coverage,coverage,0,1);
 return float4(result,orig.a);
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
 D3D11_BUFFER_DESC bd{};bd.ByteWidth=96;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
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
 if((!enabled&&debug==0)||(!debug&&shutter<=0)){note("Motion blur disabled");return;}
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
 auto* depth=binding(rt,"DLSS5_Depth");
 if(!depth){note("DLAA depth SRV missing");return;}
 if(!same_size(depth,w,h)){
  if(strcmp(status,"DLAA guide size/view mismatch")!=0)logf("Enhanced target %ux%u mip %u slice %u format %u view %u runtime %ux%u",w,h,mip,slice,(unsigned)td.Format,(unsigned)rd.ViewDimension,g_width,g_height);
  note("DLAA guide size/view mismatch");return;
 }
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
 float p[24]={(float)width,(float)height,shutter,reject/100.f,(float)debug,near_fade*.001f,0,0};memcpy(p+8,reprojection,sizeof(reprojection));ctx->UpdateSubresource(cb.Get(),0,nullptr,p,0,0);
 D3D11_VIEWPORT vp{0,0,(float)width,(float)height,0,1};ctx->RSSetViewports(1,&vp);
 ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
 ID3D11Buffer* b=cb.Get();ctx->PSSetConstantBuffers(0,1,&b);ID3D11SamplerState* sm=sampler.Get();ctx->PSSetSamplers(0,1,&sm);
 ID3D11ShaderResourceView* srvs[]={color.Get(),nullptr,depth};ctx->PSSetShaderResources(0,3,srvs);ctx->OMSetRenderTargets(1,&out,nullptr);ctx->Draw(3,0);
 ctx->ClearState();
 if(!reported){reported=true;logf("Unity Enhanced: 32-sample classic depth-faded post-DLAA blur executed %ux%u",width,height);}
 note("Post-DLAA blur pass active");
}
}
