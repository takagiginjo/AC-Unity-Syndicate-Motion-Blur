/* Host-only logic test. Windows graphics and file operations are stubbed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hunter.c"
int K32EnumProcessModules(H a,H*b,U c,U*d){return 0;}
Q GetTickCount64(void){return 0;} H GetCurrentProcess(void){return 0;} U GetCurrentProcessId(void){return 1;}
void *GetProcAddress(H a,const char*b){return 0;} U GetModuleFileNameA(H a,char*b,U c){return 0;}
int DisableThreadLibraryCalls(H a){return 1;} int CreateDirectoryA(const char*a,H b){return 1;}
H CreateFileA(const char*a,U b,U c,H d,U e,U f,H g){return INVALID;}
int WriteFile(H a,const void*b,U c,U*d,H e){return 0;} int CloseHandle(H a){return 1;}
void AcquireSRWLockExclusive(void*a){} void ReleaseSRWLockExclusive(void*a){}
short GetAsyncKeyState(int a){return 0;} H GetForegroundWindow(void){return 0;} U GetWindowThreadProcessId(H a,U*b){*b=1;return 1;}
U GetPrivateProfileIntA(const char*a,const char*b,int c,const char*d){return (U)c;}
int WritePrivateProfileStringA(const char*a,const char*b,const char*c,const char*d){return 1;}
int main(int argc,char **argv){
 int accepted=0,rejected=0;bool reject_input=false;
 for(int j=1;j<argc;j++){if(!strcmp(argv[j],"--reject")){reject_input=true;continue;}unsigned char a[16384],b[16384];FILE*f=fopen(argv[j],"rb");assert(f);U n=(U)fread(a,1,sizeof(a),f);fclose(f);memcpy(b,a,n);if(reject_input){assert(!fov_apply(a,n,125)&&!memcmp(a,b,n));rejected++;continue;}accepted++;assert(fov_validate(a,n));assert(!fov_apply(a,n,100)&&!memcmp(a,b,n));assert(fov_apply(a,n,125));U off=fov_offset(n);for(U i=0;i<n;i++)if(i<off||i>=off+32)assert(a[i]==b[i]);for(U i=0;i<8;i++){float old=fov_float(b+off+4*i),now=fov_float(a+off+4*i);assert(now==old*0.8f);}memset(a+off,0,64);assert(!fov_validate(a,n));}
 printf("PASS: FOV projection patch on %d captured buffers (100%% identity, 125%% scale, unchanged depth and other bytes, invalid matrix rejected). Negative captures rejected: %d.\n",accepted,rejected);
 const unsigned char bytes[]="123456789", bytes2[]="compute";
 assert(crc32(bytes,9)==0xcbf43926u);
 assert(!cam_world_candidate(1,100,1024,1024,1));assert(!cam_world_candidate(1,100,2048,2048,1));assert(cam_world_candidate(1,100,1920,1080,1));assert(!cam_world_candidate(1,100,1920,1080,0));
 defaults(false);assert(reject_mode==1&&car_width==18&&car_height==22&&car_y==72&&car_depth==100&&car_debug==0);assert(hbao_mode==0&&hbao_strength==100&&hbao_radius==100&&hbao_distance==100);
 ShaderHead a={bytes,9}, b={bytes2,7}; Sub sa={PS,1,&a}, sb={CS,1,&b};
 H c=(H)(uintptr_t)0x1234, other=(H)(uintptr_t)0x5678;
 init_pipe(0,0,1,&sa,0x1000);init_pipe(0,0,1,&sa,0x1001);init_pipe(0,0,1,&sb,0x2000);
 assert(nsh==2 && lookup(0x1000)==1 && lookup(0x1001)==1 && lookup(0x2000)==2);
 bind_pipe(c,ST_PS,0x1000);bind_pipe(c,ST_CS,0x2000);bind_pipe(other,ST_PS,0);
 View v={0,0,1920,1080,0,1};Q rt=0x12345;bind_vp(c,0,1,&v);bind_rt(c,1,&rt,0);
 capture_begin();assert(!draw(c,3,1,0,0));assert(!draw_indexed(c,300,1,0,0,0));assert(!dispatch(c,4,5,1));assert(!draw(other,3,1,0,0));
 assert(nt==4 && nordered==2 && sh[1].calls==2 && sh[1].small==1 && trace[0].w==1920 && trace[0].rt==rt && trace[3].id==0);
 capture_end();assert(nf==2&&selected_id==1&&!skip);skip=true;
 assert(draw(c,3,1,0,0));assert(!dispatch(c,4,5,1));assert(!draw(other,3,1,0,0));
 filter=2;rebuild();assert(nf==1&&selected_id==2&&!skip);skip=true;assert(dispatch(c,4,5,1));assert(!draw(c,3,1,0,0));
 skip=false;destroy_pipe(0,0x1000);assert(!lookup(0x1000)&&lookup(0x1001)==1);destroy_context(c);assert(!context(c,false));
 puts("PASS: CRC, deduplication, handle map, context tracking, frame capture, filters, selective suppression, reset.");return 0;
}

H LoadLibraryA(const char*a){(void)a;return 0;}

H GetModuleHandleA(const char*a){(void)a;return 0;}
size_t VirtualQuery(const void*a,void*b,size_t c){(void)a;(void)b;(void)c;return 0;}
int ReadProcessMemory(H a,const void*b,void*c,size_t d,size_t*e){(void)a;(void)b;(void)c;(void)d;(void)e;return 0;}
int WriteProcessMemory(H a,void*b,const void*c,size_t d,size_t*e){(void)a;(void)b;(void)c;(void)d;(void)e;return 0;}
