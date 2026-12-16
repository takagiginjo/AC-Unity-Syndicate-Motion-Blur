#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <windows.h>
#include <cstdio>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <mutex>
#include <string>
#include <cstring>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <cstdint>
namespace atmosphere_capture {
using Microsoft::WRL::ComPtr;
static std::mutex mutex;
static std::unordered_map<uint32_t,std::vector<unsigned char>> shaders;
static size_t cached=0;
static std::unordered_map<uint64_t,uint32_t> compute_hashes;
static std::unordered_set<uint32_t> cs_seen;
static unsigned cs_calls=0;
static void remember_cs(uint64_t handle,const void*data,size_t n){if(!data||!n)return;auto b=static_cast<const unsigned char*>(data);uint32_t hash=2166136261u;for(size_t i=0;i<n;i++)hash=(hash^b[i])*16777619u;std::lock_guard<std::mutex> lock(mutex);compute_hashes[handle]=hash;if(!shaders.count(hash)&&n<=1024*1024&&cached+n<=64*1024*1024){shaders[hash].assign(b,b+n);cached+=n;}}
static void forget_cs(uint64_t handle){std::lock_guard<std::mutex> lock(mutex);compute_hashes.erase(handle);}
struct Pending {ComPtr<ID3D11Buffer> buffer; std::wstring path; unsigned size;};
static std::vector<Pending> pending;
static std::unordered_set<uint32_t> seen;
static FILE *log=nullptr;
static std::wstring folder;
static bool armed=false,previous=false;
static unsigned captures=0;
static void remember(uint32_t hash,const void*data,size_t n){
 if(!data||!n||n>1024*1024)return;std::lock_guard<std::mutex> lock(mutex);
 if(shaders.count(hash)||cached+n>64*1024*1024)return;
 auto b=static_cast<const unsigned char*>(data);shaders[hash]={};shaders[hash].assign(b,b+n);cached+=n;
}
static void poll(){
 std::lock_guard<std::mutex> lock(mutex);
 if(armed){armed=false;if(log){fprintf(log,"END_CAPTURE pending=%zu\n",pending.size());fflush(log);}}
 bool key=(GetAsyncKeyState(VK_CONTROL)&0x8000)&&(GetAsyncKeyState(VK_F6)&0x8000);
 if(key&&!previous&&pending.empty()){
 if(log){fclose(log);log=nullptr;}
 wchar_t name[96];swprintf(name,96,L"ACS-Atmosphere-%llu-%u",(unsigned long long)GetTickCount64(),++captures);
 folder=name;CreateDirectoryW(folder.c_str(),nullptr);log=_wfopen((folder+L"\\bindings.txt").c_str(),L"w");seen.clear();cs_seen.clear();cs_calls=0;armed=log!=nullptr;
 if(log)fprintf(log,"ACS atmosphere capture: PS fullscreen and CS dispatch capture, pre-pass CB values\n");
 }
 previous=key;
}

static void reflection(uint32_t hash){
 auto it=shaders.find(hash);if(it==shaders.end())return;
 ComPtr<ID3D11ShaderReflection> r;
 if(FAILED(D3DReflect(it->second.data(),it->second.size(),__uuidof(ID3D11ShaderReflection),reinterpret_cast<void**>(r.GetAddressOf()))))return;
 D3D11_SHADER_DESC sd{};if(FAILED(r->GetDesc(&sd)))return;
 for(UINT i=0;i<sd.ConstantBuffers;i++){auto*cb=r->GetConstantBufferByIndex(i);D3D11_SHADER_BUFFER_DESC bd{};if(FAILED(cb->GetDesc(&bd)))continue;
 D3D11_SHADER_INPUT_BIND_DESC bind{};UINT slot=999;if(bd.Name&&SUCCEEDED(r->GetResourceBindingDescByName(bd.Name,&bind)))slot=bind.BindPoint;
 fprintf(log," REFLECT b%u %s size=%u\n",slot,bd.Name?bd.Name:"?",bd.Size);
 for(UINT j=0;j<bd.Variables;j++){auto*v=cb->GetVariableByIndex(j);D3D11_SHADER_VARIABLE_DESC vd{};if(SUCCEEDED(v->GetDesc(&vd)))fprintf(log,"  VAR %s offset=%u size=%u\n",vd.Name?vd.Name:"?",vd.StartOffset,vd.Size);}
 }
}
static void describe(ID3D11Resource*r,const char*kind,unsigned slot,unsigned format){
 if(!r)return;ComPtr<ID3D11Texture3D> t3;ComPtr<ID3D11Texture2D> t2;
 if(SUCCEEDED(r->QueryInterface(IID_PPV_ARGS(t3.GetAddressOf())))){D3D11_TEXTURE3D_DESC d{};t3->GetDesc(&d);fprintf(log," %s %u TEX3D %ux%ux%u fmt=%u resource=%p\n",kind,slot,d.Width,d.Height,d.Depth,format,(void*)r);}
 else if(SUCCEEDED(r->QueryInterface(IID_PPV_ARGS(t2.GetAddressOf())))){D3D11_TEXTURE2D_DESC d{};t2->GetDesc(&d);fprintf(log," %s %u TEX2D %ux%u array=%u fmt=%u resource=%p\n",kind,slot,d.Width,d.Height,d.ArraySize,format,(void*)r);}
 else fprintf(log," %s %u OTHER resource=%p\n",kind,slot,(void*)r);
}
static void dispatch(ID3D11DeviceContext*c,unsigned x,unsigned y,unsigned z){
 if(c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return;
 std::lock_guard<std::mutex> lock(mutex);if(!armed||!log||cs_calls>=512)return;
 ComPtr<ID3D11ComputeShader> sh;c->CSGetShader(sh.GetAddressOf(),nullptr,nullptr);if(!sh)return;
 auto hit=compute_hashes.find(reinterpret_cast<uint64_t>(sh.Get()));if(hit==compute_hashes.end())return;
 uint32_t hash=hit->second;bool first=cs_seen.size()<128&&cs_seen.insert(hash).second;
 ++cs_calls;fprintf(log,"CS %08x dispatch=%u,%u,%u first=%d\n",hash,x,y,z,int(first));
 ID3D11ShaderResourceView* srvs[32]={};c->CSGetShaderResources(0,32,srvs);
 for(unsigned i=0;i<32;i++)if(srvs[i]){ComPtr<ID3D11Resource> r;srvs[i]->GetResource(r.GetAddressOf());D3D11_SHADER_RESOURCE_VIEW_DESC vd{};srvs[i]->GetDesc(&vd);describe(r.Get(),"CS_SRV",i,unsigned(vd.Format));srvs[i]->Release();}
 ID3D11UnorderedAccessView* uavs[8]={};c->CSGetUnorderedAccessViews(0,8,uavs);
 for(unsigned i=0;i<8;i++)if(uavs[i]){ComPtr<ID3D11Resource> r;uavs[i]->GetResource(r.GetAddressOf());D3D11_UNORDERED_ACCESS_VIEW_DESC vd{};uavs[i]->GetDesc(&vd);describe(r.Get(),"CS_UAV",i,unsigned(vd.Format));uavs[i]->Release();}
 if(!first)return;
 wchar_t stem[40];swprintf(stem,40,L"cs_%08x",hash);
 auto blob=shaders.find(hash);if(blob!=shaders.end()){FILE*f=_wfopen((folder+L"\\"+stem+L".cso").c_str(),L"wb");if(f){fwrite(blob->second.data(),1,blob->second.size(),f);fclose(f);}}
 reflection(hash);
 ID3D11Buffer* cb[14]={};c->CSGetConstantBuffers(0,14,cb);ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 for(unsigned i=0;i<14;i++)if(cb[i]){D3D11_BUFFER_DESC desc{};cb[i]->GetDesc(&desc);fprintf(log," CS_CB %u bytes=%u\n",i,desc.ByteWidth);if(pending.size()<1024&&desc.ByteWidth<=65536){D3D11_BUFFER_DESC st{};st.ByteWidth=desc.ByteWidth;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ComPtr<ID3D11Buffer> copy;if(SUCCEEDED(d->CreateBuffer(&st,nullptr,copy.GetAddressOf()))){c->CopyResource(copy.Get(),cb[i]);wchar_t suffix[32];swprintf(suffix,32,L"_b%u.bin",i);pending.push_back({copy,folder+L"\\"+stem+suffix,desc.ByteWidth});}}cb[i]->Release();}
 fflush(log);
}

static void draw(ID3D11DeviceContext*c,uint32_t hash){
 if(!hash||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return;
 std::lock_guard<std::mutex> lock(mutex);
 // Readback is deferred to later game draws; DO_NOT_WAIT avoids forcing a GPU stall.
 if(!armed){for(auto it=pending.begin();it!=pending.end();){D3D11_MAPPED_SUBRESOURCE m{};HRESULT hr=c->Map(it->buffer.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);if(hr==DXGI_ERROR_WAS_STILL_DRAWING){++it;continue;}if(SUCCEEDED(hr)){FILE*f=_wfopen(it->path.c_str(),L"wb");if(f){fwrite(m.pData,1,it->size,f);fclose(f);}c->Unmap(it->buffer.Get(),0);}it=pending.erase(it);}return;}
 if(!log||seen.size()>=128||seen.count(hash))return;
 ComPtr<ID3D11RenderTargetView> rt; c->OMGetRenderTargets(1,rt.GetAddressOf(),nullptr);if(!rt)return;
 ComPtr<ID3D11Resource> resource;rt->GetResource(resource.GetAddressOf());ComPtr<ID3D11Texture2D> tex;if(FAILED(resource.As(&tex)))return;
 D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);if(td.Width<640||td.Height<360||td.Width==td.Height)return;
 seen.insert(hash);fprintf(log,"PS %08x RT %ux%u fmt=%u\n",hash,td.Width,td.Height,unsigned(td.Format));
 wchar_t stem[32];swprintf(stem,32,L"%08x",hash);
 auto sh=shaders.find(hash);if(sh!=shaders.end()){FILE*f=_wfopen((folder+L"\\"+stem+L".cso").c_str(),L"wb");if(f){fwrite(sh->second.data(),1,sh->second.size(),f);fclose(f);}}
 ID3D11ShaderResourceView* srvs[32]={};c->PSGetShaderResources(0,32,srvs);
 for(unsigned i=0;i<32;i++)if(srvs[i]){ComPtr<ID3D11Resource> r;srvs[i]->GetResource(r.GetAddressOf());ComPtr<ID3D11Texture2D> t;D3D11_SHADER_RESOURCE_VIEW_DESC vd{};srvs[i]->GetDesc(&vd);describe(r.Get(),"PS_SRV",i,unsigned(vd.Format));srvs[i]->Release();}
 reflection(hash);
 ID3D11Buffer* cb[14]={};c->PSGetConstantBuffers(0,14,cb);ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 for(unsigned i=0;i<14;i++)if(cb[i]){D3D11_BUFFER_DESC desc{};cb[i]->GetDesc(&desc);fprintf(log," CB %u bytes=%u\n",i,desc.ByteWidth);if(pending.size()<512&&desc.ByteWidth<=65536){D3D11_BUFFER_DESC st{};st.ByteWidth=desc.ByteWidth;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ComPtr<ID3D11Buffer> copy;if(SUCCEEDED(d->CreateBuffer(&st,nullptr,copy.GetAddressOf()))){c->CopyResource(copy.Get(),cb[i]);wchar_t suffix[32];swprintf(suffix,32,L"_b%u.bin",i);pending.push_back({copy,folder+L"\\"+stem+suffix,desc.ByteWidth});}}cb[i]->Release();}
 fflush(log);
}
}
