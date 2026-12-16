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
namespace atmosphere_capture {
using Microsoft::WRL::ComPtr;
static std::mutex mutex;
static std::unordered_map<uint32_t,std::vector<unsigned char>> shaders;
static size_t cached=0;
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
 folder=name;CreateDirectoryW(folder.c_str(),nullptr);log=_wfopen((folder+L"\\bindings.txt").c_str(),L"w");seen.clear();armed=log!=nullptr;
 if(log)fprintf(log,"ACS atmosphere capture: first fullscreen-like draw per shader, pre-draw CB values\n");
 }
 previous=key;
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
 for(unsigned i=0;i<32;i++)if(srvs[i]){ComPtr<ID3D11Resource> r;srvs[i]->GetResource(r.GetAddressOf());ComPtr<ID3D11Texture2D> t;D3D11_SHADER_RESOURCE_VIEW_DESC vd{};srvs[i]->GetDesc(&vd);if(SUCCEEDED(r.As(&t))){D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);fprintf(log," SRV %u %ux%u fmt=%u\n",i,d.Width,d.Height,unsigned(vd.Format));}srvs[i]->Release();}
 ID3D11Buffer* cb[14]={};c->PSGetConstantBuffers(0,14,cb);ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 for(unsigned i=0;i<14;i++)if(cb[i]){D3D11_BUFFER_DESC desc{};cb[i]->GetDesc(&desc);fprintf(log," CB %u bytes=%u\n",i,desc.ByteWidth);if(pending.size()<512&&desc.ByteWidth<=65536){D3D11_BUFFER_DESC st{};st.ByteWidth=desc.ByteWidth;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ComPtr<ID3D11Buffer> copy;if(SUCCEEDED(d->CreateBuffer(&st,nullptr,copy.GetAddressOf()))){c->CopyResource(copy.Get(),cb[i]);wchar_t suffix[32];swprintf(suffix,32,L"_b%u.bin",i);pending.push_back({copy,folder+L"\\"+stem+suffix,desc.ByteWidth});}}cb[i]->Release();}
 fflush(log);
}
}
