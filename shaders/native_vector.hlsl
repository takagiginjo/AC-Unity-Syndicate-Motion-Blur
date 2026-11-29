Texture2D<float4> Scene:register(t0);
Texture2D<float4> Velocity:register(t1);
RWTexture2D<float4> Output:register(u0);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float Strength,Limit,Samples,Frame;float Debug,Decode,Unused0,Unused1;float4 Extra;};
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint w,h;Scene.GetDimensions(w,h);if(id.x>=w||id.y>=h)return;
 float2 size=float2(w,h),uv=(float2(id.xy)+.5)/size;
 float4 center=Scene.Load(int3(id.xy,0)),raw=Velocity.Load(int3(id.xy,0));
 float2 v=raw.xy-.5;
 float2 motion=Decode<.5?-sign(v)*v*v:v;
 if(Debug>.5){Output[id.xy]=Decode>1.5?float4(raw.rgb,1):float4(saturate(.5+motion*32),saturate(length(motion)*32),1);return;}
 float2 delta=motion*float2(1,-1)*Strength;
 float len=length(delta*size);delta*=min(1,Limit*h/max(len,1e-5));
 if(len<.5||Decode>1.5){Output[id.xy]=center;return;}
 float3 sum=0;float total=0;
 [unroll]for(int i=0;i<32;i++){float2 tap=uv+delta*((i+.5)/32-.5);if(any(tap<0)||any(tap>1))continue;sum+=Scene.SampleLevel(LinearClamp,tap,0).rgb;total+=1;}
 Output[id.xy]=float4(total>0?sum/total:center.rgb,center.a);
}