#pragma once
#include <d3d11.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <atomic>
#include <cmath>
#include <cstring>
namespace lighting_director {
using Microsoft::WRL::ComPtr;
static int sun=100,sky=100;
static std::atomic<unsigned> applied{0},skipped{0};
static thread_local bool inside=false;
static ComPtr<ID3D11Device> device;
static ComPtr<ID3D11Buffer> staging,replacement;
static bool target(uint32_t h){return h==0x33abf7c4||h==0xc1cc8be6||h==0xaaa56736;}
static bool run(ID3D11DeviceContext*c,uint32_t hash,UINT x,UINT y,UINT z){
 if(inside||(sun==100&&sky==100)||!target(hash)||!x||!y||!z||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
 constexpr UINT size=448,slot=5;
 ComPtr<ID3D11Buffer> original;c->CSGetConstantBuffers(slot,1,original.GetAddressOf());if(!original){++skipped;return false;}
 D3D11_BUFFER_DESC bd{};original->GetDesc(&bd);if(bd.ByteWidth!=size){++skipped;return false;}
 ComPtr<ID3D11DeviceContext1> c1;UINT first=0,count=0;
 if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(c1.GetAddressOf())))){
 ComPtr<ID3D11Buffer> range;c1->CSGetConstantBuffers1(slot,1,range.GetAddressOf(),&first,&count);if(first||count<size/16){++skipped;return false;}}
 ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 if(device.Get()!=d.Get()||!staging||!replacement){
 device=d;staging.Reset();replacement.Reset();D3D11_BUFFER_DESC st{};st.ByteWidth=size;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 if(FAILED(d->CreateBuffer(&st,nullptr,staging.GetAddressOf()))){++skipped;return false;}
 st.Usage=D3D11_USAGE_DEFAULT;st.CPUAccessFlags=0;st.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
 if(FAILED(d->CreateBuffer(&st,nullptr,replacement.GetAddressOf()))){++skipped;return false;}}
 c->CopyResource(staging.Get(),original.Get());D3D11_MAPPED_SUBRESOURCE m{};
 if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&m))){++skipped;return false;}
 unsigned char data[size];memcpy(data,m.pData,size);c->Unmap(staging.Get(),0);
 auto rgb=[&](unsigned offset,int amount){for(unsigned i=0;i<3;i++){float f;memcpy(&f,data+offset+4*i,4);if(!std::isfinite(f))return false;f*=amount*.01f;memcpy(data+offset+4*i,&f,4);}return true;};
 if(!rgb(16,sky)||!rgb(32,sun)||!rgb(336,sun)){++skipped;return false;}
 c->UpdateSubresource(replacement.Get(),0,nullptr,data,0,0);ID3D11Buffer*r=replacement.Get(),*o=original.Get();
 inside=true;c->CSSetConstantBuffers(slot,1,&r);c->Dispatch(x,y,z);
 if(c1)c1->CSSetConstantBuffers1(slot,1,&o,&first,&count);else c->CSSetConstantBuffers(slot,1,&o);
 inside=false;++applied;return true;
}
}
