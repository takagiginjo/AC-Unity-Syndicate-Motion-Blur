/* Bounded, user-armed read-only GPU camera constant-buffer capture.
 No executable or game memory writes. D3D11 staging copies only. */
static U cam_serial,cam_count,cam_seen_n;static Q cam_arm_at;static bool cam_active,cam_taa,cam_ao;
static Q cam_seen[24];
static void cam_arm(void){if(!cam_active){cam_arm_at=GetTickCount64()+3500;say("Camera probe armed; close overlay within 3.5 seconds.");}}
static void cam_tick(void){if(cam_active){cam_active=false;reset_line();add("Camera capture ");num(cam_serial);add(" complete; buffers=");num(cam_count);message();}
 if(cam_arm_at&&GetTickCount64()>=cam_arm_at){cam_arm_at=0;cam_active=true;cam_serial++;cam_count=cam_seen_n=0;cam_taa=cam_ao=false;say("Camera probe: collecting one frame.");}}
static bool cam_dump(H dc,H dev,H cb,U stage,U slot,U crc,U w,U h){
 if(!cb||cam_count>=48)return false;
 U desc[6]={0};((void(*)(H,void*))method(cb,10))(cb,desc);
 if(desc[0]<64||desc[0]>16384||desc[0]%16)return false;
 U staging_desc[6]={desc[0],3,0,0x20000,0,0};H staging=0;
 if(((int(*)(H,const void*,const void*,H*))method(dev,3))(dev,staging_desc,0,&staging)<0||!staging)return false;
 ((void(*)(H,H,H))method(dc,47))(dc,staging,cb);
 struct {void *data;U row,depth;} mapped={0};
 int hr=((int(*)(H,H,U,U,U,void*))method(dc,14))(dc,staging,0,1,0,&mapped);
 bool ok=hr>=0&&mapped.data;
 if(ok){AcquireSRWLockExclusive(&lock);reset_line();add("Camera_");num(cam_serial);add("_");num(++cam_count);add(stage?"_PS":"_VS");num(slot);add("_");hex(crc,8);add("_");num(w);add("x");num(h);add(".bin");H f=file(line,false);write_bytes(f,mapped.data,desc[0]);close_file(f);message();ReleaseSRWLockExclusive(&lock);}
 if(hr>=0)((void(*)(H,H,U))method(dc,15))(dc,staging,0);
 release(staging);return ok;}
static bool cam_world_candidate(U kind,U a,U w,U h,Q ds){return kind==1&&a>=30&&ds&&w>=1000&&h>=500&&w*10>=h*12&&w*10<=h*25;}
static void cam_draw(H p,U kind,U a){
 AcquireSRWLockExclusive(&lock);
 if(!cam_active||native_busy||cam_count>=46){ReleaseSRWLockExclusive(&lock);return;}
 Context*c=context(p,false);U id=c?c->ps:0,w=c?c->w:0,h=c?c->h:0;
 U crc=id?sh[id].crc:0;bool taa=crc==0xF2E3D082&&!cam_taa;
 bool ao_pass=crc==0xF9A6EA87&&!cam_ao;bool world=c&&cam_world_candidate(kind,a,w,h,c->ds);
 if(!taa&&!ao_pass&&!world){ReleaseSRWLockExclusive(&lock);return;}
 /* Sample distinct world pixel shaders, plus the TAA constants once. */
 if(!taa&&!ao_pass){for(U i=0;i<cam_seen_n;i++)if(cam_seen[i]==crc){ReleaseSRWLockExclusive(&lock);return;}
 if(cam_seen_n>=10){ReleaseSRWLockExclusive(&lock);return;}cam_seen[cam_seen_n++]=crc;}
 else if(taa)cam_taa=true;else cam_ao=true;
 native_busy=true;ReleaseSRWLockExclusive(&lock);
 H dc=(H)(uintptr_t)((Q(*)(H))method(p,0))(p),dev=0;
 if(dc&&((U(*)(H))method(dc,112))(dc)==0){
 ((void(*)(H,H*))method(dc,3))(dc,&dev);
 if(dev){H cb[4]={0};bool pixel=taa||ao_pass;U n=pixel?1:4;
 ((void(*)(H,U,U,H*))method(dc,pixel?77:72))(dc,0,n,cb);
 for(U i=0;i<n;i++){cam_dump(dc,dev,cb[i],pixel?1:0,i,crc,w,h);release(cb[i]);}
 release(dev);}}
 AcquireSRWLockExclusive(&lock);native_busy=false;ReleaseSRWLockExclusive(&lock);
}
