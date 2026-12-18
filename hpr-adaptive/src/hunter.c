/* HPR Enhanced - diagnostic shader hunter 0.1. x64 ReShade API 18.
   Minimal ABI declarations: verified against ReShade v6.7.3 public headers.
   Native shader experiments and opt-in camera field validation. No executable code patches. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define IMP __declspec(dllimport)
#define EXP __declspec(dllexport)
#define WIN __stdcall
typedef void *H; typedef uint32_t U; typedef uint64_t Q;
IMP int WIN K32EnumProcessModules(H,H*,U,U*);
IMP Q WIN GetTickCount64(void); IMP H WIN GetCurrentProcess(void); IMP U WIN GetCurrentProcessId(void);
IMP void *WIN GetProcAddress(H,const char*);
IMP U WIN GetModuleFileNameA(H,char*,U); IMP int WIN DisableThreadLibraryCalls(H);
IMP int WIN CreateDirectoryA(const char*,H); IMP H WIN CreateFileA(const char*,U,U,H,U,U,H);
IMP int WIN WriteFile(H,const void*,U,U*,H); IMP int WIN CloseHandle(H);
IMP void WIN AcquireSRWLockExclusive(void*); IMP void WIN ReleaseSRWLockExclusive(void*);
IMP short WIN GetAsyncKeyState(int); IMP H WIN GetForegroundWindow(void);
IMP U WIN GetWindowThreadProcessId(H,U*);
#define INVALID ((H)(intptr_t)-1)
#define MAX_SH 8192u
#define MAP_N 32768u
#define CTX_N 256u
#define TRACE_N 20000u
#define PS 5u
#define CS 6u
#define ST_PS 0x80u
#define ST_CS 0x800u
/* ReShade's x64 API handle wrappers are 64-bit aggregates. */
typedef struct { U type,count; void *data; } Sub;
typedef struct { const void *code; size_t code_size; } ShaderHead;
typedef struct { float x,y,w,h,minz,maxz; } View;
_Static_assert(sizeof(Sub)==16 && sizeof(ShaderHead)==16 && sizeof(View)==24,"ABI");
static H mod, modules[1024]; static void *lock;
int _fltused=0;
static bool registered; static bool (*reg_addon)(H,U); static void (*unreg_addon)(H);
static void (*reg_event)(U,void*); static void (*reg_event_for)(H,U,void*); static void (*log_msg)(H,int,const char*);
static char folder[512], line[512], outbuf[4194304]; static U pos;
typedef struct { Q hash; U crc,size,type; U calls,small,first; } Shader;
static Shader sh[MAX_SH+1]; static U nsh;
typedef struct { Q h; U id; } Entry; static Entry map[MAP_N];
typedef struct { H p; U ps,cs; Q ph,ch,rt,ds; U rts,w,h; } Context;
static Context ctx[CTX_N];
typedef struct { U id,kind,a,b,c,w,h,rts; Q rt,ds; } Trace;
static Trace trace[TRACE_N]; static U nt, dropped, cap_no; static bool capturing,armed,skip; static Q skip_until;
static U ordered[MAX_SH], nordered, filtered[MAX_SH], nf, sel, filter=0;
static bool keys[7]; static U selected_id;
static U str_len(const char *s){U n=0;while(s[n])++n;return n;}
static void str_cat(char *d,const char*s){U n=str_len(d);while((* (d+n++)=*s++)){} }
static void add(const char*s){while(*s && pos+1<sizeof(line))line[pos++]=*s++;line[pos]=0;}
static void reset_line(void){pos=0;line[0]=0;}
static void num(U x){char b[10];U n=0;do{b[n++]=(char)('0'+x%10);x/=10;}while(x);while(n && pos+1<sizeof(line))line[pos++]=b[--n];line[pos]=0;}
static void hex(Q x,U n){static const char h[]="0123456789ABCDEF";while(n && pos+1<sizeof(line)){--n;line[pos++]=h[(x>>(n*4))&15];}line[pos]=0;}
static void comma(void){add(",");}
static void path(char *p,const char *name){p[0]=0;str_cat(p,folder);str_cat(p,"\\");str_cat(p,name);}
static H file(const char *name,bool append){char p[768];path(p,name);return CreateFileA(p,append?4u:0x40000000u,3,0,append?4u:2u,0x80,0);}
static void write_bytes(H f,const void *data,U n){U written;if(f!=INVALID)WriteFile(f,data,n,&written,0);}
static void close_file(H f){if(f!=INVALID)CloseHandle(f);}
static void message(void){H f=file("Hunter.log",true);write_bytes(f,line,pos);write_bytes(f,"\r\n",2);close_file(f);if(log_msg)log_msg(mod,3,line);}
static void say(const char*s){reset_line();add(s);message();}
static Q fnv(const unsigned char*p,U n){Q h=14695981039346656037ULL;while(n--){h^=*p++;h*=1099511628211ULL;}return h;}
static U crc32(const unsigned char*p,U n){U h=~0u;while(n--){h^=*p++;for(U j=0;j<8;j++)h=(h>>1)^(0xEDB88320u & (0u-(h&1u)));}return ~h;}
static U bucket(Q h){return (U)((h>>4)^(h>>19)^(h>>37))&(MAP_N-1);}
static U lookup(Q h){if(!h)return 0;U b=bucket(h);for(U i=0;i<MAP_N;i++){Entry *e=&map[(b+i)&(MAP_N-1)];if(e->h==h)return e->id;if(!e->h)return 0;}return 0;}
static void map_set(Q h,U id){if(!h)return;U b=bucket(h),t=MAP_N;for(U i=0;i<MAP_N;i++){U j=(b+i)&(MAP_N-1);Entry *e=&map[j];if(e->h==h){e->id=id;return;}if(e->h==1 && t==MAP_N)t=j;if(!e->h){if(t!=MAP_N)e=&map[t];e->h=h;e->id=id;return;}}if(t!=MAP_N){map[t].h=h;map[t].id=id;}}
static void map_del(Q h){if(!h)return;U b=bucket(h);for(U i=0;i<MAP_N;i++){Entry *e=&map[(b+i)&(MAP_N-1)];if(e->h==h){e->h=1;e->id=0;return;}if(!e->h)return;}}
static Context *context(H p,bool create){Context *free=0;for(U i=0;i<CTX_N;i++){if(ctx[i].p==p)return &ctx[i];if(!ctx[i].p && !free)free=&ctx[i];}if(create && free)free->p=p;return create?free:0;}
static void clear_ctx(Context*c){if(c){c->p=0;c->ps=c->cs=c->rts=c->w=c->h=0;c->ph=c->ch=c->rt=c->ds=0;}}
static void id_text(U id){Shader*s=&sh[id];add(s->type==PS?"PS_":"CS_");hex(s->crc,8);add("_");hex(s->hash,16);}
#include "native.h"
#include "camera_probe.h"
#include "fov.h"
static void init_pipe(H d,Q layout,U count,const Sub *sub,Q handle){(void)d;(void)layout;AcquireSRWLockExclusive(&lock);for(U i=0;i<count;i++){
 const Sub*s=&sub[i];if((s->type!=PS&&s->type!=CS)||s->count!=1||!s->data)continue;
 const ShaderHead*desc=s->data;if(!desc->code||!desc->code_size||desc->code_size>4194304)continue;
 U n=(U)desc->code_size;Q hash=fnv(desc->code,n);U crc=crc32(desc->code,n),id=0; if(s->type==PS)remember_shader(crc,hash,n,desc->code);
 for(U j=1;j<=nsh;j++)if(sh[j].hash==hash && sh[j].crc==crc && sh[j].size==n && sh[j].type==s->type){id=j;break;}
 if(!id && nsh<MAX_SH){id=++nsh;sh[id].hash=hash;sh[id].crc=crc;sh[id].size=n;sh[id].type=s->type;
  reset_line();id_text(id);add(".bin");char name[128]="Shaders\\";str_cat(name,line);H f=file(name,false);write_bytes(f,desc->code,n);close_file(f);
 }
 if(id)map_set(handle,id);
 }ReleaseSRWLockExclusive(&lock);}
static void destroy_pipe(H d,Q h){(void)d;AcquireSRWLockExclusive(&lock);map_del(h);ReleaseSRWLockExclusive(&lock);}
static void destroy_context(H p){AcquireSRWLockExclusive(&lock);clear_ctx(context(p,false));ReleaseSRWLockExclusive(&lock);}
static void bind_pipe(H p,U stages,Q h){if(!(stages&(ST_PS|ST_CS)))return;AcquireSRWLockExclusive(&lock);Context*c=context(p,true);if(c){if(stages&ST_PS){c->ph=h;c->ps=lookup(h);}if(stages&ST_CS){c->ch=h;c->cs=lookup(h);}}ReleaseSRWLockExclusive(&lock);}
static void bind_rt(H p,U n,const Q *rt,Q ds){AcquireSRWLockExclusive(&lock);Context*c=context(p,true);if(c){c->rts=n;c->rt=n&&rt?rt[0]:0;c->ds=ds;}ReleaseSRWLockExclusive(&lock);}
static void bind_vp(H p,U first,U n,const View*v){if(first||!n||!v)return;AcquireSRWLockExclusive(&lock);Context*c=context(p,true);if(c){c->w=v->w>0&&v->w<65536?(U)v->w:0;c->h=v->h>0&&v->h<65536?(U)v->h:0;}ReleaseSRWLockExclusive(&lock);}
static bool record(H p,U kind,U a,U b,U z){bool stop=false;AcquireSRWLockExclusive(&lock);if(capturing||skip){Context*c=context(p,false);U id=c?(kind==2?c->cs:c->ps):0;/* cached ID remains valid while shader is bound */
 if(capturing && id){Shader*s=&sh[id];if(!s->calls){ordered[nordered++]=id;s->first=nt+1;}s->calls++;if(kind!=2&&a<=12&&b==1)s->small++;}
 if(capturing){if(nt<TRACE_N){Trace*t=&trace[nt++];t->id=id;t->kind=kind;t->a=a;t->b=b;t->c=z;t->w=c?c->w:0;t->h=c?c->h:0;t->rts=c?c->rts:0;t->rt=c?c->rt:0;t->ds=c?c->ds:0;}else dropped++;}
 stop=skip&&id&&id==selected_id;}
 ReleaseSRWLockExclusive(&lock);return stop;}
static bool draw(H p,U a,U b,U first,U inst){if(native_busy)return false;cam_draw(p,0,a);return record(p,0,a,b,0)||replay_native(p,0,a,b,first,0,inst);}
static bool draw_indexed(H p,U a,U b,U first,int base,U inst){if(native_busy)return false;cam_draw(p,1,a);return record(p,1,a,b,0)||replay_native(p,1,a,b,first,base,inst);}
static bool dispatch(H p,U x,U y,U z){return record(p,2,x,y,z);}
static void show_selection(void){reset_line();add("Filter=");add(filter==0?"small PS + CS":filter==1?"all PS":"CS only");add(" | ");if(nf&&selected_id){num(sel+1);add("/");num(nf);add(" ");id_text(selected_id);add(" calls=");num(sh[selected_id].calls);add(" small=");num(sh[selected_id].small);add(skip?" | SKIPPED":" | NORMAL");}else add("no candidates; capture a frame (Ctrl+F8)");message();}
static void rebuild(void){nf=sel=selected_id=0;skip=false;for(U i=0;i<nordered;i++){U id=ordered[i];Shader*s=&sh[id];if((filter==0&&(s->small||s->type==CS))||(filter==1&&s->type==PS)||(filter==2&&s->type==CS))filtered[nf++]=id;}if(nf)selected_id=filtered[0];show_selection();}
static void capture_begin(void){capturing=true;armed=false;skip=false;nt=dropped=nordered=nf=sel=selected_id=0;for(U i=1;i<=nsh;i++)sh[i].calls=sh[i].small=sh[i].first=0;say("Capturing next frame (all tracked draw/dispatch calls)...");}
static U outpos;static void output_line(H f){if(outpos+pos+2>=sizeof(outbuf)){write_bytes(f,outbuf,outpos);outpos=0;}for(U i=0;i<pos;i++)outbuf[outpos++]=line[i];outbuf[outpos++]='\r';outbuf[outpos++]='\n';}
static H capture_file(const char*suffix){reset_line();add("Capture_");num(cap_no);add(suffix);outpos=0;return file(line,false);}
static void end_output(H f){write_bytes(f,outbuf,outpos);outpos=0;close_file(f);}
static void capture_end(void){capturing=false;cap_no++;
 H f=capture_file("_calls.csv");reset_line();add("order,shader,kind,count_x,instances_y,groups_z,viewport_w,viewport_h,rt_count,rt0,dsv");output_line(f);
 for(U i=0;i<nt;i++){Trace*t=&trace[i];reset_line();num(i+1);comma();if(t->id)id_text(t->id);else add("UNKNOWN");comma();add(t->kind==0?"draw":t->kind==1?"indexed":"dispatch");comma();num(t->a);comma();num(t->b);comma();num(t->c);comma();num(t->w);comma();num(t->h);comma();num(t->rts);comma();hex(t->rt,16);comma();hex(t->ds,16);output_line(f);}end_output(f);
 f=capture_file("_shaders.csv");reset_line();add("shader,stage,bytecode_size,first_call,total_calls,small_draws");output_line(f);
 for(U i=0;i<nordered;i++){U id=ordered[i];Shader*s=&sh[id];reset_line();id_text(id);comma();add(s->type==PS?"PS":"CS");comma();num(s->size);comma();num(s->first);comma();num(s->calls);comma();num(s->small);output_line(f);}end_output(f);
 reset_line();add("Captured #");num(cap_no);add(" | shaders=");num(nordered);add(" calls=");num(nt);add(" dropped=");num(dropped);message();rebuild();}
static void mark(void){if(!selected_id)return;reset_line();add("capture=");num(cap_no);add(" ");id_text(selected_id);add(skip?" SKIPPED":" NORMAL");H f=file("Suspects.txt",true);write_bytes(f,line,pos);write_bytes(f,"\r\n",2);close_file(f);add(" | MARKED");message();}
static void present(H q,H swap,const void*src,const void*dst,U count,const void*rects){(void)q;(void)swap;(void)src;(void)dst;(void)count;(void)rects;U pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);bool fg=pid==GetCurrentProcessId();bool ctrl=fg&&(GetAsyncKeyState(0x11)&0x8000);bool edge[7];for(U i=0;i<7;i++){bool down=ctrl&&(GetAsyncKeyState(0x75+(int)i)&0x8000);edge[i]=down&&!keys[i];keys[i]=down;}
 AcquireSRWLockExclusive(&lock);
 frame_epoch++;cam_tick();settings_tick(fg);if(capturing)capture_end();if(skip&&(!fg||GetTickCount64()>=skip_until)){skip=false;show_selection();}
 if(edge[6]){skip=false;armed=false;defaults(true);fov_stop();settings_save();say("All suppression and native patches disabled.");}
 if(edge[2])armed=true;
 if(edge[1]){filter=(filter+1)%3;rebuild();}
 if((edge[3]||edge[4])&&nf){skip=false;sel=edge[3]?(sel+nf-1)%nf:(sel+1)%nf;selected_id=filtered[sel];show_selection();}
 if(edge[5]&&selected_id){skip=!skip;skip_until=GetTickCount64()+8000;show_selection();}
 if(edge[0])mark();if(armed)capture_begin();ReleaseSRWLockExclusive(&lock);}
#include "gui.h"
EXP const char *NAME="HPR Enhanced 0.4.4 FOV EXP";EXP const char *DESCRIPTION="Experimental DX11 PS/CS bytecode capture and reversible draw suppression (API 18).";
static void event(U ev,void*cb){if(reg_event_for)reg_event_for(mod,ev,cb);else reg_event(ev,cb);}
static bool setup(H self){mod=self;U bytes=0;H host=0;if(!K32EnumProcessModules(GetCurrentProcess(),modules,sizeof(modules),&bytes))return false;U n=bytes/sizeof(H);if(n>1024)n=1024;for(U i=0;i<n;i++){if(GetProcAddress(modules[i],"ReShadeRegisterAddon")&&GetProcAddress(modules[i],"ReShadeUnregisterAddon")){host=modules[i];break;}}if(!host)return false;
 reg_addon=(void*)GetProcAddress(host,"ReShadeRegisterAddon");unreg_addon=(void*)GetProcAddress(host,"ReShadeUnregisterAddon");reg_event=(void*)GetProcAddress(host,"ReShadeRegisterEvent");reg_event_for=(void*)GetProcAddress(host,"ReShadeRegisterEventForAddon");log_msg=(void*)GetProcAddress(host,"ReShadeLogMessage");if(!reg_addon||!unreg_addon||(!reg_event&&!reg_event_for))return false;
 U len=GetModuleFileNameA(self,folder,480);if(!len||len>=480)return false;while(len&&folder[len-1]!='\\'&&folder[len-1]!='/')len--;folder[len]=0;str_cat(folder,"HPR_ShaderHunter");CreateDirectoryA(folder,0);char p[768];path(p,"Shaders");CreateDirectoryA(p,0);
 path(ini,"Enhanced.ini");if(!reg_addon(self,18))return false;registered=true;
 event(20,(void*)fov_map);event(21,(void*)fov_unmap);event(26,(void*)init_pipe);event(28,(void*)destroy_pipe);event(3,(void*)destroy_context);event(70,(void*)destroy_context);event(42,(void*)bind_pipe);event(41,(void*)bind_rt);event(44,(void*)bind_vp);event(52,(void*)draw);event(53,(void*)draw_indexed);event(54,(void*)dispatch);event(74,(void*)present);
 H f=file("Hunter.log",false);close_file(f);settings_read();settings_save();settings_log();setup_gui(host);say("HPR Enhanced 0.4.4 FOV EXP | API 18 | Ctrl+F8 capture; F7 filter; F9/F10 select; F11 toggle; F6 mark; F12 restore (all with Ctrl).");return true;}
int WIN DllMain(H self,U reason,H reserved){(void)reserved;if(reason==1){DisableThreadLibraryCalls(self);return setup(self)?1:0;}if(reason==0&&registered&&unreg_addon){cleanup_gui();unreg_addon(self);}return 1;}
