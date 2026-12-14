Texture2D<float4> Scene:register(t0);
Texture2D<float4> Velocity:register(t1);
Texture2D<float> Depth:register(t2);
RWTexture2D<float4> Output:register(u0);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float Strength,Limit,Samples,Frame;float Debug,Decode,Unused0,Unused1;float Rejection,NearProtection,HasDepth,ReverseDepth;};
float2 decode(float2 raw){float2 v=raw-.5;return Decode<.5?-sign(v)*v*v:v;}
float depthAt(int2 p){return Depth.Load(int3(p,0));}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint w,h;Scene.GetDimensions(w,h);if(id.x>=w||id.y>=h)return;
 float2 size=float2(w,h),uv=(float2(id.xy)+.5)/size;
 int2 p=int2(id.xy),hi=int2(w,h)-1;
 uint vw,vh;Velocity.GetDimensions(vw,vh);float2 guideSize=float2(vw,vh);int2 guideHi=int2(vw,vh)-1;int2 gp=clamp(int2(uv*guideSize),int2(0,0),guideHi);
 float4 center=Scene.Load(int3(p,0)),raw=Velocity.Load(int3(gp,0));
 float2 motion=decode(raw.xy);
 if(Debug>.5){Output[p]=Decode>1.5?float4(raw.rgb,1):float4(saturate(.5+motion*32),saturate(length(motion)*32),1);return;}
 if(HasDepth<.5||Decode>1.5||!all(isfinite(motion))){Output[p]=center;return;}
 float2 delta=motion*Strength;float len=length(delta*size),cap=max(.5,Limit*h);
 delta*=min(1,cap/max(len,1e-5));
 float z=depthAt(gp);
 if(length(delta*size)<.75||!isfinite(z)){Output[p]=center;return;}
 float3 sum=center.rgb;float total=1;
 [loop]for(int i=0;i<32;i++){
  float2 tap=uv+delta*((i+.5)/32-.5);if(any(tap<0)||any(tap>1))continue;
  int2 q=clamp(int2(tap*size),int2(0,0),hi);
  int2 gq=clamp(int2(tap*guideSize),int2(0,0),guideHi);
  float2 v=decode(Velocity.Load(int3(gq,0)).xy);
  float tz=depthAt(gq);
  if(!isfinite(tz)||!all(isfinite(v)))continue;
  float mismatch=length((v-motion)*size)/max(1.5,max(length(v*size),length(motion*size)));
  float dd=abs(tz-z)/max(max(abs(tz),abs(z)),1e-5);
  float edge=max(smoothstep(.15,.65,mismatch),smoothstep(.025,.12,dd));
  float weight=lerp(1,(1-edge)*(1-edge),Rejection);
  // Point sample avoids bilinear leakage from pixels across a rejected silhouette.
  sum+=Scene.Load(int3(q,0)).rgb*weight;total+=weight;
 }
 Output[p]=float4(sum/total,center.a);
}