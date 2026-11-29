// Experimental block matching: current HDR scene vs previous clean HDR scene.
// Estimate full screen-space motion, using native camera displacement as one search seed.
Texture2D<float4> Scene:register(t0);
Texture2D<float4> Velocity:register(t1);
Texture2D<float4> Previous:register(t3);
RWTexture2D<float4> Field:register(u0);
SamplerState LinearClamp:register(s0);
cbuffer Params:register(b0){float Strength,Limit,Samples,Frame;float Debug,Decode,Unused0,Unused1;float Rejection,NearProtection,HasDepth,ReverseDepth;float FlowStrength,SearchRadius,FlowDebug,PredictionSign;};
float luma(float3 c){c=max(c,0);return log2(1+dot(c,float3(.2126,.7152,.0722)));}
float cost(float2 uv,float2 displacement,float2 invSize){
 float total=0;
 [unroll]for(int y=-1;y<=1;y++)[unroll]for(int x=-1;x<=1;x++){
   float2 q=uv+float2(x,y)*2*invSize,old=q-displacement;
   if(any(old<0)||any(old>1)||any(q<0)||any(q>1))return 100;
   total+=abs(luma(Scene.SampleLevel(LinearClamp,q,0).rgb)-luma(Previous.SampleLevel(LinearClamp,old,0).rgb));
 }
 return total/9;
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint fw,fh,w,h;Field.GetDimensions(fw,fh);Scene.GetDimensions(w,h);if(id.x>=fw||id.y>=fh)return;
 float2 size=float2(w,h),invSize=1/size;
 int2 p=min(int2(id.xy)*8+4,int2(w,h)-1);
 float2 uv=(float2(p)+.5)*invSize;
 float2 enc=Velocity.Load(int3(p,0)).xy-.5;
 float2 camera=-sign(enc)*enc*enc*PredictionSign;
 float baseCost=cost(uv,camera,invSize);
 float2 best=camera;float bestCost=baseCost;
 float stationary=cost(uv,0,invSize);
 if(stationary<bestCost){best=0;bestCost=stationary;}
 float radius=SearchRadius;
 // Search around both native and stationary predictions. Keep the candidate
 // nearest the original on exact ties; no fabricated motion in flat regions.
 [loop]for(int seed=0;seed<2;seed++){
  float2 origin=seed==0?camera:float2(0,0);
  [loop]for(int y=-2;y<=2;y++)[loop]for(int x=-2;x<=2;x++){
   float2 v=origin+float2(x,y)*radius*.5*invSize;
   float e=cost(uv,v,invSize);
   if(e+.0005<bestCost){best=v;bestCost=e;}
  }
 }
 [loop]for(int level=0;level<2;level++){
  float2 origin=best;float stepPx=max(1,radius*.125/(1<<level));
  [unroll]for(int y=-1;y<=1;y++)[unroll]for(int x=-1;x<=1;x++){
   float2 v=origin+float2(x,y)*stepPx*invSize;
   float e=cost(uv,v,invSize);
   if(e+.0003<bestCost){best=v;bestCost=e;}
  }
 }
 float local=luma(Scene.Load(int3(p,0)).rgb);
 float contrast=abs(local-luma(Scene.SampleLevel(LinearClamp,uv+float2(3,0)*invSize,0).rgb))+abs(local-luma(Scene.SampleLevel(LinearClamp,uv+float2(0,3)*invSize,0).rgb));
 float improvement=saturate((baseCost-bestCost)/max(.015,baseCost));
 float confidence=smoothstep(.12,.6,improvement)*smoothstep(.008,.06,contrast)*(1-smoothstep(.035,.15,bestCost));
 Field[id.xy]=float4(best*PredictionSign,confidence,bestCost);
}