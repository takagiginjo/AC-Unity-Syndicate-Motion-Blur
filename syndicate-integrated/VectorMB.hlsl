// Post-NGX vector motion blur. Motion is in render-resolution pixels.
Texture2D<float4> Scene : register(t0);
Texture2D<float2> Motion : register(t1);
Texture2D<float> Depth : register(t2);
RWTexture2D<float4> Output : register(u0);
cbuffer Params : register(b0) { float Shutter; float Tolerance; float Debug; float MaxPixels; float VelocityRejection; float3 Pad; };
int2 guide(float2 uv,uint2 sz) { return clamp(int2(uv*sz),int2(0,0),int2(sz)-1); }

// Shared Unity/Syndicate rejection. Same-direction animated motion can differ
// in magnitude without being a different surface. Never bypass the depth gate.
float mb_weight(float z,float d,float2 v,float2 m,float tol,float rejection){
 float dd=abs(z-d)/max(max(abs(z),abs(d)),1e-5);
 float dw=1-smoothstep(tol*.55,tol,dd);
 float a=length(v),b=length(m);
 float cosine=dot(v,m)/max(a*b,1e-4);
 float direction=1-smoothstep(-.15,.75,cosine);
 float mag=abs(a-b)/max(max(a,b),1.0);
 float magnitude=smoothstep(.55,.98,mag);
 float stationary=1-smoothstep(.35,1.5,b);
 float conflict=max(direction*.85,max(magnitude*.6,stationary*.85));
 float vw=1-saturate(rejection)*conflict;
 return dw*dw*vw;
}

[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint2 outSize,renderSize; Scene.GetDimensions(outSize.x,outSize.y); Motion.GetDimensions(renderSize.x,renderSize.y);
 if(any(id.xy>=outSize))return;
 float2 uv=(float2(id.xy)+.5)/outSize;
 int2 p=guide(uv,renderSize); float4 center=Scene.Load(int3(id.xy,0));
 float2 mv=Motion.Load(int3(p,0));float z=Depth.Load(int3(p,0));
 if(!all(isfinite(mv))||!isfinite(z)){Output[id.xy]=center;return;}
 float2 px=mv*float2(outSize)/float2(renderSize);
 if(Debug>1.5&&Debug<2.5){Output[id.xy]=float4(saturate(log2(1+max(z,0)*1000)/10).xxx,1);return;}
 if(Debug>.5&&Debug<1.5){Output[id.xy]=float4(saturate(.5+px/64),saturate(length(px)/32),1);return;}
 float speed=length(px);
 if(speed<.75||Shutter<=0){Output[id.xy]=Debug>2.5?float4(0,0,1,1):center;return;}
 float2 delta=px*Shutter;delta*=min(1.0,MaxPixels/max(length(delta),.001));delta/=outSize;
 float3 sum=center.rgb;float weight=1;
 [loop]for(int i=0;i<32;i++){
  float2 u=uv+delta*((i+.5)/32-.5);
  if(any(u<0)||any(u>=1))continue;
  int2 q=guide(u,renderSize);
  float d=Depth.Load(int3(q,0));float2 v=Motion.Load(int3(q,0))*float2(outSize)/float2(renderSize);
  if(!isfinite(d)||!all(isfinite(v)))continue;
  float w=mb_weight(z,d,px,v,Tolerance,VelocityRejection);
  // Point colour sampling prevents leakage across rejected foreground edges.
  sum+=Scene.Load(int3(guide(u,outSize),0)).rgb*w;weight+=w;
 }
 if(Debug>2.5){float coverage=saturate((weight-1)/32);Output[id.xy]=float4(1-coverage,coverage,0,1);return;}
 Output[id.xy]=float4(sum/weight,center.a);
}
