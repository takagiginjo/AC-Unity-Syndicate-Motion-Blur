#pragma once
#include <cstdio>
#include <vector>
#include <atomic>
namespace bleak {
using Microsoft::WRL::ComPtr;
static std::atomic<int> preset{3}, intensity{0}, ca{0}, domain{0}, bloom{0}, threshold{75}, vignette{0}, vignette_start{45}, ca_start{30}, exposure{0}, contrast{100}, saturation{100}, temperature{0}, bloom_radius{100};
static ComPtr<ID3D11Device> device;
static ComPtr<ID3D11ShaderResourceView> atlas;
static ComPtr<ID3D11SamplerState> sampler;
static ComPtr<ID3D11Buffer> constants;
static ComPtr<ID3D11PixelShader> ps;
static ComPtr<ID3D11ComputeShader> cs;
static ComPtr<ID3D11Texture2D> dest;
static ComPtr<ID3D11ShaderResourceView> dest_srv;
static ComPtr<ID3D11UnorderedAccessView> dest_uav;
static bool attempted=false;
static void reset(){atlas.Reset();sampler.Reset();constants.Reset();ps.Reset();cs.Reset();dest.Reset();dest_srv.Reset();dest_uav.Reset();device.Reset();attempted=false;}
static bool active(){return intensity.load()>0||ca.load()>0||bloom.load()>0||vignette.load()>0||exposure.load()!=0||contrast.load()!=100||saturation.load()!=100||temperature.load()!=0;}
static const char* source=R"HLSL(
Texture2D<float4> Scene:register(t0);
Texture2D<float4> Atlas:register(t1);
SamplerState Linear:register(s0);
RWTexture2D<float4> Dest:register(u0);
cbuffer Params:register(b0){float2 Size;float Preset;float Intensity;float CA;float Domain;float Bloom;float Threshold;float Vignette;float VignetteStart;float CAStart;float Exposure;float Contrast;float Saturation;float Temperature;float BloomRadius;}
float3 ToLinear(float3 x){return lerp(x/12.92,pow((x+.055)/1.055,2.4),step(.04045,x));}
float3 ToDisplay(float3 x){return lerp(x*12.92,1.055*pow(max(x,0),1.0/2.4)-.055,step(.0031308,x));}
float3 Lookup(float3 c){
 float3 p=saturate(c)*31;
 float z=floor(p.b),z2=min(z+1,31);
 float y=(Preset*32+p.g+.5)/160;
 return lerp(Atlas.SampleLevel(Linear,float2((z*32+p.r+.5)/1024,y),0).rgb,Atlas.SampleLevel(Linear,float2((z2*32+p.r+.5)/1024,y),0).rgb,frac(p.b));
}
float3 BloomTap(float2 uv){
 float3 c=max(Scene.SampleLevel(Linear,saturate(uv),0).rgb,0);
 float l=max(c.r,max(c.g,c.b));
 return c*smoothstep(Threshold,Threshold+.20,l);
}
float3 SoftBloom(float2 uv){
 float2 d=3.5*BloomRadius/Size;
 float3 s=0;
 [unroll] for(int i=0;i<8;i++){
 float a=i*0.7853981634;float2 axis=float2(cos(a),sin(a));
 s+=BloomTap(uv+axis*d)*.65+BloomTap(uv+axis*d*2.5)*.35;
 }
 return s*.125;
}
float4 grade(float2 uv){
 float4 src=Scene.SampleLevel(Linear,uv,0);float3 c=src.rgb;
 float2 radial=(uv-.5)*2;float radius=saturate(length(radial)*.70710678);
 if(CA>0){float2 pixelDir=radial*Size;pixelDir/=max(length(pixelDir),.0001);
 float strength=smoothstep(CAStart,1.0,radius);float2 shift=pixelDir*(CA*strength)/Size;
 float2 margin=min(uv,1-uv)*Size;
 shift*=saturate(min(margin.x,margin.y)/max(CA,1.0));
 c.r=Scene.SampleLevel(Linear,uv+shift,0).r;c.b=Scene.SampleLevel(Linear,uv-shift,0).b;}
 if(Intensity>0){float3 base=saturate(c);float3 graded=Domain>.5?ToDisplay(Lookup(ToLinear(base))):Lookup(base);
 c=lerp(c,graded+max(c-1,0)+min(c,0),Intensity);}
 if(Bloom>0)c+=SoftBloom(uv)*Bloom*.25;
 if(Exposure!=0)c*=exp2(Exposure);
 if(Contrast!=1)c=(c-.18)*Contrast+.18;
 if(Saturation!=1){float lum=dot(c,float3(.2126,.7152,.0722));c=lerp(float3(lum,lum,lum),c,Saturation);}
 if(Temperature!=0)c*=float3(1+Temperature*.15,1,1-Temperature*.15);
 if(Vignette>0)c*=1-Vignette*smoothstep(VignetteStart,1.0,radius);
 return float4(c,src.a);
}
float4 PS(float4 pos:SV_Position):SV_Target{return grade(pos.xy/Size);}
[numthreads(8,8,1)] void CS(uint3 id:SV_DispatchThreadID){if(any(id.xy>=uint2(Size)))return;Dest[id.xy]=grade((id.xy+.5)/Size);}
)HLSL";
static bool prepare(ID3D11Device*d,const std::wstring&path,bool compute){
 if(device.Get()!=d){reset();device=d;}
 if(!atlas&&!attempted){
  attempted=true;FILE*f=_wfopen(path.c_str(),L"rb");
  if(f){std::vector<unsigned char> bytes(1024*160*4);size_t n=fread(bytes.data(),1,bytes.size(),f);int extra=fgetc(f);fclose(f);
   if(n==bytes.size()&&extra==EOF){D3D11_TEXTURE2D_DESC td{};td.Width=1024;td.Height=160;td.MipLevels=1;td.ArraySize=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.SampleDesc.Count=1;td.Usage=D3D11_USAGE_IMMUTABLE;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{bytes.data(),4096,0};ComPtr<ID3D11Texture2D> tex;
    if(SUCCEEDED(d->CreateTexture2D(&td,&init,&tex)))d->CreateShaderResourceView(tex.Get(),nullptr,&atlas);
   }
  }
 }
 if(!atlas&&intensity.load()>0)return false;
 if(!sampler){D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;if(FAILED(d->CreateSamplerState(&sd,&sampler)))return false;}
 if(!constants){D3D11_BUFFER_DESC bd{};bd.ByteWidth=64;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;if(FAILED(d->CreateBuffer(&bd,nullptr,&constants)))return false;}
 if((compute&&!cs)||(!compute&&!ps)){ComPtr<ID3DBlob> blob,err;HRESULT hr=D3DCompile(source,strlen(source),"BleakLondon",nullptr,nullptr,compute?"CS":"PS",compute?"cs_5_0":"ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&err);
 if(FAILED(hr)){if(err)OutputDebugStringA((const char*)err->GetBufferPointer());return false;}
 if(compute){if(FAILED(d->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&cs)))return false;}
 else if(FAILED(d->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps)))return false;}
 return true;
}
static void params(ID3D11DeviceContext*ctx,UINT w,UINT h){float p[16]={float(w),float(h),float(preset.load()),atlas?intensity.load()*.01f:0.f,ca.load()*.01f,float(domain.load()),bloom.load()*.01f,threshold.load()*.01f,vignette.load()*.01f,vignette_start.load()*.01f,ca_start.load()*.01f,exposure.load()*.01f,contrast.load()*.01f,saturation.load()*.01f,temperature.load()*.01f,bloom_radius.load()*.01f};ctx->UpdateSubresource(constants.Get(),0,nullptr,p,0,0);}
static bool pixel(ID3D11DeviceContext*ctx,ID3D11Device*d,ID3D11ShaderResourceView*src,ID3D11RenderTargetView*out,UINT w,UINT h,const std::wstring&path){
 if(!active()||!prepare(d,path,false))return false;
 params(ctx,w,h);ID3D11ShaderResourceView* srvs[]={src,atlas.Get()};ID3D11SamplerState*s=sampler.Get();ID3D11Buffer*b=constants.Get();
 ctx->PSSetShader(ps.Get(),nullptr,0);ctx->PSSetShaderResources(0,2,srvs);ctx->PSSetSamplers(0,1,&s);ctx->PSSetConstantBuffers(0,1,&b);ctx->OMSetRenderTargets(1,&out,nullptr);ctx->Draw(3,0);return true;
}
static ID3D11Texture2D* compute(ID3D11DeviceContext*ctx,ID3D11Device*d,ID3D11Texture2D*scene,ID3D11ShaderResourceView**view,const std::wstring&path){
 if(!active()||!scene||!view||!*view||!prepare(d,path,true))return scene;
 D3D11_TEXTURE2D_DESC td{},old{};scene->GetDesc(&td);if(td.SampleDesc.Count!=1||td.ArraySize!=1||td.MipLevels!=1)return scene;
 if(dest)dest->GetDesc(&old);
 if(!dest||!dest_srv||!dest_uav||old.Width!=td.Width||old.Height!=td.Height||old.Format!=td.Format){
 dest.Reset();dest_srv.Reset();dest_uav.Reset();td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;td.Usage=D3D11_USAGE_DEFAULT;td.CPUAccessFlags=0;td.MiscFlags=0;
 if(FAILED(d->CreateTexture2D(&td,nullptr,&dest))||FAILED(d->CreateShaderResourceView(dest.Get(),nullptr,&dest_srv))||FAILED(d->CreateUnorderedAccessView(dest.Get(),nullptr,&dest_uav)))return scene;}
 ctx->ClearState();params(ctx,td.Width,td.Height);ID3D11ShaderResourceView* srvs[]={*view,atlas.Get()};ID3D11SamplerState*s=sampler.Get();ID3D11Buffer*b=constants.Get();ID3D11UnorderedAccessView*u=dest_uav.Get();
 ctx->CSSetShader(cs.Get(),nullptr,0);ctx->CSSetShaderResources(0,2,srvs);ctx->CSSetSamplers(0,1,&s);ctx->CSSetConstantBuffers(0,1,&b);ctx->CSSetUnorderedAccessViews(0,1,&u,nullptr);ctx->Dispatch((td.Width+7)/8,(td.Height+7)/8,1);ctx->ClearState();*view=dest_srv.Get();return dest.Get();
}
}
