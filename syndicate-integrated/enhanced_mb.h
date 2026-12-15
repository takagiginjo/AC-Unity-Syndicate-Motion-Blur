// Original enhancement to Gabarsolon's MIT-licensed acsyndicate.
using Microsoft::WRL::ComPtr;
namespace vector_mb {
std::atomic<int> enabled{1}, shutter{50}, tolerance{10}, debug{0}, near_fade{35};
std::atomic<unsigned> frames{0};
static ComPtr<ID3D11ComputeShader> cs;
static ComPtr<ID3D11Buffer> constants;
static ComPtr<ID3D11SamplerState> sampler;
static ComPtr<ID3D11Texture2D> output;
static ComPtr<ID3D11ShaderResourceView> output_srv;
static ComPtr<ID3D11UnorderedAccessView> output_uav;
static ComPtr<ID3D11Device> device;
static const char* last_status="";
static void status(const char* s) {
 if(strcmp(last_status,s)!=0){last_status=s;log_line("Syndicate Enhanced: %s",s);}
}
static void reset(){
 output_srv.Reset();output_uav.Reset();output.Reset();constants.Reset();sampler.Reset();cs.Reset();device.Reset();
}
static bool prepare(const D3D11_TEXTURE2D_DESC& d){
 if(device.Get()!=g_device){reset();device=g_device;}
 if(!cs){
  HRESULT hr=g_device->CreateComputeShader(enhanced_mb_cs,sizeof(enhanced_mb_cs),nullptr,cs.GetAddressOf());
  if(FAILED(hr)){status("compute shader initialization failed");return false;}
 }
 if(!constants){
  D3D11_BUFFER_DESC cb{};cb.ByteWidth=32;cb.Usage=D3D11_USAGE_DEFAULT;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
  if(FAILED(g_device->CreateBuffer(&cb,nullptr,constants.GetAddressOf()))){status("constant buffer initialization failed");return false;}
 }
 if(!sampler){D3D11_SAMPLER_DESC s{};s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxLOD=D3D11_FLOAT32_MAX;if(FAILED(g_device->CreateSamplerState(&s,sampler.GetAddressOf())))return false;}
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
static ID3D11Texture2D* apply(ID3D11DeviceContext* ctx,ID3D11Texture2D* scene,ID3D11ShaderResourceView** view,ID3D11ShaderResourceView* depth,ID3D11Buffer* pass,ID3D11Buffer* temporal,const float* correction,bool reset_frame){
 if((!enabled.load()||shutter.load()==0)&&debug.load()==0){status("disabled");return scene;}
 if(reset_frame||g_cinematic_active.load()||g_map_open){status("skipping reset/cinematic/map");return scene;}
 if(!scene||!view||!*view||!depth||!pass||!temporal||!correction){status("waiting for camera/depth guides");return scene;}
 D3D11_BUFFER_DESC pd{},td{};pass->GetDesc(&pd);temporal->GetDesc(&td);if(pd.ByteWidth<31*16||td.ByteWidth<14*16)return scene;
 D3D11_TEXTURE2D_DESC sd{},dd{};scene->GetDesc(&sd);
 D3D11_SHADER_RESOURCE_VIEW_DESC ds{};depth->GetDesc(&ds);
 ComPtr<ID3D11Resource> dr;depth->GetResource(dr.GetAddressOf());ComPtr<ID3D11Texture2D> dt;
 if(!dr||FAILED(dr.As(&dt))){status("depth not Texture2D");return scene;}
 dt->GetDesc(&dd);
 if(ds.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D||ds.Texture2D.MostDetailedMip!=0||dd.SampleDesc.Count!=1||
    dd.Width!=g_width||dd.Height!=g_height||dd.ArraySize!=1||
    sd.SampleDesc.Count!=1||sd.MipLevels!=1||sd.ArraySize!=1||uint64_t(sd.Width)*dd.Height!=uint64_t(sd.Height)*dd.Width){
  if(strcmp(last_status,"guide dimensions or views mismatch")!=0)log_line("Enhanced guides: scene %ux%u depth %ux%u depth view %u",sd.Width,sd.Height,dd.Width,dd.Height,unsigned(ds.ViewDimension));
  status("guide dimensions or views mismatch");return scene;
 }
 if(!prepare(sd))return scene;
 const float p[8]={shutter.load()*.01f,tolerance.load()*.01f,float(debug.load()),96.f,near_fade.load()*.001f,correction[0],correction[1],0};
 ctx->ClearState();
 ctx->UpdateSubresource(constants.Get(),0,nullptr,p,0,0);
 ID3D11ShaderResourceView* srvs[]={*view,nullptr,depth};ID3D11UnorderedAccessView* u=output_uav.Get();ID3D11Buffer* cb=constants.Get();
 ID3D11Buffer* buffers[]={cb,pass,temporal};ID3D11SamplerState* sm=sampler.Get();
 ctx->CSSetShader(cs.Get(),nullptr,0);ctx->CSSetConstantBuffers(0,3,buffers);ctx->CSSetSamplers(0,1,&sm);ctx->CSSetShaderResources(0,3,srvs);ctx->CSSetUnorderedAccessViews(0,1,&u,nullptr);
 ctx->Dispatch((sd.Width+7)/8,(sd.Height+7)/8,1);
 ctx->ClearState();
 *view=output_srv.Get();frames.fetch_add(1);status("post-NGX classic depth-faded camera blur active");
 return output.Get();
}
}
