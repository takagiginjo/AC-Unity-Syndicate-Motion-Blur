#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
typedef uint32_t U;typedef uint64_t Q;
#include "patch.h"
int main(int argc,char**argv){if(argc!=5)return 2;unsigned char a[PATCH_MAX],b[PATCH_MAX];for(int i=0;i<4;i++){FILE*f=fopen(argv[i+1],"rb");assert(f);U n=fread(a,1,sizeof(a),f);fclose(f);printf("%d original %u checksum %d\n",i,n,valid_checksum(a,n));assert(valid_checksum(a,n));U m=patch_shader(a,n,b,i,0,155,135,120,0,125,125);assert(m>n&&valid_checksum(b,m));U c=load32(b+28);for(U j=0;j<c;j++){U o=load32(b+32+4*j);assert(o+8+load32(b+o+4)<=m);if(load32(b+o)==0x58454853){U k=2,l=load32(b+o+12);assert(l*4==load32(b+o+4));while(k<l){U t=load32(b+o+8+4*k),step=(t>>24)&127;if((t&2047)==53)step=load32(b+o+8+4*(k+1));assert(step&&k+step<=l);k+=step;}assert(k==l);}}printf("%d patched %u valid container\n",i,m);}return 0;}
