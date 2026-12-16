#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <atomic>
namespace player_probe {
using Microsoft::WRL::ComPtr;
struct Shader {uint32_t hash=0;bool skeletal=false;std::vector<unsigned char> code;};
static std::mutex mutex;
static std::unordered_map<uint64_t,Shader> vs;
static size_t cached=0;
static bool armed=false,previous=false;
static unsigned serial=0,frames=0,draws=0;
static unsigned immediate=0,deferred=0,unknown=0,indirect=0;
static std::atomic<bool> recording{false};
static FILE* log=nullptr;
static std::wstring folder;
static std::unordered_set<uint32_t> dumped;
struct Pending {ComPtr<ID3D11Buffer> staging;std::wstring path;UINT size;};
static std::vector<Pending> pending;
static unsigned copies=0;
static void remember(uint64_t handle,const void*data,size_t n){
 if(!data||!n||n>1024*1024)return;
 Shader s;auto b=static_cast<const unsigned char*>(data);s.hash=2166136261u;
 for(size_t i=0;i<n;i++)s.hash=(s.hash^b[i])*16777619u;
 ComPtr<ID3D11ShaderReflection> r;
 if(SUCCEEDED(D3DReflect(data,n,__uuidof(ID3D11ShaderReflection),reinterpret_cast<void**>(r.GetAddressOf())))){
 D3D11_SHADER_DESC d{};if(SUCCEEDED(r->GetDesc(&d))){
 for(UINT i=0;i<d.InputParameters;i++){D3D11_SIGNATURE_PARAMETER_DESC a{};if(SUCCEEDED(r->GetInputParameterDesc(i,&a))&&a.SemanticName){std::string name=a.SemanticName;for(char&c:name)c=char(std::tolower((unsigned char)c));if(name.find("blend")!=std::string::npos||name.find("bone")!=std::string::npos)s.skeletal=true;}}
 for(UINT i=0;i<d.ConstantBuffers;i++){auto*cb=r->GetConstantBufferByIndex(i);D3D11_SHADER_BUFFER_DESC bd{};if(FAILED(cb->GetDesc(&bd)))continue;for(UINT j=0;j<bd.Variables;j++){D3D11_SHADER_VARIABLE_DESC vd{};if(SUCCEEDED(cb->GetVariableByIndex(j)->GetDesc(&vd))&&vd.Name){std::string name=vd.Name;for(char&c:name)c=char(std::tolower((unsigned char)c));if(name.find("bone")!=std::string::npos||name.find("skin")!=std::string::npos||name.find("joint")!=std::string::npos)s.skeletal=true;}}}
 }}
 std::lock_guard<std::mutex> lock(mutex);auto old=vs.find(handle);if(old!=vs.end())cached-=old->second.code.size();
 if(cached+n<=64*1024*1024){s.code.assign(b,b+n);cached+=n;}vs[handle]=std::move(s);
}
static void forget(uint64_t handle){std::lock_guard<std::mutex> lock(mutex);auto it=vs.find(handle);if(it!=vs.end()){cached-=it->second.code.size();vs.erase(it);}}
static void poll(){
 std::lock_guard<std::mutex> lock(mutex);
 if(armed){if(++frames>=8){armed=false;recording.store(false);if(log){fprintf(log,"END draws=%u immediate=%u deferred=%u unknown_vs=%u indirect=%u pending=%zu\n",draws,immediate,deferred,unknown,indirect,pending.size());fclose(log);log=nullptr;}}}
 bool key=(GetAsyncKeyState(VK_CONTROL)&0x8000)&&(GetAsyncKeyState(VK_F5)&0x8000);
 if(key&&!previous&&!armed&&pending.empty()){
 wchar_t name[96];swprintf(name,96,L"ACS-Player-%llu-%u",(unsigned long long)GetTickCount64(),++serial);
 folder=name;CreateDirectoryW(folder.c_str(),nullptr);log=_wfopen((folder+L"\\draws.txt").c_str(),L"w");
 armed=log!=nullptr;frames=draws=copies=immediate=deferred=unknown=indirect=0;recording.store(armed);dumped.clear();if(log)fprintf(log,"Eight presentation intervals; deferred contexts metadata only. Resource addresses valid only within session; skeletal flag from reflection. CB snapshots before draw.\n");
 }previous=key;
}
static void capture(ID3D11DeviceContext*c,UINT n,UINT instances,UINT first,INT base,bool indexed,bool is_indirect=false){
 const bool imm=c->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE;
 std::lock_guard<std::mutex> lock(mutex);
 if(!armed){if(!imm)return;for(auto it=pending.begin();it!=pending.end();){D3D11_MAPPED_SUBRESOURCE m{};HRESULT hr=c->Map(it->staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);if(hr==DXGI_ERROR_WAS_STILL_DRAWING){++it;continue;}if(SUCCEEDED(hr)){FILE*f=_wfopen(it->path.c_str(),L"wb");if(f){fwrite(m.pData,1,it->size,f);fclose(f);}c->Unmap(it->staging.Get(),0);}it=pending.erase(it);}return;}
 if(!log||draws>=20000||(!is_indirect&&n<24))return;
 if(imm)++immediate;else ++deferred;if(is_indirect)++indirect;
 ComPtr<ID3D11VertexShader> shader;c->VSGetShader(shader.GetAddressOf(),nullptr,nullptr);if(!shader)return;
 auto it=vs.find(reinterpret_cast<uint64_t>(shader.Get()));Shader fallback;if(it==vs.end())++unknown;
 const Shader&s=it==vs.end()?fallback:it->second;
 unsigned id=++draws;ComPtr<ID3D11PixelShader> ps;c->PSGetShader(ps.GetAddressOf(),nullptr,nullptr);
 fprintf(log,"DRAW %u frame=%u vs=%08x skeletal=%d ps=%p indexed=%d count=%u instances=%u first=%u base=%d immediate=%d indirect=%d vs_ptr=%p\n",id,frames,s.hash,int(s.skeletal),(void*)ps.Get(),int(indexed),n,instances,first,base,int(imm),int(is_indirect),(void*)shader.Get());
 ID3D11Buffer* vb[8]={};UINT stride[8]={},offset[8]={};c->IAGetVertexBuffers(0,8,vb,stride,offset);
 for(UINT i=0;i<8;i++)if(vb[i]){D3D11_BUFFER_DESC bd{};vb[i]->GetDesc(&bd);fprintf(log," VB %u ptr=%p bytes=%u stride=%u offset=%u\n",i,(void*)vb[i],bd.ByteWidth,stride[i],offset[i]);vb[i]->Release();}
 ComPtr<ID3D11Buffer> ib;DXGI_FORMAT fmt{};UINT io=0;c->IAGetIndexBuffer(ib.GetAddressOf(),&fmt,&io);if(ib){D3D11_BUFFER_DESC bd{};ib->GetDesc(&bd);fprintf(log," IB ptr=%p bytes=%u format=%u offset=%u\n",(void*)ib.Get(),bd.ByteWidth,unsigned(fmt),io);}
 if(dumped.size()<256&&dumped.insert(s.hash).second&&!s.code.empty()){wchar_t name[32];swprintf(name,32,L"vs_%08x.cso",s.hash);FILE*f=_wfopen((folder+L"\\"+name).c_str(),L"wb");if(f){fwrite(s.code.data(),1,s.code.size(),f);fclose(f);}}
 ID3D11ShaderResourceView* srv[16]={};c->PSGetShaderResources(0,16,srv);
 for(UINT i=0;i<16;i++)if(srv[i]){ComPtr<ID3D11Resource> r;srv[i]->GetResource(r.GetAddressOf());fprintf(log," PS_SRV %u resource=%p\n",i,(void*)r.Get());srv[i]->Release();}
 ID3D11Buffer* cb[14]={};c->VSGetConstantBuffers(0,14,cb);ComPtr<ID3D11Device>d;c->GetDevice(d.GetAddressOf());
 for(UINT i=0;i<14;i++)if(cb[i]){D3D11_BUFFER_DESC bd{};cb[i]->GetDesc(&bd);fprintf(log," VS_CB %u ptr=%p bytes=%u\n",i,(void*)cb[i],bd.ByteWidth);
 if(imm&&s.skeletal&&copies<512&&bd.ByteWidth<=65536){D3D11_BUFFER_DESC st{};st.ByteWidth=bd.ByteWidth;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ComPtr<ID3D11Buffer> copy;if(SUCCEEDED(d->CreateBuffer(&st,nullptr,copy.GetAddressOf()))){c->CopyResource(copy.Get(),cb[i]);wchar_t name[64];swprintf(name,64,L"draw_%05u_b%u.bin",id,i);pending.push_back({copy,folder+L"\\"+name,bd.ByteWidth});++copies;}}
 cb[i]->Release();}
}
}
