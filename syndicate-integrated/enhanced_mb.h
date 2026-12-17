// Original enhancement to Gabarsolon's MIT-licensed acsyndicate.
using Microsoft::WRL::ComPtr;
#include "bleak_london.h"
namespace vector_mb {
std::atomic<int> enabled{1}, shutter{50}, tolerance{10}, debug{0}, motion_reject{50}, mask_mode{2}, mask_strength{100}, mask_near{15}, world_depth{0}, quality{1}, mark_threshold{25}, mask_tightness{35};
std::atomic<unsigned> frames{0};
static ComPtr<ID3D11ComputeShader> cs;
static ComPtr<ID3D11Buffer> constants;
static ComPtr<ID3D11Texture2D> output;
static ComPtr<ID3D11ShaderResourceView> output_srv;
static ComPtr<ID3D11UnorderedAccessView> output_uav;
static ComPtr<ID3D11Device> device;
static const char* last_status="";
static void status(const char* s) {
 if(strcmp(last_status,s)!=0){last_status=s;log_line("Syndicate Enhanced: %s",s);}
}
static void reset(){
 bleak::reset();
 output_srv.Reset();output_uav.Reset();output.Reset();constants.Reset();cs.Reset();device.Reset();
}
static bool prepare(const D3D11_TEXTURE2D_DESC& d){
 if(device.Get()!=g_device){reset();device=g_device;}
 if(!cs){
  HRESULT hr=g_device->CreateComputeShader(enhanced_mb_cs,sizeof(enhanced_mb_cs),nullptr,cs.GetAddressOf());
  if(FAILED(hr)){status("compute shader initialization failed");return false;}
 }
 if(!constants){
  D3D11_BUFFER_DESC cb{};cb.ByteWidth=64;cb.Usage=D3D11_USAGE_DEFAULT;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
  if(FAILED(g_device->CreateBuffer(&cb,nullptr,constants.GetAddressOf()))){status("constant buffer initialization failed");return false;}
 }
 D3D11_TEXTURE2D_DESC old{};if(output)output->GetDesc(&old);
 if(!output||!output_srv||!output_uav||old.Width!=d.Width||old.Height!=d.Height||old.Format!=d.Format){
  output_srv.Reset();output_uav.Reset();output.Reset();
  D3D11_TEXTURE2D_DESC td=d;td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;td.Usage=D3D11_USAGE_DEFAULT;td.CPUAccessFlags=0;td.MiscFlags=0;
  if(FAILED(g_device->CreateTexture2D(&td,nullptr,output.GetAddressOf()))||
     FAILED(g_device->CreateShaderResourceView(output.Get(),nullptr,output_srv.GetAddressOf()))||
     FAILED(g_device->CreateUnorderedAccessView(output.Get(),nullptr,output_uav.GetAddressOf()))){
    output_srv.Reset();output_uav.Reset();output.Reset();status("output allocation failed");return false;
  }
  log_line("Syndicate Enhanced: blur target %ux%u format %u; vectors %ux%u",d.Width,d.Height,unsigned(d.Format),g_width,g_height);
 }
 return true;
}
static ID3D11Texture2D* apply(ID3D11DeviceContext* ctx,ID3D11Texture2D* scene,ID3D11ShaderResourceView** view,ID3D11ShaderResourceView* depth,ID3D11ShaderResourceView* marks,bool reset_frame){
 const bool do_blur=debug.load()!=0||(enabled.load()&&shutter.load()>0);
 const bool do_grade=debug.load()==0&&bleak::active();
 if(!do_blur&&!do_grade){status("disabled");return scene;}
 if(reset_frame||g_cinematic_active.load()||g_map_open){status("skipping reset/cinematic/map");return scene;}
 if(!do_blur&&do_grade)return bleak::compute(ctx,g_device,scene,view,g_dir+L"\\BleakLondon.rgba");
 if(!scene||!view||!*view||!g_motion||!depth){status("waiting for valid DLSS guides");return scene;}
 D3D11_TEXTURE2D_DESC sd{},md{},dd{};scene->GetDesc(&sd);g_motion->GetDesc(&md);
 D3D11_SHADER_RESOURCE_VIEW_DESC ds{};depth->GetDesc(&ds);
 ComPtr<ID3D11Resource> dr;depth->GetResource(dr.GetAddressOf());ComPtr<ID3D11Texture2D> dt;
 if(!dr||FAILED(dr.As(&dt))){status("depth not Texture2D");return scene;}
 dt->GetDesc(&dd);
 if(ds.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D||ds.Texture2D.MostDetailedMip!=0||dd.SampleDesc.Count!=1||
    dd.Width!=md.Width||dd.Height!=md.Height||md.Format!=DXGI_FORMAT_R16G16_FLOAT||md.SampleDesc.Count!=1||md.ArraySize!=1||
    sd.SampleDesc.Count!=1||sd.MipLevels!=1||sd.ArraySize!=1||uint64_t(sd.Width)*md.Height!=uint64_t(sd.Height)*md.Width){
  if(strcmp(last_status,"guide dimensions or views mismatch")!=0)log_line("Enhanced guides: scene %ux%u motion %ux%u depth %ux%u depth view %u",sd.Width,sd.Height,md.Width,md.Height,dd.Width,dd.Height,unsigned(ds.ViewDimension));
  status("guide dimensions or views mismatch");return scene;
 }
 if(!prepare(sd))return scene;
 ComPtr<ID3D11ShaderResourceView> mv;
 if(FAILED(g_device->CreateShaderResourceView(g_motion,nullptr,mv.GetAddressOf()))){status("motion SRV unavailable");return scene;}
 if(marks){
  D3D11_SHADER_RESOURCE_VIEW_DESC ms{};marks->GetDesc(&ms);
  ComPtr<ID3D11Resource> mr;marks->GetResource(&mr);ComPtr<ID3D11Texture2D> mt;
  D3D11_TEXTURE2D_DESC mm{};
  if(!mr||FAILED(mr.As(&mt)))marks=nullptr;
  else {mt->GetDesc(&mm);if(ms.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D||ms.Texture2D.MostDetailedMip!=0||mm.Width!=md.Width||mm.Height!=md.Height||mm.SampleDesc.Count!=1||mm.ArraySize!=1)marks=nullptr;}
 }
 const float p[16]={shutter.load()*.01f,tolerance.load()*.01f,float(debug.load()),96.f,motion_reject.load()*.01f,float(mask_mode.load()),mask_strength.load()*.01f,mask_near.load()*.001f,marks?1.f:0.f,mark_threshold.load()*.01f,world_depth.load()*.01f,quality.load()==0?8.f:quality.load()==2?32.f:16.f,mask_tightness.load()*.01f,0.f,0.f,0.f};
 ctx->ClearState();
 ctx->UpdateSubresource(constants.Get(),0,nullptr,p,0,0);
 ID3D11ShaderResourceView* srvs[]={*view,mv.Get(),depth,marks};ID3D11UnorderedAccessView* u=output_uav.Get();ID3D11Buffer* cb=constants.Get();
 ctx->CSSetShader(cs.Get(),nullptr,0);ctx->CSSetConstantBuffers(0,1,&cb);ctx->CSSetShaderResources(0,4,srvs);ctx->CSSetUnorderedAccessViews(0,1,&u,nullptr);
 ctx->Dispatch((sd.Width+7)/8,(sd.Height+7)/8,1);
 ctx->ClearState();
 *view=output_srv.Get();frames.fetch_add(1);status(marks?"post-NGX vector blur | native marks available":"post-NGX vector blur | marks missing (mask bypass)");
 return do_grade?bleak::compute(ctx,g_device,output.Get(),view,g_dir+L"\\BleakLondon.rgba"):output.Get();
}
}
