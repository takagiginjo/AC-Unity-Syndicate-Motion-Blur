// Unity Enhanced experimental post-DLAA blur. Original upstream hook remains MIT.
using Microsoft::WRL::ComPtr;
namespace enhanced {
static bool enabled=true; static float shutter=50.f, reject=10.f; static int debug=0;
static bool frame_valid=false, reported=false;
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
 shutter=std::clamp(shutter,0.f,200.f); reject=std::clamp(reject,1.f,50.f);
}
static void save(){
 auto p=settings(); WritePrivateProfileStringW(L"MotionBlur",L"Enabled",enabled?L"1":L"0",p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"Shutter",std::to_wstring((int)shutter).c_str(),p.c_str());
 WritePrivateProfileStringW(L"MotionBlur",L"DepthTolerance",std::to_wstring((int)reject).c_str(),p.c_str());
}
static void overlay(effect_runtime*){
 bool changed=ImGui::Checkbox("Vector Motion Blur",&enabled);
 changed|=ImGui::SliderFloat("Shutter speed (%)",&shutter,0.f,200.f,"%.0f");
 changed|=ImGui::SliderFloat("Depth tolerance (%)",&reject,1.f,50.f,"%.0f");
 if(changed)save();
 ImGui::RadioButton("Normal",&debug,0); ImGui::SameLine();
 ImGui::RadioButton("Velocity",&debug,1); ImGui::SameLine();
 ImGui::RadioButton("Depth",&debug,2);
 ImGui::TextUnformatted("32 samples | Post-DLAA | Experimental");
 ImGui::TextUnformatted(reported?"Blur pass has executed":"Waiting for a valid DLAA frame");
}
static void reset(){vs.Reset();ps.Reset();sampler.Reset();cb.Reset();scratch.Reset();color.Reset();width=height=0;fmt=viewfmt=DXGI_FORMAT_UNKNOWN;reported=false;frame_valid=false;}
static const char* shader=R"HLSL(
Texture2D<float4> Scene:register(t0);
Texture2D<float2> Motion:register(t1);
Texture2D<float> Depth:register(t2);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float2 Size;float Shutter;float Tolerance;float Debug;float3 Pad;}
struct V{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
V VS(uint id:SV_VertexID){V o;float2 p=float2((id<<1)&2,id&2);o.uv=p;o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}
int2 coord(float2 uv){return clamp(int2(uv*Size),int2(0,0),int2(Size)-1);}
bool finite2(float2 v){return all(isfinite(v));}
float4 PS(V i):SV_Target{
 float2 uv=i.pos.xy/Size;int2 p=coord(uv);
 float4 orig=Scene.Load(int3(p,0));float2 v=Motion.Load(int3(p,0));float z=Depth.Load(int3(p,0));
 if(!finite2(v)||!isfinite(z))return orig;
 if(Debug>1.5)return float4(saturate(log2(1+max(0,z)*1000)/10).xxx,1);
 if(Debug>0.5)return float4(saturate(0.5+v/64),saturate(length(v)/32),1);
 float speed=length(v);if(speed<0.75||Shutter<=0)return orig;
 float2 delta=v*(Shutter/100);delta*=min(1.0,96.0/max(length(delta),0.001));delta/=Size;
 float4 sum=orig;float weight=1;
 [loop]for(int k=0;k<32;k++){
  float t=(k+0.5)/32.0-0.5;float2 q=uv+delta*t;
  if(any(q<0)||any(q>1))continue;
  int2 qp=coord(q);float d=Depth.Load(int3(qp,0));float2 m=Motion.Load(int3(qp,0));
  if(!isfinite(d)||!finite2(m))continue;
  float dd=abs(z-d)/max(max(abs(z),abs(d)),0.00001);
  float dw=1-smoothstep(Tolerance*0.5,Tolerance,dd);
  float vw=1-smoothstep(max(1.5,speed*0.35),max(4.0,speed*0.95),length(m-v));
  float w=dw*vw;sum+=Scene.SampleLevel(LinearClamp,q,0)*w;weight+=w;
 }
 return float4((sum/weight).rgb,orig.a);
}
)HLSL";
static bool init(ID3D11Device* d){
 if(vs&&ps&&sampler&&cb)return true;
 ComPtr<ID3DBlob> vb,pb,err;
 HRESULT hr=D3DCompile(shader,strlen(shader),"UnityEnhanced",nullptr,nullptr,"VS","vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&vb,&err);
 if(FAILED(hr)){logf("Enhanced VS compile failed: %s",err?(const char*)err->GetBufferPointer():"");return false;}
 err.Reset();hr=D3DCompile(shader,strlen(shader),"UnityEnhanced",nullptr,nullptr,"PS","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&pb,&err);
 if(FAILED(hr)){logf("Enhanced PS compile failed: %s",err?(const char*)err->GetBufferPointer():"");return false;}
 if(FAILED(d->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),nullptr,vs.ReleaseAndGetAddressOf()))||
    FAILED(d->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),nullptr,ps.ReleaseAndGetAddressOf())))return false;
 D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;
 D3D11_BUFFER_DESC bd{};bd.ByteWidth=32;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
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
 return d.Width==w&&d.Height==h&&d.SampleDesc.Count==1&&vd.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D&&vd.Texture2D.MostDetailedMip==0;
}
static void apply(effect_runtime* rt,ID3D11DeviceContext* ctx,resource_view target){
 if((!enabled&&debug==0)||(!debug&&shutter<=0)||!frame_valid||!target.handle)return;
 auto* out=reinterpret_cast<ID3D11RenderTargetView*>(target.handle);
 ComPtr<ID3D11Resource> res;out->GetResource(&res);ComPtr<ID3D11Texture2D> tex;if(FAILED(res.As(&tex)))return;
 D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);D3D11_RENDER_TARGET_VIEW_DESC rd{};out->GetDesc(&rd);
 if(td.SampleDesc.Count!=1||td.ArraySize!=1||td.MipLevels!=1||rd.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D||rd.Texture2D.MipSlice!=0)return;
 if(td.Width!=g_width||td.Height!=g_height)return;
 auto* mv=binding(rt,"DLSS5_MV");auto* depth=binding(rt,"DLSS5_Depth");
 if(!same_size(mv,td.Width,td.Height)||!same_size(depth,td.Width,td.Height))return;
 ComPtr<ID3D11Device> d;ctx->GetDevice(&d);if(!init(d.Get()))return;
 if(!scratch||!color||width!=td.Width||height!=td.Height||fmt!=td.Format||viewfmt!=rd.Format){
  scratch.Reset();color.Reset();D3D11_TEXTURE2D_DESC s=td;s.Usage=D3D11_USAGE_DEFAULT;s.BindFlags=D3D11_BIND_SHADER_RESOURCE;s.CPUAccessFlags=0;s.MiscFlags=0;
  if(FAILED(d->CreateTexture2D(&s,nullptr,&scratch)))return;
  D3D11_SHADER_RESOURCE_VIEW_DESC sv{};sv.Format=rd.Format;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sv.Texture2D.MipLevels=1;
  if(FAILED(d->CreateShaderResourceView(scratch.Get(),&sv,&color)))return;
  width=td.Width;height=td.Height;fmt=td.Format;viewfmt=rd.Format;
 }
 // The caller has swapped to an isolated D3D11 context state.
 ctx->ClearState();ctx->CopyResource(scratch.Get(),tex.Get());
 float p[8]={(float)width,(float)height,shutter,reject/100.f,(float)debug,0,0,0};ctx->UpdateSubresource(cb.Get(),0,nullptr,p,0,0);
 D3D11_VIEWPORT vp{0,0,(float)width,(float)height,0,1};ctx->RSSetViewports(1,&vp);
 ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
 ID3D11Buffer* b=cb.Get();ctx->PSSetConstantBuffers(0,1,&b);ID3D11SamplerState* sm=sampler.Get();ctx->PSSetSamplers(0,1,&sm);
 ID3D11ShaderResourceView* srvs[]={color.Get(),mv,depth};ctx->PSSetShaderResources(0,3,srvs);ctx->OMSetRenderTargets(1,&out,nullptr);ctx->Draw(3,0);
 ctx->ClearState();
 if(!reported){reported=true;logf("Unity Enhanced: 32-sample post-DLAA blur executed %ux%u",width,height);}
}
}
