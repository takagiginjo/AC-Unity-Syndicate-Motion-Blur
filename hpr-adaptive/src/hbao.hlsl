// HPR contact-focused horizon AO: same native AO pass and depth/normal bindings.
// World radius and distance fade are independent of the game's SSAO tuning.
Texture2D<float4> normals : register(t0);
Texture2D<float4> depthTex : register(t1);
cbuffer Globals : register(b0) { float4 g[20]; };
cbuffer HBAOControls : register(b1) { float4 ctrl; float4 rangeCtrl; };
// ctrl = directions, steps, strength, radius multiplier; rangeCtrl.x = far distance.
float3 viewPos(float2 uv,float z) { return float3((g[17].xy*uv+g[17].zw)*z,z); }
bool validDepth(float z) { return z>0.00001 && z<1e8; }
float4 main(float4 position:SV_Position,float2 uv:TEXCOORD0):SV_Target {
 uint dw,dh; depthTex.GetDimensions(dw,dh);
 int2 hi=int2(dw,dh)-1;
 float2 size=float2(dw,dh);
 int2 px=clamp(int2(uv*size),int2(0,0),hi);
 float2 centerUV=(float2(px)+0.5)/size;
 float z=depthTex.Load(int3(px,0)).x;
 float R=0.60*ctrl.w;
 float farZ=rangeCtrl.x;
 if(!validDepth(z)||z>=farZ||R<0.001||ctrl.z<=0) return float4(1,1,1,1);
 float fade=1-smoothstep(farZ*0.45,farZ,z);
 float3 p=viewPos(centerUV,z);
 uint nw,nh; normals.GetDimensions(nw,nh);
 int2 np=clamp(int2(centerUV*float2(nw,nh)),int2(0,0),int2(nw,nh)-1);
 float3 n=normals.Load(int3(np,0)).xyz*2-1;
 float nn=dot(n,n);
 if(nn<0.5) return float4(1,1,1,1);
 n*=rsqrt(nn);
 n=normalize(n.x*g[9].xyz+n.y*g[10].xyz+n.z*g[11].xyz);
 // Facing is evaluated against the actual eye ray, not the camera Z axis.
 if(dot(n,p)>0) n=-n;
 float2 uvRadius=min(abs(R*g[18].xy/z),float2(0.10,0.10));
 if(max(uvRadius.x*dw,uvRadius.y*dh)<0.75) return float4(1,1,1,1);
 // Stable spatial rotation; no frame-dependent noise.
 float rnd=frac(52.9829189*frac(dot(float2(px),float2(0.06711056,0.00583715))));
 float acc=0;
 int directions=(int)ctrl.x,steps=(int)ctrl.y;
 [loop] for(int a=0;a<directions;a++){
   float theta=(a+rnd)*6.2831853/directions;
   float2 dir=float2(cos(theta),sin(theta));
   float horizon=0;
   [loop] for(int j=1;j<=steps;j++){
     float t=(j-0.40+0.20*rnd)/steps;
     // Concentrate some taps near the receiver for wheel/ground contact.
     t=t*t*0.65+t*0.35;
     float2 q=centerUV+dir*uvRadius*t;
     if(any(q<=0)||any(q>=1)) continue;
     int2 sp=clamp(int2(q*size),int2(0,0),hi);
     if(all(sp==px)) continue;
     float zs=depthTex.Load(int3(sp,0)).x;
     if(!validDepth(zs)||abs(zs-z)>=R) continue;
     float3 v=viewPos((float2(sp)+0.5)/size,zs)-p;
     float l2=dot(v,v);
     if(l2<1e-7 || l2>=R*R) continue;
     // Surface-relative horizon: a coplanar tap has zero contribution.
     float elevation=dot(n,v)*rsqrt(l2);
     float attenuation=saturate(1-l2/(R*R));
     horizon=max(horizon,saturate((elevation-0.07)/0.93)*attenuation);
   }
   acc+=horizon;
 }
 float occ=saturate(acc/max(directions,1)*ctrl.z*2.0*fade);
 float vis=1-occ;
 return float4(vis*vis,vis*vis,vis*vis,vis*vis);
}
