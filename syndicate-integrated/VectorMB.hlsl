// Post-NGX vector motion blur. Motion is in render-resolution pixels.
Texture2D<float4> Scene : register(t0);
Texture2D<float2> Motion : register(t1);
Texture2D<float> Depth : register(t2);
RWTexture2D<float4> Output : register(u0);
cbuffer Params : register(b0) { float Shutter; float Tolerance; float Debug; float MaxPixels; float VelocityRejection; float MaskMode; float MaskStrength; float NearCut; float MaskAvailable; float MarkThreshold; float WorldDepthRejection; float Samples; float MaskTightness; float3 Pad; };
int2 guide(float2 uv,uint2 sz) { return clamp(int2(uv*sz),int2(0,0),int2(sz)-1); }


Texture2D<float4> Marks:register(t3);
// Native moving-geometry alpha is not a player ID. Candidate mode selects
// the near, central subset of actual marked geometry, not a screen rectangle.
float rawMark(int2 p){return step(MarkThreshold,Marks.Load(int3(p,0)).a);}
float characterMask(int2 p,float2 uv,float z){
 [branch] if(MaskMode<.5||MaskAvailable<.5||!isfinite(z))return 0;
 float marked=rawMark(p);
 [branch] if(marked==0)return 0;
 if(MaskMode<1.5)return marked;
 // Narrow only the near-player candidate, not the native all-marks mode.
 float tight=saturate(MaskTightness);
 float nearWeight=smoothstep(NearCut*lerp(.5,.7,tight),NearCut,z);
 float2 extent=lerp(float2(.42,.65),float2(.25,.46),tight);
 float radius=length((uv-float2(.5,.60))/extent);
 return marked*nearWeight*(1-smoothstep(lerp(.75,.82,tight),1.0,radius));
}

// Global depth gate is independent of moving marks and character protection.
float mb_weight(float z,float d,float2 v,float2 m,float tol,float rejection,float depthStrength,float a){
 float dw=1;
 [branch] if(depthStrength>0){float dd=abs(z-d)/max(max(abs(z),abs(d)),1e-5);float gate=1-smoothstep(tol*.55,tol,dd);dw=lerp(1.0,gate*gate,saturate(depthStrength));}
 [branch] if(rejection<=0)return dw;
 float b=length(m);
 float cosine=dot(v,m)/max(a*b,1e-4);
 float direction=1-smoothstep(-.15,.75,cosine);
 float mag=abs(a-b)/max(max(a,b),1.0);
 float magnitude=smoothstep(.55,.98,mag);
 float stationary=1-smoothstep(.35,1.5,b);
 float conflict=max(direction*.85,max(magnitude*.6,stationary*.85));
 float vw=1-saturate(rejection)*conflict;
 return dw*vw;
}

[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID){
 uint2 outSize,renderSize; Scene.GetDimensions(outSize.x,outSize.y); Motion.GetDimensions(renderSize.x,renderSize.y);
 if(any(id.xy>=outSize))return;
 float2 uv=(float2(id.xy)+.5)/outSize;
 int2 p=guide(uv,renderSize); float4 center=Scene.Load(int3(id.xy,0));
 float2 mv=Motion.Load(int3(p,0));float z=Depth.Load(int3(p,0));
 if(!all(isfinite(mv))||!isfinite(z)){Output[id.xy]=center;return;}
 float cm=characterMask(p,uv,z);
 if(Debug>4.5){float m=MaskAvailable>.5?rawMark(p):0;Output[id.xy]=float4(m.xxx,1);return;}
 if(Debug>3.5){Output[id.xy]=float4(cm.xxx,1);return;}
 float protect=cm*MaskStrength;
 if(Debug<.5&&protect>=.999){Output[id.xy]=center;return;}
 float2 px=mv*float2(outSize)/float2(renderSize);
 if(Debug>1.5&&Debug<2.5){Output[id.xy]=float4(saturate(log2(1+max(z,0)*1000)/10).xxx,1);return;}
 if(Debug>.5&&Debug<1.5){Output[id.xy]=float4(saturate(.5+px/64),saturate(length(px)/32),1);return;}
 float speed=length(px);
 if(speed<.75||Shutter<=0){Output[id.xy]=Debug>2.5?float4(0,0,1,1):center;return;}
 float2 delta=px*Shutter;delta*=min(1.0,MaxPixels/max(length(delta),.001));delta/=outSize;
 float3 sum=center.rgb;float weight=1;
 int n=(int)Samples;float invN=1.0/n;
 [loop]for(int i=0;i<n;i++){
  float2 u=uv+delta*((i+.5)*invN-.5);
  if(any(u<0)||any(u>=1))continue;
  int2 q=guide(u,renderSize);
  float d=Depth.Load(int3(q,0));float2 v=Motion.Load(int3(q,0))*float2(outSize)/float2(renderSize);
  if(!isfinite(d)||!all(isfinite(v)))continue;
  float depthStrength=WorldDepthRejection;
  float w=mb_weight(z,d,px,v,Tolerance,VelocityRejection,depthStrength,speed);
  [branch] if(MaskMode>.5&&MaskAvailable>.5&&MaskStrength>0)w*=1-MaskStrength*saturate(abs(cm-characterMask(q,u,d)));
  // Point colour sampling prevents leakage across rejected foreground edges.
  [branch] if(w<=0)continue;
  sum+=Scene.Load(int3(guide(u,outSize),0)).rgb*w;weight+=w;
 }
 if(Debug>2.5){float coverage=saturate((weight-1)*invN);Output[id.xy]=float4(1-coverage,coverage,0,1);return;}
 Output[id.xy]=float4(lerp(sum/weight,center.rgb,protect),center.a);
}
