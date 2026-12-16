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
#include <imgui.h>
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
static std::atomic<bool> isolate{false}, draining{false}, requested{false};
static unsigned last_error=0, seen_total=0, rejected=0;
static bool broad=true;
static std::atomic<unsigned> selected{0}, suppressed{0};
struct Mesh {uint32_t hash;UINT bytes,stride,offset,indexBytes,indexOffset,n,first;INT base;
 bool operator==(const Mesh&o)const{return hash==o.hash&&bytes==o.bytes&&stride==o.stride&&offset==o.offset&&indexBytes==o.indexBytes&&indexOffset==o.indexOffset&&n==o.n&&first==o.first&&base==o.base;}};
static std::vector<Mesh> candidates;
static bool target(uint32_t hash){switch(hash){case 0xd5a2cd14:case 0x82bda866:case 0xdded0c8f:case 0xb750e4d9:case 0x3274b2fa:case 0x9c1365a4:return true;default:return false;}}
static bool mesh_key(ID3D11DeviceContext*c,uint32_t hash,UINT n,UINT first,INT base,Mesh&key){
 ComPtr<ID3D11Buffer> vb,ib;UINT stride=0,offset=0,io=0;DXGI_FORMAT fmt{};
 c->IAGetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);c->IAGetIndexBuffer(ib.GetAddressOf(),&fmt,&io);
 if(!vb||!ib)return false;D3D11_BUFFER_DESC v{},i{};vb->GetDesc(&v);ib->GetDesc(&i);
 key={hash,v.ByteWidth,stride,offset,i.ByteWidth,io,n,first,base};return true;
}
static bool hide(ID3D11DeviceContext*c,UINT n,UINT first,INT base){
 if(!isolate.load())return false;
 std::lock_guard<std::mutex> lock(mutex);
 unsigned index=selected.load();if(index>=candidates.size())return false;
 ComPtr<ID3D11VertexShader> shader;c->VSGetShader(shader.GetAddressOf(),nullptr,nullptr);
 auto it=vs.find(reinterpret_cast<uint64_t>(shader.Get()));if(it==vs.end()||(!target(it->second.hash)&&!it->second.skeletal))return false;
 Mesh key{};if(!mesh_key(c,it->second.hash,n,first,base,key)||!(key==candidates[index]))return false;
 ++suppressed;return true;
}
static void overlay(){
 ImGui::Separator();ImGui::TextUnformatted("Player mesh diagnostic");
 std::lock_guard<std::mutex> lock(mutex);
 if(ImGui::Button("Capture player meshes")) requested.store(true);
 ImGui::SameLine();ImGui::Checkbox("Include all skeletal shaders",&broad);
 ImGui::Text("Capture: %s | frame %u/30 | sessions %u",armed?"recording":(requested.load()?"queued":"idle"),frames,serial);
 ImGui::Text("Seen %u | accepted %u | filtered %u | pending %u | error %u",seen_total,draws,rejected,unsigned(pending.size()),last_error);
 ImGui::Text("Candidate signatures: %u",unsigned(candidates.size()));
 int index=int(selected.load());int maximum=candidates.empty()?0:int(candidates.size()-1);
 if(index>maximum){index=maximum;selected.store(unsigned(index));}
 if(ImGui::SliderInt("Candidate index",&index,0,maximum)){selected.store(unsigned(index));suppressed.store(0);}
 bool on=isolate.load();if(ImGui::Checkbox("Hide selected mesh (diagnostic only)",&on))isolate.store(on);
 if(!candidates.empty()){const auto&m=candidates[index];ImGui::Text("VS %08x | indices %u | VB %u | IB %u",m.hash,m.n,m.bytes,m.indexBytes);}
 ImGui::Text("Suppressed draws: %u",suppressed.load());
 if(ImGui::Button("Restore all meshes"))isolate.store(false);
 ImGui::TextDisabled("Ctrl+F5 or Capture player meshes; output next to ACS.exe.");
}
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
 if(armed){if(++frames>=30){armed=false;recording.store(false);if(log){fprintf(log,"END draws=%u immediate=%u deferred=%u unknown_vs=%u indirect=%u pending=%zu seen=%u rejected=%u\n",draws,immediate,deferred,unknown,indirect,pending.size(),seen_total,rejected);fclose(log);log=nullptr;}}}
 bool key=(GetAsyncKeyState(VK_CONTROL)&0x8000)&&(GetAsyncKeyState(VK_F5)&0x8000);
 if(key&&!previous)requested.store(true);
 if(requested.load()&&!armed){
 requested.store(false);pending.clear();draining.store(false);last_error=0;
 wchar_t name[96];swprintf(name,96,L"ACS-Player-%llu-%u",(unsigned long long)GetTickCount64(),++serial);
 folder=name;wchar_t exe[32768]={};DWORD len=GetModuleFileNameW(nullptr,exe,32768);if(len&&len<32768){std::wstring path(exe,len);auto pos=path.find_last_of(L"\\/");if(pos!=std::wstring::npos)folder=path.substr(0,pos+1)+name;}if(!CreateDirectoryW(folder.c_str(),nullptr)){DWORD err=GetLastError();if(err!=ERROR_ALREADY_EXISTS)last_error=err;}log=_wfopen((folder+L"\\draws.txt").c_str(),L"w");if(!log&&!last_error)last_error=GetLastError()?GetLastError():ERROR_OPEN_FAILED;
 armed=log!=nullptr;isolate.store(false);candidates.clear();selected.store(0);suppressed.store(0);frames=draws=copies=immediate=deferred=unknown=indirect=seen_total=rejected=0;recording.store(armed);dumped.clear();if(log)fprintf(log,"Thirty presentation intervals; targeted or reflected skeletal vertex shaders; deferred contexts metadata only. Resource addresses valid only within session; skeletal flag from reflection. CB snapshots before draw.\n");
 }previous=key;
}
static void capture(ID3D11DeviceContext*c,UINT n,UINT instances,UINT first,INT base,bool indexed,bool is_indirect=false){
 if(!recording.load()&&!draining.load())return;
 const bool imm=c->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE;
 std::lock_guard<std::mutex> lock(mutex);
 if(!armed){if(!imm)return;for(auto it=pending.begin();it!=pending.end();){D3D11_MAPPED_SUBRESOURCE m{};HRESULT hr=c->Map(it->staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);if(hr==DXGI_ERROR_WAS_STILL_DRAWING){++it;continue;}if(SUCCEEDED(hr)){FILE*f=_wfopen(it->path.c_str(),L"wb");if(f){fwrite(m.pData,1,it->size,f);fclose(f);}c->Unmap(it->staging.Get(),0);}it=pending.erase(it);}draining.store(!pending.empty());return;}
 if(!log||draws>=20000||(!is_indirect&&n<24))return;
 if(imm)++immediate;else ++deferred;if(is_indirect)++indirect;
 ComPtr<ID3D11VertexShader> shader;c->VSGetShader(shader.GetAddressOf(),nullptr,nullptr);if(!shader)return;
 auto it=vs.find(reinterpret_cast<uint64_t>(shader.Get()));Shader fallback;if(it==vs.end())++unknown;
 const Shader&s=it==vs.end()?fallback:it->second;
 ++seen_total;if(!target(s.hash)&&!(broad&&s.skeletal)){++rejected;return;}
 if(indexed&&!is_indirect){Mesh key{};if(mesh_key(c,s.hash,n,first,base,key)){auto found=std::find(candidates.begin(),candidates.end(),key);if(found==candidates.end()&&candidates.size()<4096){fprintf(log,"CANDIDATE %u VS=%08x count=%u first=%u base=%d VB=%u IB=%u\n",unsigned(candidates.size()),key.hash,key.n,key.first,key.base,key.bytes,key.indexBytes);candidates.push_back(key);}}}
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
 if(imm&&s.skeletal&&copies<512&&bd.ByteWidth<=65536){D3D11_BUFFER_DESC st{};st.ByteWidth=bd.ByteWidth;st.Usage=D3D11_USAGE_STAGING;st.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ComPtr<ID3D11Buffer> copy;if(SUCCEEDED(d->CreateBuffer(&st,nullptr,copy.GetAddressOf()))){c->CopyResource(copy.Get(),cb[i]);wchar_t name[64];swprintf(name,64,L"draw_%05u_b%u.bin",id,i);pending.push_back({copy,folder+L"\\"+name,bd.ByteWidth});++copies;draining.store(true);}}
 cb[i]->Release();}
}
}
