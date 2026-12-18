/* Independent implementation of DXBC's MD5-derived container checksum.
 * MD5 rounds: RFC 1321. DXBC padding verified against all captured shaders.
 * No game bytecode is distributed: patch only exact runtime hash matches. */
static void cpbytes(void *d,const void*s,U n){unsigned char*a=d;const unsigned char*b=s;while(n--)*a++=*b++;}
static void zeros(void*d,U n){unsigned char*a=d;while(n--)*a++=0;}
static U rol(U x,U n){return (x<<n)|(x>>(32-n));}
static const U md5k[64]={0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
static U load32(const void*p){const unsigned char*b=p;return (U)b[0]|((U)b[1]<<8)|((U)b[2]<<16)|((U)b[3]<<24);}
static void store32(void*p,U v){unsigned char*b=p;for(U i=0;i<4;i++)b[i]=(unsigned char)(v>>(8*i));}
static void md5block(U*h,const unsigned char*p){static const U shift[4][4]={{7,12,17,22},{5,9,14,20},{4,11,16,23},{6,10,15,21}};U a=h[0],b=h[1],c=h[2],d=h[3];for(U i=0;i<64;i++){U f,g,r=i/16;if(r==0){f=(b&c)|(~b&d);g=i;}else if(r==1){f=(d&b)|(~d&c);g=(5*i+1)%16;}else if(r==2){f=b^c^d;g=(3*i+5)%16;}else{f=c^(b|~d);g=(7*i)%16;}U old=d;d=c;c=b;b+=rol(a+f+md5k[i]+load32(p+4*g),shift[r][i%4]);a=old;}h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;}
static void checksum(const unsigned char*p,U n,U*h){h[0]=0x67452301;h[1]=0xefcdab89;h[2]=0x98badcfe;h[3]=0x10325476;p+=20;n-=20;U total=n;while(n>=64){md5block(h,p);p+=64;n-=64;}unsigned char b[64];zeros(b,64);if(n>=56){cpbytes(b,p,n);b[n]=0x80;md5block(h,b);zeros(b,64);}else{cpbytes(b+4,p,n);b[4+n]=0x80;}store32(b,total*8);store32(b+60,(total*8>>2)|1);md5block(h,b);}
static bool valid_checksum(const unsigned char*p,U n){if(n<32)return false;U h[4];checksum(p,n,h);for(U i=0;i<4;i++)if(h[i]!=load32(p+4+4*i))return false;return true;}
#define PATCH_MAX 16384u
static const U pcrc[4]={0xE6A78F4E,0xCEABFAA9,0xF511D8A5,0xF9A6EA87};
static const Q phash[4]={0xF6AB3CD1E99B44FDULL,0xBDC473CEC85E5C44ULL,0x7545E712A8D20DB5ULL,0x15FE08A29CE5058BULL};
static const U psize[4]={2688,4972,5128,11420};
static int patch_kind(U crc,Q hash,U n){for(int i=0;i<4;i++)if(crc==pcrc[i]&&hash==phash[i]&&n==psize[i])return i;return -1;}
static U fbits(U percent){union{float f;U u;}v;v.f=(float)percent/100.0f;return v.u;}
typedef struct {U at,n,w[7];} Edit;
static Edit mul_edit(U at,U mask,U reg,U swizzle,U pct){Edit e={at,7,{0x07000038,mask,reg,swizzle,reg,0x4001,0}};e.w[6]=fbits(pct);return e;}
static U patch_shader(const unsigned char*in,U n,unsigned char*out,int kind,U sharp,U mb,U ao,U radius,U nativeca,U exposure,U bloom){if(kind<0||kind>3||n!=psize[kind]||load32(in)!=0x43425844||load32(in+24)!=n||!valid_checksum(in,n))return 0;U count=load32(in+28),chunk=0,chunkidx=0;if(count>16||32+4*count>n)return 0;for(U i=0;i<count;i++){U p=load32(in+32+4*i);if(p>n-8)return 0;if(load32(in+p)==0x58454853){chunk=p;chunkidx=i;break;}}if(!chunk)return 0;U bytes=load32(in+chunk+4),base=chunk+8;if(bytes%4||bytes>n-base||bytes<8||load32(in+base+4)!=bytes/4)return 0;Edit e[4];U ne=0;
 if(kind==0&&nativeca==0){if(load32(in+base+51*4)!=0x0304001f)return 0;e[ne++]=(Edit){51,5,{0x05000036,0x00100082,0,0x4001,0}};}
 if(kind==0&&sharp==0){if(load32(in+base+202*4)!=0x08000031||load32(in+base+210*4)!=0x0304001f)return 0;e[ne++]=(Edit){210,5,{0x05000036,0x00100082,0,0x4001,0}};}
 if(kind==1&&mb!=100){if(load32(in+base+263*4)!=0x07000038)return 0;e[ne++]=mul_edit(270,0x001000f2,2,0x00100e46,mb);}
 if(kind==1&&bloom!=100){if((load32(in+base+282*4)&2047)!=69)return 0;e[ne++]=mul_edit(293,0x00100072,4,0x00100246,bloom);}
 if(kind==2&&mb!=100){if(load32(in+base+222*4)!=0x09000032)return 0;e[ne++]=mul_edit(231,0x00100032,2,0x00100046,mb);}
 if(kind==2&&exposure!=100){if((load32(in+base+362*4)&2047)!=50)return 0;e[ne++]=mul_edit(371,0x00100072,0,0x00100246,exposure);}
 if(kind==3){if(load32(in+base+232*4)!=0x08000038||load32(in+base+2275*4)!=0x08000038)return 0;if(radius!=100)e[ne++]=mul_edit(240,0x00100082,0,0x0010003a,radius);if(ao!=100)e[ne++]=mul_edit(2283,0x00100082,0,0x0010003a,ao);}
 if(!ne)return 0;U delta=0;for(U i=0;i<ne;i++)delta+=e[i].n*4;if(n+delta>PATCH_MAX)return 0;U ip=0,op=0;for(U i=0;i<ne;i++){U at=base+e[i].at*4;if(at<ip||at>base+bytes)return 0;cpbytes(out+op,in+ip,at-ip);op+=at-ip;ip=at;for(U j=0;j<e[i].n;j++){store32(out+op,e[i].w[j]);op+=4;}}cpbytes(out+op,in+ip,n-ip);store32(out+24,n+delta);store32(out+chunk+4,bytes+delta);store32(out+base+4,(bytes+delta)/4);for(U i=0;i<count;i++){U old=load32(in+32+4*i);if(i!=chunkidx&&old>chunk)store32(out+32+4*i,old+delta);}U h[4];checksum(out,n+delta,h);for(U i=0;i<4;i++)store32(out+4+4*i,h[i]);return n+delta;}
