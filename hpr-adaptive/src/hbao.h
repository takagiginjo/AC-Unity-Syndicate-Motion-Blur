/* Opt-in horizon-based native AO pass. Exact original hash checked by caller. */
#include "hbao_hlsl.h"
static H hb_dev,hb_ps,hb_cb;
static bool hb_failed,hb_reported,hb_missing;
static void hb_device(H dev){
 if(hb_dev==dev)return;
 release(hb_ps);release(hb_cb);release(hb_dev);
 hb_ps=hb_cb=0;hb_dev=dev;hb_failed=hb_reported=hb_missing=false;
 if(dev)((U(*)(H))method(dev,1))(dev);
}
static bool hb_compile(H dev){
 if(hb_failed)return false;
 if(hb_ps&&hb_cb)return true;
 H lib=LoadLibraryA("d3dcompiler_47.dll"),blob=0,err=0;
 typedef int (*Compile)(const void*,size_t,const char*,const void*,H,const char*,const char*,U,U,H*,H*);
 Compile compile=lib?(void*)GetProcAddress(lib,"D3DCompile"):0;
 if(!compile||compile(hbao_hlsl,sizeof(hbao_hlsl)-1,"HPR_HBAO",0,0,"main","ps_5_0",1u<<15,0,&blob,&err)<0||!blob){
  AcquireSRWLockExclusive(&lock);
  if(err){const char *msg=((const char*(*)(H))method(err,3))(err);say(msg?msg:"HBAO HLSL compile failed");}
  say("HBAO compile failed; native SSAO retained.");ReleaseSRWLockExclusive(&lock);
  release(err);release(blob);hb_failed=true;return false;
 }
 release(err);const void*code=((const void*(*)(H))method(blob,3))(blob);
 size_t n=((size_t(*)(H))method(blob,4))(blob);
 int hr=((int(*)(H,const void*,size_t,H,H*))method(dev,15))(dev,code,n,0,&hb_ps);release(blob);
 if(hr<0||!hb_ps||!(hb_cb=fx_buffer(dev,32))){hb_failed=true;AcquireSRWLockExclusive(&lock);say("HBAO shader/buffer creation failed; native SSAO retained.");ReleaseSRWLockExclusive(&lock);return false;}
 return true;
}
static bool hb_begin(H dc,H dev,U w,U h,U mode,U strength,U rad,U distance,H *old){
 if(!mode||!w||!h)return false;hb_device(dev);
 H v[2]={0},cb=0;U desc[6]={0};
 ((void(*)(H,U,U,H*))method(dc,73))(dc,0,2,v);
 ((void(*)(H,U,U,H*))method(dc,77))(dc,0,1,&cb);
 if(cb)((void(*)(H,void*))method(cb,10))(cb,desc);
 bool good=desc[0]==320&&fx_view(v[0],w,h)&&fx_view(v[1],w,h);
 release(v[0]);release(v[1]);release(cb);
 if(!good){if(!hb_missing){hb_missing=true;AcquireSRWLockExclusive(&lock);say("HBAO: AO resources differ from expected (320-byte b0, matching normal/depth); native fallback.");ReleaseSRWLockExclusive(&lock);}return false;}
 if(!hb_compile(dev))return false;
 float data[8]={mode==1?6.0f:8.0f,mode==1?4.0f:6.0f,(float)strength*0.01f,(float)rad*0.01f,(float)distance*0.4f,0,0,0};
 ((void(*)(H,H,U,const void*,const void*,U,U))method(dc,48))(dc,hb_cb,0,0,data,0,0);
 ((void(*)(H,U,U,H*))method(dc,77))(dc,1,1,old);
 ((void(*)(H,U,U,const H*))method(dc,16))(dc,1,1,&hb_cb);
 if(!hb_reported){hb_reported=true;AcquireSRWLockExclusive(&lock);say("HBAO: contact AO pass replaced; independent radius/distance; native blur/filter passes retained.");ReleaseSRWLockExclusive(&lock);}
 return true;
}
static void hb_end(H dc,H old){((void(*)(H,U,U,const H*))method(dc,16))(dc,1,1,&old);release(old);}
