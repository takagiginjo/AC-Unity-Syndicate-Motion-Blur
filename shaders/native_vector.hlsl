Texture2D<float4> Scene:register(t0);
Texture2D<float4> Velocity:register(t1);
Texture2D<float> Depth:register(t2);
Texture2D<float4> Flow:register(t4);
RWTexture2D<float4> Output:register(u0);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float Strength,Limit,Samples,Frame;float Debug,Decode,Unused0,Unused1;float Rejection,NearProtection,HasDepth,ReverseDepth;float FlowStrength,SearchRadius,FlowDebug,PredictionSign;};
float2 decode(float2 raw){float2 v=raw-.5;return Decode<.5?-sign(v)*v*v:v;}
float depthAt(int2 p){float d=Depth.Load(int3(p,0));return ReverseDepth>.5?1-d:d;}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint w,h;Scene.GetDimensions(w,h);if(id.x>=w||id.y>=h)return;
 float2 size=float2(w,h),uv=(float2(id.xy)+.5)/size;
 int2 p=int2(id.xy),hi=int2(w,h)-1;
 float4 center=Scene.Load(int3(p,0)),raw=Velocity.Load(int3(p,0));
 float2 motion=decode(raw.xy);
 if(Debug>.5){Output[p]=Decode>1.5?float4(raw.rgb,1):float4(saturate(.5+motion*32),saturate(length(motion)*32),1);return;}
 float4 flow=0;
 if(FlowStrength>0)flow=Flow.SampleLevel(LinearClamp,uv,0);
 if(FlowDebug>.5){Output[p]=float4(saturate(.5+flow.xy*32),saturate(flow.z),1);return;}
 float2 corrected=lerp(motion,flow.xy,FlowStrength*saturate(flow.z));
 float2 delta=corrected*Strength;
 float len=length(delta*size),cap=max(.5,Limit*h);
 // Smooth shoulder above half the requested maximum.
 float soft= min(len,cap*.5)+cap*.5*(1-exp(-max(0,len-cap*.5)/(cap*.5)));
 delta*=soft/max(len,1e-5);
 float z=HasDepth>.5?depthAt(p):1;
 // Raw device depth heuristic: intentionally optional, not a player mask.
 float nearFactor=HasDepth>.5?1-smoothstep(.95,.995,z):0;
 delta*=1-NearProtection*nearFactor;
 if(length(delta*size)<.5||Decode>1.5){Output[p]=center;return;}
 float3 sum=center.rgb;float total=1;
 [loop]for(int i=0;i<32;i++){
  float2 tap=uv+delta*((i+.5)/32-.5);if(any(tap<0)||any(tap>1))continue;
  int2 q=clamp(int2(tap*size),int2(0,0),hi);
  float2 v=decode(Velocity.Load(int3(q,0)).xy);
  float mismatch=length(v-motion)/max(.0003,max(length(v),length(motion)));
  float edge=smoothstep(.25,.9,mismatch);
  if(HasDepth>.5){float tz=depthAt(q);edge=max(edge,smoothstep(.001,.015,abs(tz-z)));}
  float weight=lerp(1,max(.02,(1-edge)*(1-edge)),Rejection);
  sum+=Scene.SampleLevel(LinearClamp,tap,0).rgb*weight;total+=weight;
 }
 Output[p]=float4(sum/total,center.a);
}