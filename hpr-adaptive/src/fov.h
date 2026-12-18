/* EXP: scale captured perspective rows at D3D11 full WRITE_DISCARD upload.
   Session opt-in; no executable memory edits. Only captured CB sizes/layouts. */
static bool fov_on;
static U fov_scale=120, fov_matches, fov_maps, fov_reported;
typedef struct {Q resource;H device;void *data;U size;} FovMap;
static FovMap fov_map_slots[64];
static U fov_offset(U n){
 switch(n){case 656:case 976:return 64;
 case 832:case 1088:case 1168:case 1200:case 1216:return 96;
 default:return 0;}
}
static float fov_float(const unsigned char*p){union{U u;float f;}v;v.u=load32(p);return v.f;}
static void fov_put(unsigned char*p,float f){union{U u;float f;}v;v.f=f;store32(p,v.u);}
static bool fov_range(float x,float lo,float hi){return x>=lo&&x<=hi;}
static float fov_dot(const float*a,const float*b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
static bool fov_validate(const unsigned char*data,U size){
 U o=fov_offset(size);if(!o||!data||o+64>size)return false;
 float r[4][4];for(U i=0;i<4;i++)for(U j=0;j<4;j++)r[i][j]=fov_float(data+o+i*16+j*4);
 for(U i=0;i<3;i++){for(U j=0;j<3;j++)if(!fov_range(r[i][j],-5,5))return false;
 if(!fov_range(r[i][3],-1000000,1000000))return false;}
 if(!fov_range(r[3][0],0.9999f,1.0002f)||!fov_range(r[3][1],-0.3f,-0.05f)||r[3][2]!=1.0f||r[3][3]!=0.0f)return false;
 float x=fov_dot(r[0],r[0]),y=fov_dot(r[1],r[1]),z=fov_dot(r[2],r[2]);
 /* Captures: x/y squared ratio ~0.3506; tolerate ordinary aspect/jitter variation. */
 if(!fov_range(y,0.5f,12.0f)||!fov_range(x/y,0.30f,0.40f)||!fov_range(z,0.995f,1.005f))return false;
 if(!fov_range(fov_dot(r[0],r[1]),-0.02f,0.02f)||!fov_range(fov_dot(r[0],r[2]),-0.02f,0.02f)||!fov_range(fov_dot(r[1],r[2]),-0.02f,0.02f))return false;
 return true;
}
static bool fov_apply(unsigned char*data,U size,U pct){
 if(pct<100||pct>150||pct==100||!fov_validate(data,size))return false;
 U o=fov_offset(size);float scale=100.0f/(float)pct;
 for(U j=0;j<8;j++){unsigned char*b=data+o+j*4;fov_put(b,fov_float(b)*scale);}
 return true;
}
static void fov_stop(void){fov_on=false;}
static void fov_map(H dev,Q resource,Q offset,Q size,U access,void**data){
 if(!fov_on||native_busy||!dev||!resource||!data||!*data||offset||access!=4)return;
 /* api_object has 3 virtual entries; device::get_api follows. */
 if(((U(*)(H))method(dev,3))(dev)!=0xb000)return;
 H cb=(H)(uintptr_t)resource;U desc[6]={0};((void(*)(H,void*))method(cb,10))(cb,desc);
 if(!fov_offset(desc[0])||desc[1]!=2||desc[2]!=4||!(desc[3]&0x10000)||(size!=~(Q)0&&size!=desc[0]))return;
 AcquireSRWLockExclusive(&lock);
 if(fov_on){for(U i=0;i<64;i++){if(!fov_map_slots[i].resource){fov_map_slots[i]=(FovMap){resource,dev,*data,desc[0]};fov_maps++;break;}}}
 ReleaseSRWLockExclusive(&lock);
}
static void fov_unmap(H dev,Q resource){
 AcquireSRWLockExclusive(&lock);
 for(U i=0;i<64;i++){FovMap*m=&fov_map_slots[i];if(m->resource==resource&&m->device==dev){
  if(fov_on&&fov_apply(m->data,m->size,fov_scale)){fov_matches++;if(fov_reported<8){fov_reported++;reset_line();add("FOV EXP: patched perspective upload bytes=");num(m->size);add(" scale=");num(fov_scale);message();}}
  m->resource=0;m->data=0;break;
 }}
 ReleaseSRWLockExclusive(&lock);
}
