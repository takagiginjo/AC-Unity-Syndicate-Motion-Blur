#pragma once
#include <d3d11.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <cmath>
#include <cstring>
#include <atomic>
namespace native_atmosphere {
using Microsoft::WRL::ComPtr;
static int mie=100,rayleigh=100,tone=100,fog_light=100;
static std::atomic<unsigned> applied{0};
static thread_local bool inside=false;
static thread_local uint32_t current_hash=0;
static bool neutral(){return mie==100&&rayleigh==100&&tone==100&&fog_light==100;}
struct Cache {ComPtr<ID3D11Device> device;ComPtr<ID3D11Buffer> staging,replacement;UINT bytes=0;};
static Cache caches[3];
static void scale(unsigned char*data,unsigned offset,unsigned count,float factor){
 for(unsigned i=0;i<count;i++){float f;memcpy(&f,data+offset+4*i,4);if(std::isfinite(f)){f*=factor;memcpy(data+offset+4*i,&f,4);}}
}
template<class Draw> static bool run(ID3D11DeviceContext*c,uint32_t hash,Draw draw){
 if(inside||neutral()||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
 UINT slot=0,size=0,kind=0;
 if(hash==0x63d56775&&(mie!=100||rayleigh!=100)){slot=8;size=64;kind=0;}
 else if(hash==0x981cf0e6&&tone!=100){slot=5;size=208;kind=1;}
 else if((hash==0x54089ee8||hash==0x580b5b09)&&fog_light!=100){slot=1;size=7424;kind=2;}
 else return false;
 ComPtr<ID3D11Buffer> original;c->PSGetConstantBuffers(slot,1,original.GetAddressOf());if(!original)return false;
 D3D11_BUFFER_DESC desc{};original->GetDesc(&desc);if(desc.ByteWidth!=size)return false;
 // Do not alter subrange-bound buffers, since restoring a plain binding would lose the range.
 ComPtr<ID3D11DeviceContext1> c1;if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(c1.GetAddressOf())))){
 UINT first=0,count=0;ComPtr<ID3D11Buffer> range;c1->PSGetConstantBuffers1(slot,1,range.GetAddressOf(),&first,&count);
 if(first!=0||count<size/16)return false;
 }
 auto &cache=caches[kind];ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 if(cache.device.Get()!=d.Get()||cache.bytes!=size||!cache.staging||!cache.replacement){
 cache=Cache{};cache.device=d;cache.bytes=size;D3D11_BUFFER_DESC bd{};bd.ByteWidth=size;bd.Usage=D3D11_USAGE_STAGING;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 if(FAILED(d->CreateBuffer(&bd,nullptr,cache.staging.GetAddressOf())))return false;
 bd.Usage=D3D11_USAGE_DEFAULT;bd.CPUAccessFlags=0;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
 if(FAILED(d->CreateBuffer(&bd,nullptr,cache.replacement.GetAddressOf())))return false;}
 // Experimental synchronous readback: preserves current-frame weather values.
 c->CopyResource(cache.staging.Get(),original.Get());D3D11_MAPPED_SUBRESOURCE m{};
 if(FAILED(c->Map(cache.staging.Get(),0,D3D11_MAP_READ,0,&m)))return false;
 unsigned char data[7424];memcpy(data,m.pData,size);c->Unmap(cache.staging.Get(),0);
 if(kind==0){scale(data,16,3,rayleigh*.01f);scale(data,32,3,mie*.01f);}
 if(kind==1)scale(data,192,1,tone*.01f);
 if(kind==2){scale(data,6640,3,fog_light*.01f);scale(data,6656,3,fog_light*.01f);}
 c->UpdateSubresource(cache.replacement.Get(),0,nullptr,data,0,0);
 ID3D11Buffer* replacement=cache.replacement.Get();ID3D11Buffer* restore=original.Get();
 inside=true;c->PSSetConstantBuffers(slot,1,&replacement);draw();c->PSSetConstantBuffers(slot,1,&restore);inside=false;++applied;return true;
}
}
