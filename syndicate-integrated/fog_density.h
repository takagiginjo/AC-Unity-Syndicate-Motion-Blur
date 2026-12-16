#pragma once
#include <d3d11.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <atomic>
#include <cmath>
#include <cstring>
namespace fog_density {
using Microsoft::WRL::ComPtr;
static int density=100, profile=0, albedo=0, smog=0;
static bool neutral(){return density==100&&profile==0&&albedo==0&&smog==0;}
static std::atomic<unsigned> matches{0},applied{0},failed{0};
static thread_local bool inside=false;
static ComPtr<ID3D11Device> device;
static ComPtr<ID3D11Buffer> staging,replacement;
static bool target(uint32_t h){
 switch(h){case 0x96bf4577:case 0xffe5ebc6:case 0x0f465bef:case 0x6a739c90:case 0xe2d25152:case 0xa8be59ab:return true;default:return false;}
}
static bool run(ID3D11DeviceContext*c,uint32_t hash,UINT x,UINT y,UINT z){
 if(inside||!target(hash)||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
 ++matches;if(neutral()||!x||!y||!z)return false;
 constexpr UINT size=5472,slot=6;
 ComPtr<ID3D11Buffer> original;c->CSGetConstantBuffers(slot,1,original.GetAddressOf());if(!original){++failed;return false;}
 D3D11_BUFFER_DESC desc{};original->GetDesc(&desc);if(desc.ByteWidth!=size){++failed;return false;}
 ComPtr<ID3D11DeviceContext1> c1;UINT first=0,count=0;
 if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(c1.GetAddressOf())))){
 ComPtr<ID3D11Buffer> range;c1->CSGetConstantBuffers1(slot,1,range.GetAddressOf(),&first,&count);
 if(first!=0||count<size/16){++failed;return false;}
 }
 ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 if(device.Get()!=d.Get()||!staging||!replacement){
 staging.Reset();replacement.Reset();device=d;
 D3D11_BUFFER_DESC bd{};bd.ByteWidth=size;bd.Usage=D3D11_USAGE_STAGING;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 if(FAILED(d->CreateBuffer(&bd,nullptr,staging.GetAddressOf()))){++failed;return false;}
 bd.Usage=D3D11_USAGE_DEFAULT;bd.CPUAccessFlags=0;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
 if(FAILED(d->CreateBuffer(&bd,nullptr,replacement.GetAddressOf()))){++failed;return false;}
 }
 // Diagnostic build: exact current dispatch data, synchronous readback.
 c->CopyResource(staging.Get(),original.Get());D3D11_MAPPED_SUBRESOURCE m{};
 if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&m))){++failed;return false;}
 unsigned char data[size];memcpy(data,m.pData,size);c->Unmap(staging.Get(),0);
 const float dlcDensity[3]={.008512f,.000955f,.000257f};
 const float dlcAlbedo[3]={.334f,.405f,.453f};
 const float dlcSmog[3]={.899f,.797f,.500f};
 for(unsigned i=0;i<3;i++){float f;memcpy(&f,data+i*4,4);if(!std::isfinite(f)||f<0){++failed;return false;}
 f=(f+(dlcDensity[i]-f)*(profile*.01f))*(density*.01f);memcpy(data+i*4,&f,4);}
 auto blend=[&](unsigned offset,const float* target,int amount){
 if(!amount)return true;
 for(unsigned i=0;i<3;i++){float f;memcpy(&f,data+offset+i*4,4);if(!std::isfinite(f)||f<0)return false;
 f+=(target[i]-f)*(amount*.01f);memcpy(data+offset+i*4,&f,4);}return true;};
 if(!blend(304,dlcAlbedo,albedo)||!blend(320,dlcSmog,smog)){++failed;return false;}
 c->UpdateSubresource(replacement.Get(),0,nullptr,data,0,0);
 ID3D11Buffer* r=replacement.Get();ID3D11Buffer* o=original.Get();
 inside=true;c->CSSetConstantBuffers(slot,1,&r);c->Dispatch(x,y,z);
 if(c1)c1->CSSetConstantBuffers1(slot,1,&o,&first,&count);else c->CSSetConstantBuffers(slot,1,&o);
 inside=false;++applied;return true;
}
}
