// Gughech Color Lab — independent of vector motion blur.
// Display-referred creative grading; not the native game tone mapper.
#include "ReShade.fxh"
uniform float GradeMix <ui_type="slider"; ui_label="Grade intensity"; ui_min=0.0; ui_max=1.0; ui_step=0.01;> = 0.0;
uniform float Exposure <ui_type="slider"; ui_label="Exposure (EV)"; ui_min=-2.0; ui_max=2.0; ui_step=0.01;> = 0.0;
uniform float Contrast <ui_type="slider"; ui_min=0.5; ui_max=1.5; ui_step=0.01;> = 1.0;
uniform float Saturation <ui_type="slider"; ui_min=0.0; ui_max=2.0; ui_step=0.01;> = 1.0;
uniform float Temperature <ui_type="slider"; ui_min=-1.0; ui_max=1.0; ui_step=0.01;> = 0.0;
uniform float Filmic <ui_type="slider"; ui_label="Filmic shoulder"; ui_min=0.0; ui_max=1.0; ui_step=0.01;> = 0.0;
uniform float CA <ui_type="slider"; ui_label="Radial CA (edge pixels)"; ui_min=0.0; ui_max=3.0; ui_step=0.05;> = 0.0;
float3 decode(float3 c){return pow(max(c,0.0),2.2);}
float3 encode(float3 c){return pow(max(c,0.0),1.0/2.2);}
float4 PS_Color(float4 pos:SV_Position,float2 uv:TEXCOORD):SV_Target {
 float4 src=tex2D(ReShade::BackBuffer,uv);
 if(GradeMix<=0.0 && CA<=0.0) return src;
 float3 c=src.rgb;
 if(CA>0.0){
  float2 radial=(uv-.5)*2.0;
  float2 offset=radial*dot(radial,radial)*.5*CA*ReShade::PixelSize;
  c.r=tex2D(ReShade::BackBuffer,saturate(uv+offset)).r;
  c.b=tex2D(ReShade::BackBuffer,saturate(uv-offset)).b;
 }
 if(GradeMix>0.0){
  float3 x=decode(c)*exp2(Exposure);
  x=max((x-.18)*Contrast+.18,0.0);
  float lum=dot(x,float3(.2126,.7152,.0722));
  x=max(lerp(lum.xxx,x,Saturation),0.0);
  x*=float3(exp2(Temperature*.25),1.0,exp2(-Temperature*.25));
  x=lerp(x,x/(1.0+.65*x),Filmic);
  c=lerp(c,encode(x),GradeMix);
 }
 return float4(c,src.a);
}
technique GughechColorLab { pass { VertexShader=PostProcessVS; PixelShader=PS_Color; } }
