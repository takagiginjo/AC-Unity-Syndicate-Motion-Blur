#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <cmath>
#include <algorithm>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <imgui.h>
#include <include/reshade.hpp>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <stdexcept>
namespace {
using namespace reshade::api;
using Event = reshade::addon_event;
namespace fs = std::filesystem;
std::mutex mutex;
thread_local bool internal=false;
fs::path output;
std::unordered_set<std::string> dumped;
std::unordered_map<uint64_t, std::vector<std::string>> pipelines;
std::unordered_map<std::string, uint64_t> hits;
const char* phase = "startup";
bool capture = false;
std::unordered_set<std::string> binding_seen;
std::unordered_map<uint64_t,std::string> resources;
std::unordered_map<uint64_t,std::string> views;
void InitResource(device* dev,const resource_desc& desc,const subresource_data*,resource_usage,resource res){
    if(internal)return;
    if(dev->get_api()!=device_api::d3d11 || desc.type!=resource_type::texture_2d)return;
    std::scoped_lock lock(mutex);
    char line[160];std::snprintf(line,sizeof(line),"%ux%u,format=%u,mips=%u,samples=%u,usage=%u",desc.texture.width,desc.texture.height,unsigned(desc.texture.format),unsigned(desc.texture.levels),unsigned(desc.texture.samples),unsigned(desc.usage));
    resources[res.handle]=line;
}
void DestroyResource(device*,resource res){if(internal)return;std::scoped_lock lock(mutex);resources.erase(res.handle);}
void InitView(device* dev,resource res,resource_usage usage,const resource_view_desc& desc,resource_view view){
    if(internal)return;
    if(dev->get_api()!=device_api::d3d11)return;
    std::scoped_lock lock(mutex);
    auto it=resources.find(res.handle);if(it==resources.end())return;
    views[view.handle]="resource="+std::to_string(res.handle)+","+it->second+",view_format="+std::to_string(unsigned(desc.format))+",view_usage="+std::to_string(unsigned(usage));
}
void DestroyView(device*,resource_view view){if(internal)return;std::scoped_lock lock(mutex);views.erase(view.handle);}
std::unordered_map<uint64_t,std::string> current_ps,current_cs,current_vs;
std::unordered_set<std::string> snapshots;
std::unordered_map<std::string,std::vector<unsigned>> velocity_slots;
std::unordered_map<std::string,uint64_t> target_draws;
bool full_capture=false;
using Microsoft::WRL::ComPtr;
ComPtr<ID3D11Texture2D> velocity_target;
std::unordered_set<uint64_t> source_ids;
std::unordered_map<std::string,uint64_t> writer_counts;
std::unordered_set<std::string> sources_seen;
std::unordered_map<std::string,std::vector<unsigned char>> shader_bytes;
std::unordered_set<std::string> writer_dumped;
unsigned writer_drops=0;
std::string native_key(void* shader,const char* prefix){
 auto it=pipelines.find(reinterpret_cast<uintptr_t>(shader));
 if(it!=pipelines.end())for(auto& k:it->second)if(k.starts_with(prefix))return k;
 return "unknown";
}
void dump_writer(const std::string& k){
 if(writer_dumped.size()>=512||writer_dumped.count(k))return;
 auto it=shader_bytes.find(k);if(it==shader_bytes.end())return;
 writer_dumped.insert(k);
 auto& bytes=it->second;std::ofstream b(output/(k+".cso"),std::ios::binary);b.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
 ComPtr<ID3DBlob> dis;if(SUCCEEDED(D3DDisassemble(bytes.data(),bytes.size(),D3D_DISASM_ENABLE_INSTRUCTION_NUMBERING,nullptr,dis.GetAddressOf()))){
 std::ofstream f(output/(k+".asm"),std::ios::binary);f.write(static_cast<const char*>(dis->GetBufferPointer()),dis->GetBufferSize());}
}

std::unordered_set<std::string> resource_edges;
bool snapshot_pending=false;
bool dump_all=false;
unsigned present_ticks=0,arm_tick=0;
struct Capture {ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11Query> ready; std::vector<ComPtr<ID3D11Buffer>> constants;std::vector<unsigned> slots,first,count;std::string name;unsigned tick=0;};
std::vector<Capture> pending;
std::unordered_set<std::string> captured_phases;
void note(const std::string& s){std::ofstream f(output/"capture_status.log",std::ios::app);f<<s<<'\n';}

unsigned capture_serial=0;
bool cameraProducer(const std::string& k){
 return k=="ps_01FF6051_2724"||k=="ps_C4DCA4EC_2724"||k=="ps_D263AFB1_2724";
}
bool known(const std::string& k){
 return cameraProducer(k)||k=="ps_5BB5BF0A_676"||k=="ps_812BDDA6_3760"||k=="ps_46382505_3676"||k=="vs_470AA601_1404"||k=="ps_FBB22BA0_912"||velocity_slots.count(k)!=0;
}
void PushDescriptors(command_list* cmd,shader_stage stages,pipeline_layout,uint32_t,const descriptor_table_update& update){
    if(internal)return;
    if(update.type!=descriptor_type::shader_resource_view && update.type!=descriptor_type::unordered_access_view)return;
    if(!update.descriptors)return;
    std::scoped_lock lock(mutex);if(!capture)return;
    // Record observed binding changes, not a complete per-draw snapshot.
    auto id=cmd->get_native();
    auto* v=static_cast<const resource_view*>(update.descriptors);
    auto record=[&](const std::string& key,const char* stage){
        if(key.empty())return;
        for(uint32_t i=0;i<update.count;++i){
            auto it=views.find(v[i].handle);if(it==views.end())continue;
            std::string line=std::string(phase)+","+key+","+stage+","+std::to_string(unsigned(update.type))+","+std::to_string(update.binding+i)+","+it->second;
            if(binding_seen.size()<100000 && binding_seen.insert(line).second){std::ofstream f(output/"bindings.csv",std::ios::app);f<<line<<'\n';}
        }
    };
    if((stages & shader_stage::pixel)!=shader_stage(0))record(current_ps[id],"ps");
    if((stages & shader_stage::compute)!=shader_stage(0))record(current_cs[id],"cs");
}

uint32_t crc32(const void* data, size_t size) {
    uint32_t crc = ~0u;
    auto bytes = static_cast<const unsigned char*>(data);
    for (size_t i=0; i<size; ++i) {
        crc ^= bytes[i];
        for (int j=0; j<8; ++j) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
const char* stage(pipeline_subobject_type t) {
    switch(t) {
    case pipeline_subobject_type::pixel_shader: return "ps";
    case pipeline_subobject_type::compute_shader: return "cs";
    case pipeline_subobject_type::vertex_shader: return "vs";
    case pipeline_subobject_type::geometry_shader: return "gs";
    case pipeline_subobject_type::hull_shader: return "hs";
    case pipeline_subobject_type::domain_shader: return "ds";
    default: return nullptr;
    }
}
void InitPipeline(device* dev, pipeline_layout, uint32_t count, const pipeline_subobject* objects, pipeline pso) {
    if (dev->get_api() != device_api::d3d11) return;
    std::scoped_lock lock(mutex);
    try {
        auto& keys = pipelines[pso.handle];
        keys.clear();
        for (uint32_t i=0; i<count; ++i) {
            const char* kind = stage(objects[i].type);
            if (!kind || !objects[i].data) continue;
            const auto* shaders = static_cast<const shader_desc*>(objects[i].data);
            for (uint32_t j=0; j<objects[i].count; ++j) {
                const auto& s = shaders[j];
                if (!s.code || s.code_size < 4 || std::memcmp(s.code,"DXBC",4)!=0) continue;
                char name[96]; std::snprintf(name,sizeof(name),"%s_%08X_%zu",kind,crc32(s.code,s.code_size),s.code_size);
                keys.emplace_back(name);
                if (dumped.contains(name)) continue;
                dumped.insert(name);
                if(std::string(kind)=="ps"||std::string(kind)=="vs") {auto p=static_cast<const unsigned char*>(s.code);shader_bytes[name]=std::vector<unsigned char>(p,p+s.code_size);}
                // Discover named motion-vector SRVs through reflection, independent of the hash.
                ID3D11ShaderReflection* refl=nullptr;
                if(SUCCEEDED(D3DReflect(s.code,s.code_size,IID_ID3D11ShaderReflection,reinterpret_cast<void**>(&refl)))){
                    D3D11_SHADER_DESC desc{};
                    if(SUCCEEDED(refl->GetDesc(&desc))){
                        for(UINT b=0;b<desc.BoundResources;++b){
                            D3D11_SHADER_INPUT_BIND_DESC bd{};
                            if(FAILED(refl->GetResourceBindingDesc(b,&bd))||!bd.Name)continue;
                            std::string n=bd.Name;
                            for(auto& ch:n)if(ch>='A'&&ch<='Z')ch=char(ch-'A'+'a');
                            if(bd.Type==D3D_SIT_TEXTURE&&(n.find("motionvector")!=std::string::npos||n.find("motion_vector")!=std::string::npos||n.find("velocity")!=std::string::npos)){
                                velocity_slots[name].push_back(bd.BindPoint);
                                std::ofstream f(output/"velocity_candidates.csv",std::ios::app);f<<name<<','<<bd.Name<<','<<bd.BindPoint<<'\n';
                            }
                        }
                    }
                    refl->Release();
                }
                if(!dump_all&&!known(name)&&std::string(name)!="ps_5BB5BF0A_676")continue;
                std::ofstream binary(output / (std::string(name)+".cso"), std::ios::binary);
                binary.write(static_cast<const char*>(s.code),static_cast<std::streamsize>(s.code_size));
                if (!binary) continue;
                dumped.insert(name);
                ID3DBlob* disassembly = nullptr;
                if (SUCCEEDED(D3DDisassemble(s.code,s.code_size,D3D_DISASM_ENABLE_INSTRUCTION_NUMBERING,nullptr,&disassembly))) {
                    std::ofstream asmfile(output / (std::string(name)+".asm"),std::ios::binary);
                    asmfile.write(static_cast<const char*>(disassembly->GetBufferPointer()),static_cast<std::streamsize>(disassembly->GetBufferSize()));
                    disassembly->Release();
                }
            }
        }
    } catch (...) { reshade::log::message(reshade::log::level::warning,"[AnvilProbe] Shader dump failed."); }
}
void DestroyPipeline(device*, pipeline pso) { std::scoped_lock lock(mutex); pipelines.erase(pso.handle); }
void BindPipeline(command_list* cmd, pipeline_stage stages, pipeline pso) {
    if(internal)return;
    std::scoped_lock lock(mutex);
    auto id=cmd->get_native();
    if((stages & pipeline_stage::vertex_shader)!=pipeline_stage(0))current_vs[id].clear();
    if((stages & pipeline_stage::pixel_shader)!=pipeline_stage(0))current_ps[id].clear();
    if((stages & pipeline_stage::compute_shader)!=pipeline_stage(0))current_cs[id].clear();
    auto it=pipelines.find(pso.handle);
    if(it!=pipelines.end())for(const auto& key:it->second){
        if(key.starts_with("vs_"))current_vs[id]=key;
        if(key.starts_with("ps_"))current_ps[id]=key;
        if(key.starts_with("cs_"))current_cs[id]=key;
        if(capture)++hits[key];
    }
}

// Read native bindings at draw time: actual input/output relationships, not
// merely descriptor changes. Bounded unique signatures, no GPU readback.
void Snapshot(command_list* cmd,bool compute){
    if(internal||cmd->get_device()->get_api()!=device_api::d3d11)return;
    std::scoped_lock lock(mutex);
    if(!capture)return;
    auto id=cmd->get_native();
    auto* ctx=reinterpret_cast<ID3D11DeviceContext*>(id);
    if(!ctx)return;
    // Match actual native shaders, not last bind-event labels.
    ComPtr<ID3D11PixelShader> actual_ps;ComPtr<ID3D11VertexShader> actual_vs;ComPtr<ID3D11ComputeShader> actual_cs;
    if(compute)ctx->CSGetShader(actual_cs.GetAddressOf(),nullptr,nullptr);
    else {ctx->PSGetShader(actual_ps.GetAddressOf(),nullptr,nullptr);ctx->VSGetShader(actual_vs.GetAddressOf(),nullptr,nullptr);}
    const std::string key=compute?native_key(actual_cs.Get(),"cs_"):native_key(actual_ps.Get(),"ps_");
    const std::string vs=native_key(actual_vs.Get(),"vs_");
    // Discover the real MSAA input of extraction. Log all bound texture slots
    // rather than assuming a particular slot/format.
    if(!compute&&key=="ps_5BB5BF0A_676"){
      ID3D11ShaderResourceView* inputs[16]{};ctx->PSGetShaderResources(0,16,inputs);
      for(unsigned i=0;i<16;++i)if(inputs[i]){
        ComPtr<ID3D11Resource> res;inputs[i]->GetResource(res.GetAddressOf());inputs[i]->Release();
        ComPtr<ID3D11Texture2D> tex;if(!res||FAILED(res.As(&tex)))continue;
        D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);
        if(td.SampleDesc.Count<2||td.Width<640||td.Height<360)continue;
        auto rid=reinterpret_cast<uintptr_t>(res.Get());source_ids.insert(rid);
        std::string line=std::string(phase)+","+std::to_string(rid)+","+std::to_string(i)+","+std::to_string(td.Width)+","+std::to_string(td.Height)+","+std::to_string(unsigned(td.Format))+","+std::to_string(td.SampleDesc.Count);
        if(sources_seen.insert(line).second){std::ofstream f(output/"extraction_sources.csv",std::ios::app);f<<line<<'\n';}
      }
    }
    // Record full-size multisampled RT writers BEFORE source discovery too.
    // Offline join on source resource identity, not format alone.
    if(!compute){
      ID3D11RenderTargetView* rt[8]{};ctx->OMGetRenderTargets(8,rt,nullptr);
      for(unsigned i=0;i<8;++i)if(rt[i]){
        ComPtr<ID3D11Resource> res;rt[i]->GetResource(res.GetAddressOf());rt[i]->Release();
        ComPtr<ID3D11Texture2D> tex;if(!res||FAILED(res.As(&tex)))continue;
        D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);
        if(td.SampleDesc.Count<2||td.Width<640||td.Height<360)continue;
        auto rid=reinterpret_cast<uintptr_t>(res.Get());
        std::string line=std::string(phase)+","+std::to_string(rid)+","+std::to_string(i)+","+key+","+vs+","+std::to_string(unsigned(td.Format))+","+std::to_string(td.SampleDesc.Count)+","+(ctx->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE?"immediate":"deferred");
        auto it=writer_counts.find(line);if(it!=writer_counts.end())++it->second;
        else if(writer_counts.size()<60000)writer_counts.emplace(line,1);else ++writer_drops;
        if(source_ids.count(rid)){dump_writer(key);dump_writer(vs);}
      }
    }
    if(key.empty())return;
    bool targeted=known(key)||(!compute&&known(current_vs[id]));
    if(targeted)++target_draws[std::string(phase)+","+key];
    // Check actual bound resources even when the shader is not a named consumer.
    if(!compute&&cameraProducer(key)){
        ComPtr<ID3D11RenderTargetView> rt;ctx->OMGetRenderTargets(1,rt.GetAddressOf(),nullptr);
        if(rt){ComPtr<ID3D11Resource> res;rt->GetResource(res.GetAddressOf());ComPtr<ID3D11Texture2D> tex;
            if(SUCCEEDED(res.As(&tex))){D3D11_TEXTURE2D_DESC td{};tex->GetDesc(&td);
                if(td.Format==DXGI_FORMAT_R10G10B10A2_UNORM&&td.SampleDesc.Count==1&&td.ArraySize==1&&td.MipLevels==1&&td.Width>=640&&td.Height>=360)velocity_target=tex;
            }
        }
    }
    if(!targeted&&!full_capture)return;
    if(snapshots.size()>=60000)return;
    ID3D11ShaderResourceView* srvs[128]{};
    if(compute)ctx->CSGetShaderResources(0,128,srvs);else ctx->PSGetShaderResources(0,128,srvs);
    std::string line=std::string(phase)+","+key+","+ (compute?"cs":current_vs[id])+","+(ctx->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE?"immediate":"deferred");
    bool related=false;
    auto append=[&](const char* label,unsigned slot,ID3D11View* v){
        if(!v)return;
        ID3D11Resource* resource=nullptr;v->GetResource(&resource);
        if(resource){
            if(resource==static_cast<ID3D11Resource*>(velocity_target.Get())){
                related=true;
                std::string edge=std::string(phase)+","+key+","+current_vs[id]+","+label+std::to_string(slot)+","+std::to_string(reinterpret_cast<uintptr_t>(resource))+","+(ctx->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE?"immediate":"deferred");
                if(resource_edges.size()<30000&&resource_edges.insert(edge).second){std::ofstream f(output/"velocity_edges.csv",std::ios::app);f<<edge<<'\n';}
            }
            auto it=resources.find(reinterpret_cast<uintptr_t>(resource));
            if(it!=resources.end())line+=","+std::string(label)+std::to_string(slot)+"="+std::to_string(reinterpret_cast<uintptr_t>(resource))+":"+it->second;
            resource->Release();
        }
    };
    for(unsigned i=0;i<128;i++)if(srvs[i]){append("t",i,srvs[i]);srvs[i]->Release();}
    if(compute){
        ID3D11UnorderedAccessView* u[8]{};ctx->CSGetUnorderedAccessViews(0,8,u);
        for(unsigned i=0;i<8;i++)if(u[i]){append("u",i,u[i]);u[i]->Release();}
    }else{
        ID3D11RenderTargetView* rt[8]{};ID3D11DepthStencilView* ds=nullptr;
        ctx->OMGetRenderTargets(8,rt,&ds);
        for(unsigned i=0;i<8;i++)if(rt[i]){append("rt",i,rt[i]);rt[i]->Release();}
        if(ds){append("depth",0,ds);ds->Release();}
    }
    if((targeted||full_capture||related)&&snapshots.insert(line).second){std::ofstream file(output/"draw_bindings.csv",std::ios::app);file<<line<<'\n';}
}
// Capture the producer output in the same recorded command stream.
// A GPU event query gates readback, including deferred execution.
template<class F> bool CaptureDraw(command_list* cmd,F draw){
    if(internal)return false;
    Snapshot(cmd,false);
    if(cmd->get_device()->get_api()!=device_api::d3d11)return false;
    auto* ctx=reinterpret_cast<ID3D11DeviceContext*>(cmd->get_native());
    if(!ctx)return false;
    std::scoped_lock lock(mutex);
    if(!capture||!snapshot_pending||present_ticks-arm_tick<60||pending.size()>=8)return false;
    auto key=current_ps[cmd->get_native()];
    if(!cameraProducer(key)&&key!="ps_5BB5BF0A_676")return false;
    std::string tag=std::string(phase)+"_"+key;
    if(captured_phases.count(tag))return false;
    ComPtr<ID3D11RenderTargetView> rt;ctx->OMGetRenderTargets(1,rt.GetAddressOf(),nullptr);
    if(!rt)return false;
    ComPtr<ID3D11Resource> res;rt->GetResource(res.GetAddressOf());ComPtr<ID3D11Texture2D> src;
    if(FAILED(res.As(&src)))return false;
    D3D11_TEXTURE2D_DESC td{};src->GetDesc(&td);
    if(td.Format!=DXGI_FORMAT_R10G10B10A2_UNORM||td.SampleDesc.Count!=1||td.ArraySize!=1||td.MipLevels!=1)return false;
    ComPtr<ID3D11Device> dev;ctx->GetDevice(dev.GetAddressOf());
    Capture cap;cap.name=tag+"_"+std::to_string(++capture_serial);cap.tick=present_ticks;
    td.Usage=D3D11_USAGE_STAGING;td.BindFlags=0;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;td.MiscFlags=0;
    D3D11_QUERY_DESC q{};q.Query=D3D11_QUERY_EVENT;
    internal=true;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,cap.tex.GetAddressOf()))||FAILED(dev->CreateQuery(&q,cap.ready.GetAddressOf()))){internal=false;note("allocation failed "+tag);return false;}
    ComPtr<ID3D11DeviceContext1> ctx1;ctx->QueryInterface(IID_PPV_ARGS(ctx1.GetAddressOf()));
    for(UINT i=0;i<14;++i){
        ComPtr<ID3D11Buffer> cb;UINT first=0,count=0;
        if(ctx1)ctx1->PSGetConstantBuffers1(i,1,cb.GetAddressOf(),&first,&count);else ctx->PSGetConstantBuffers(i,1,cb.GetAddressOf());
        if(!cb)continue;
        D3D11_BUFFER_DESC bd{};cb->GetDesc(&bd);
        if(!bd.ByteWidth||bd.ByteWidth>65536)continue;
        bd.Usage=D3D11_USAGE_STAGING;bd.BindFlags=0;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;bd.MiscFlags=0;bd.StructureByteStride=0;
        ComPtr<ID3D11Buffer> dst;if(FAILED(dev->CreateBuffer(&bd,nullptr,dst.GetAddressOf())))continue;
        ctx->CopyResource(dst.Get(),cb.Get());cap.constants.push_back(dst);cap.slots.push_back(i);cap.first.push_back(first);cap.count.push_back(count);
    }
    draw(ctx);
    ctx->CopyResource(cap.tex.Get(),src.Get());
    ctx->End(cap.ready.Get());
    internal=false;
    captured_phases.insert(tag);pending.push_back(std::move(cap));note("recorded "+tag);
    return true;
}
bool Draw(command_list* cmd,uint32_t v,uint32_t n,uint32_t f,uint32_t i){if(v==0xffffffffu){Snapshot(cmd,false);return false;}return CaptureDraw(cmd,[&](ID3D11DeviceContext* ctx){ctx->DrawInstanced(v,n,f,i);});}
bool DrawIndexed(command_list* cmd,uint32_t v,uint32_t n,uint32_t f,int32_t b,uint32_t i){return CaptureDraw(cmd,[&](ID3D11DeviceContext* ctx){ctx->DrawIndexedInstanced(v,n,f,b,i);});}
bool Dispatch(command_list* cmd,uint32_t,uint32_t,uint32_t){Snapshot(cmd,true);return false;}
bool Indirect(command_list* cmd,indirect_command type,resource,uint64_t,uint32_t,uint32_t){Snapshot(cmd,type==indirect_command::dispatch);return false;}
void Present(command_queue*,swapchain* sw,const rect*,const rect*,uint32_t,const rect*){
    if(internal||!sw||sw->get_device()->get_api()!=device_api::d3d11)return;
    std::scoped_lock lock(mutex);++present_ticks;
    for(auto it=pending.begin();it!=pending.end();){
        auto& cap=*it;ComPtr<ID3D11Device> dev;cap.tex->GetDevice(dev.GetAddressOf());
        // Poll the actual owning device rather than relying on swapchain wrapper identity.
        ComPtr<ID3D11DeviceContext> ctx;dev->GetImmediateContext(ctx.GetAddressOf());
        if(!ctx){++it;continue;}
        internal=true;
        BOOL done=FALSE;HRESULT hr=ctx->GetData(cap.ready.Get(),&done,sizeof(done),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr!=S_OK||!done){internal=false;if(FAILED(hr)||present_ticks-cap.tick>600){note("query timeout/failure "+cap.name);it=pending.erase(it);}else ++it;continue;}
        D3D11_TEXTURE2D_DESC td{};cap.tex->GetDesc(&td);D3D11_MAPPED_SUBRESOURCE map{};
        if(SUCCEEDED(ctx->Map(cap.tex.Get(),0,D3D11_MAP_READ,0,&map))){
            std::ofstream raw(output/(cap.name+".rg10"),std::ios::binary),ppm(output/(cap.name+".ppm"),std::ios::binary);
            ppm<<"P6\n"<<td.Width<<" "<<td.Height<<"\n255\n";
            std::ofstream meta(output/(cap.name+".txt"));meta<<td.Width<<" "<<td.Height<<" R10G10B10A2_UNORM post-draw\n";
            for(UINT y=0;y<td.Height;++y){
                auto* row=reinterpret_cast<const uint32_t*>(static_cast<const unsigned char*>(map.pData)+size_t(y)*map.RowPitch);
                raw.write(reinterpret_cast<const char*>(row),size_t(td.Width)*4);
                for(UINT x=0;x<td.Width;++x){
                    float a=float(row[x]&1023u)/1023.f-.5f,b=float((row[x]>>10)&1023u)/1023.f-.5f;
                    float vx=-std::copysign(a*a,a),vy=-std::copysign(b*b,b);
                    unsigned char rgb[3]={static_cast<unsigned char>(std::clamp(.5f+vx*32.f,0.f,1.f)*255.f),static_cast<unsigned char>(std::clamp(.5f+vy*32.f,0.f,1.f)*255.f),static_cast<unsigned char>(std::clamp(std::sqrt(vx*vx+vy*vy)*32.f,0.f,1.f)*255.f)};
                    ppm.write(reinterpret_cast<const char*>(rgb),3);
                }
            }
            ctx->Unmap(cap.tex.Get(),0);note("saved "+cap.name);
            for(size_t j=0;j<cap.constants.size();++j){
                auto* cb=cap.constants[j].Get();D3D11_BUFFER_DESC bd{};cb->GetDesc(&bd);
                if(SUCCEEDED(ctx->Map(cb,0,D3D11_MAP_READ,0,&map))){
                    std::ofstream bin(output/(cap.name+"_b"+std::to_string(cap.slots[j])+".bin"),std::ios::binary);bin.write(static_cast<const char*>(map.pData),bd.ByteWidth);ctx->Unmap(cb,0);
                    meta<<"b"<<cap.slots[j]<<" bytes="<<bd.ByteWidth<<" first16="<<cap.first[j]<<" count16="<<cap.count[j]<<"\n";
                }
            }
        }else note("map failed "+cap.name);
        internal=false;it=pending.erase(it);
    }
}
void Save() {
    // Dump shaders for writers seen before discovery, too.
    {std::ofstream f(output/"msaa_writers.csv",std::ios::app);
    for(const auto& [k,n]:writer_counts){
      f<<k<<','<<n<<'\n';
      auto a=k.find(',');auto b=k.find(',',a+1);auto d=k.find(',',b+1);auto e=k.find(',',d+1);auto g=k.find(',',e+1);
      if(a!=std::string::npos&&b!=std::string::npos&&d!=std::string::npos&&e!=std::string::npos&&g!=std::string::npos){
        auto rid=std::stoull(k.substr(a+1,b-a-1));
        if(source_ids.count(rid)){dump_writer(k.substr(d+1,e-d-1));dump_writer(k.substr(e+1,g-e-1));}
      }
    }
    writer_counts.clear();
    note("writer signature drops="+std::to_string(writer_drops));writer_drops=0;}

    {std::ofstream tf(output/"target_draws.csv",std::ios::app);
    for(const auto& [k,n]:target_draws)tf<<k<<','<<n<<'\n';
    target_draws.clear();}
    std::ofstream f(output / "phase_counts.csv",std::ios::app);
    for (const auto& [key,n]:hits) f << phase << ',' << key << ',' << n << '\n';
    hits.clear();
}
void Overlay(effect_runtime*) {
    std::scoped_lock lock(mutex);
    ImGui::Text("Velocity candidates: %zu | shader dumps: %zu",velocity_slots.size(),dumped.size());
    ImGui::Checkbox("Full producer/consumer capture (slower)",&full_capture);
    ImGui::Text("Camera target: %s | Resource edges: %zu",velocity_target?"found":"waiting",resource_edges.size());
    if(ImGui::Button("Arm capture (60 presents delay)")){snapshot_pending=true;arm_tick=present_ticks;captured_phases.clear();}
    ImGui::Text("MSAA extraction inputs: %zu | writer signatures: %zu",source_ids.size(),writer_counts.size());
    ImGui::Text("Pending GPU captures: %zu",pending.size());
    ImGui::Text("Snapshots: %u%s",capture_serial,snapshot_pending?" (pending)":"");
    for(const auto& [k,n]:target_draws)ImGui::Text("%s: %llu",k.c_str(),static_cast<unsigned long long>(n));
    ImGui::Text("Active capture: %s",capture?phase:"none");
    ImGui::TextUnformatted("Choose a phase, close the overlay, then play for 10-20 seconds.");
    auto begin=[](const char* name) { Save(); phase=name; capture=true; snapshot_pending=true;arm_tick=present_ticks;captured_phases.clear(); };
    if(ImGui::Button("Stationary")) begin("stationary");
    if(ImGui::Button("Running / traversal")) begin("movement");
    if(ImGui::Button("NPC movement, fixed camera")) begin("object_motion");
    if(ImGui::Button("TXAA on")) begin("txaa_on");
    if(ImGui::Button("AA off")) begin("aa_off");
    if(ImGui::Button("Carriages / horses")) begin("vehicles");
    if(ImGui::Button("Camera rotation")) begin("camera_rotation");
    if(ImGui::Button("Motion blur off")) begin("blur_off");
    if(ImGui::Button("Motion blur on")) begin("blur_on");
    if(ImGui::Button("Stop and save")) { Save(); capture=false;snapshot_pending=false; }
    ImGui::TextUnformatted("Output: %LOCALAPPDATA%\\AnvilShaderProbe-v0.5\\<game executable>");
}
}
extern "C" __declspec(dllexport) const char* NAME="AnvilNext DX11 Shader Probe";
extern "C" __declspec(dllexport) const char* DESCRIPTION="Read-only DXBC capture and phase binding counts for Unity and Syndicate.";
extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon, HMODULE reshade_module) {
    if(!reshade::register_addon(addon,reshade_module)) return false;
    try {
        wchar_t local[32768], exe[32768];
        const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
        const DWORD m=GetModuleFileNameW(nullptr,exe,32768);
        if(!n || n>=32768 || !m || m>=32768) throw std::runtime_error("path");
        if(_wcsicmp(fs::path(exe).filename().c_str(),L"ACS.exe")!=0 && _wcsicmp(fs::path(exe).filename().c_str(),L"ACU.exe")!=0) throw std::runtime_error("unsupported executable");
        output=fs::path(local)/L"AnvilShaderProbe-v0.5"/fs::path(exe).stem();
        fs::create_directories(output);
        if(!fs::exists(output/"phase_counts.csv")) {std::ofstream f(output/"phase_counts.csv"); f<<"phase,shader,bind_count\n";}
    } catch (...) { reshade::unregister_addon(addon,reshade_module); return false; }
    reshade::register_event<Event::init_resource>(InitResource);
    reshade::register_event<Event::destroy_resource>(DestroyResource);
    reshade::register_event<Event::init_resource_view>(InitView);
    reshade::register_event<Event::destroy_resource_view>(DestroyView);
    reshade::register_event<Event::push_descriptors>(PushDescriptors);
    reshade::register_event<Event::init_pipeline>(InitPipeline);
    reshade::register_event<Event::destroy_pipeline>(DestroyPipeline);
    reshade::register_event<Event::bind_pipeline>(BindPipeline);
    reshade::register_event<Event::draw>(Draw);
    reshade::register_event<Event::draw_indexed>(DrawIndexed);
    reshade::register_event<Event::dispatch>(Dispatch);
    reshade::register_event<Event::present>(Present);
    reshade::register_event<Event::draw_or_dispatch_indirect>(Indirect);
    reshade::register_overlay("Anvil Shader Probe",Overlay);
    reshade::log::message(reshade::log::level::info,"[AnvilProbe] v0.5 loaded. DX11 read-only capture enabled.");
    return true;
}
extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE reshade_module) {
    reshade::unregister_overlay("Anvil Shader Probe",Overlay);
    reshade::unregister_event<Event::draw>(Draw);
    reshade::unregister_event<Event::draw_indexed>(DrawIndexed);
    reshade::unregister_event<Event::dispatch>(Dispatch);
    reshade::unregister_event<Event::present>(Present);
    reshade::unregister_event<Event::draw_or_dispatch_indirect>(Indirect);
    reshade::unregister_event<Event::bind_pipeline>(BindPipeline);
    reshade::unregister_event<Event::destroy_pipeline>(DestroyPipeline);
    reshade::unregister_event<Event::push_descriptors>(PushDescriptors);
    reshade::unregister_event<Event::destroy_resource_view>(DestroyView);
    reshade::unregister_event<Event::init_resource_view>(InitView);
    reshade::unregister_event<Event::destroy_resource>(DestroyResource);
    reshade::unregister_event<Event::init_resource>(InitResource);
    reshade::unregister_event<Event::init_pipeline>(InitPipeline);
    {std::scoped_lock lock(mutex); try {Save();} catch (...) {} }
    reshade::unregister_addon(addon,reshade_module);
}
