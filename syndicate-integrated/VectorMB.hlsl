// Classic depth-faded camera blur. No object motion texture is sampled.
Texture2D<float4> Scene:register(t0);
Texture2D<float> Depth:register(t2);
SamplerState LinearClamp:register(s0);
RWTexture2D<float4> Output:register(u0);
cbuffer Params:register(b0){float Shutter;float Tolerance;float Debug;float MaxPixels;float NearCut;float2 Jitter;float Pad;}
cbuffer MotionPass:register(b1){float4 V[31];}
cbuffer TemporalPass:register(b2){float4 T[14];}

float depthFade(float z,float nearCut){
 // Both guides use reverse-Z device depth. Larger depth means nearer geometry.
 return 1-smoothstep(nearCut*.25,nearCut,z);
}
float depthWeight(float a,float b,float tolerance,float nearCut){
 if(!isfinite(b)||b<0||b>1)return 0;
 float gap=abs(a-b)/max(max(abs(a),abs(b)),1e-6);
 float similar=1-smoothstep(tolerance*.5,tolerance,gap);
 // Far scenery can blur continuously; reject nearer foreground crossing into it.
 float foreground=saturate((depthFade(a,nearCut)-depthFade(b,nearCut))*2);
 return similar*(1-foreground);
}
float3 gather(float2 uv,float2 travel,float z,float2 outputSize,uint2 depthSize,float tolerance,float nearCut,float3 center,out float coverage){
 float3 sum=0;float total=0,possible=0;
 [loop]for(int k=0;k<32;k++){
  float t=(k+.5)/32.0-.5;
  float2 q=uv+travel*t/outputSize;
  if(any(q<0)||any(q>=1))continue;
  float kernel=1-.25*abs(t)*2;possible+=kernel;
  float d=Depth.Load(int3(clamp(int2(q*depthSize),0,int2(depthSize)-1),0));
  float w=depthWeight(z,d,tolerance,nearCut)*kernel;
  if(w<=.001)continue;
  // Smooth colour sampling for continuous surfaces, point sampling near
  // foreground silhouettes to avoid mixing the protected character with scenery.
  float3 c;
  if(depthFade(d,nearCut)<.95)c=Scene.Load(int3(clamp(int2(q*outputSize),0,int2(outputSize)-1),0)).rgb;
  else c=Scene.SampleLevel(LinearClamp,q,0).rgb;
  sum+=c*w;total+=w;
 }
 coverage=saturate(total/max(possible,.001));
 return total>1e-5?lerp(center,sum/total,smoothstep(.04,.30,coverage)):center;
}

[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint2 outSize,renderSize;Scene.GetDimensions(outSize.x,outSize.y);Depth.GetDimensions(renderSize.x,renderSize.y);
 if(any(id.xy>=outSize))return;
 float4 center=Scene.Load(int3(id.xy,0));
 float2 uv=(float2(id.xy)+.5)/outSize;
 float z=Depth.Load(int3(clamp(int2(uv*renderSize),0,int2(renderSize)-1),0));
 if(!isfinite(z)||z<0||z>1){Output[id.xy]=center;return;}
 float fade=depthFade(z,NearCut);
 if(Debug>1.5&&Debug<2.5){Output[id.xy]=float4(fade.xxx,1);return;}
 // Same camera reconstruction as the upstream decode, minus its object/flow stages.
 float4 screen=float4(uv*float2(2,-2)+float2(-1,1),z,1);
 float worldW=dot(screen,V[30]);
 if(!isfinite(worldW)||abs(worldW)<1e-8){
  // At reverse-Z infinity use homogeneous world position, retaining camera rotation.
  if(z>1e-6){Output[id.xy]=center;return;}
 }
 float4 worldH=float4(dot(screen,V[27]),dot(screen,V[28]),dot(screen,V[29]),worldW);
 float prevW=dot(worldH,T[11]);
 if(!all(isfinite(worldH))||!isfinite(prevW)||abs(prevW)<1e-8){Output[id.xy]=center;return;}
 float2 before=float2(dot(worldH,T[8]),dot(worldH,T[9]))/prevW*float2(.5,-.5)+.5;
 float2 motion=((before-uv)+2*Jitter/float2(renderSize))*float2(outSize);
 if(!all(isfinite(motion))){Output[id.xy]=center;return;}
 if(Debug>.5&&Debug<1.5){Output[id.xy]=float4(saturate(.5+motion/64),saturate(length(motion)/32),1);return;}
 float2 travel=motion*Shutter;
 travel*=min(1,MaxPixels*outSize.y/1080/max(length(travel),.001))*fade;
 if(length(travel)<.35||Shutter<=0){Output[id.xy]=Debug>2.5?float4(0,0,1,1):center;return;}
 float coverage;float3 c=gather(uv,travel,z,float2(outSize),renderSize,Tolerance,NearCut,center.rgb,coverage);
 Output[id.xy]=Debug>2.5?float4(1-coverage,coverage,0,1):float4(c,center.a);
}
