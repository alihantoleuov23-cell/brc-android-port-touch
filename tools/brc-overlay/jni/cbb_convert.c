#define _POSIX_C_SOURCE 200809L
#include "cbb_convert.h"
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdarg.h>

#define BRC_UNITY_VERSION "2021.3.27f1"
#define BRC_TARGET_PLATFORM 13u

static brc_diag_log_fn g_cbb_diag_fn = NULL;
void brc_cbb_set_diag_logger(brc_diag_log_fn fn){ g_cbb_diag_fn = fn; }
static void cbb_log(const char* fmt, ...){
 if(!g_cbb_diag_fn) return;
 char buf[512];
 va_list ap;
 va_start(ap, fmt);
 vsnprintf(buf, sizeof(buf), fmt, ap);
 va_end(ap);
 g_cbb_diag_fn("CBB", buf);
}

static inline uint16_t rd16b(const uint8_t* p){return (uint16_t)((p[0]<<8)|p[1]);}
static inline uint16_t rd16l(const uint8_t* p){return (uint16_t)(p[0]|(p[1]<<8));}
static inline uint32_t rd32b(const uint8_t* p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|(uint32_t)p[3];}
static inline uint32_t rd32l(const uint8_t* p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static inline int32_t rdi32l(const uint8_t* p){return (int32_t)rd32l(p);}
static inline uint64_t rd64b(const uint8_t* p){return ((uint64_t)rd32b(p)<<32)|(uint64_t)rd32b(p+4);}
static inline uint64_t rd64l(const uint8_t* p){return (uint64_t)rd32l(p)|((uint64_t)rd32l(p+4)<<32);}
static inline int64_t rdi64l(const uint8_t* p){return (int64_t)rd64l(p);}
static inline float rdf32l(const uint8_t* p){uint32_t u=rd32l(p);float f=0.0f;memcpy(&f,&u,4);return f;}
static inline void wr16b(uint8_t* p,uint16_t v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static inline void wr16l(uint8_t* p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static inline void wr32b(uint8_t* p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static inline void wr32l(uint8_t* p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static inline void wr64b(uint8_t* p,uint64_t v){wr32b(p,(uint32_t)(v>>32));wr32b(p+4,(uint32_t)v);}
static inline size_t aln4(size_t v){return (v+3u)&~(size_t)3u;}
static inline size_t aln16(size_t v){return (v+15u)&~(size_t)15u;}

typedef struct{uint8_t* d;size_t len,cap;}BB;
static int bb_add(BB* b,const void* s,size_t n){
 if(!n)return 0;
 if(b->len+n>b->cap){
  size_t nc=b->cap?b->cap*2u:4096u;
  while(nc<b->len+n)nc*=2u;
  uint8_t* np=realloc(b->d,nc);
  if(!np)return -1;
  b->d=np;b->cap=nc;
 }
 if(s)memcpy(b->d+b->len,s,n);
 else memset(b->d+b->len,0,n);
 b->len+=n;
 return 0;
}
static inline int bb8(BB* b,uint8_t v){return bb_add(b,&v,1);}
static inline int bb16b(BB* b,uint16_t v){uint8_t t[2];wr16b(t,v);return bb_add(b,t,2);}
static inline int bb32b(BB* b,uint32_t v){uint8_t t[4];wr32b(t,v);return bb_add(b,t,4);}
static inline int bb64b(BB* b,uint64_t v){uint8_t t[8];wr64b(t,v);return bb_add(b,t,8);}
static inline int bb32l(BB* b,uint32_t v){uint8_t t[4];wr32l(t,v);return bb_add(b,t,4);}
/* bbi64l removed */

static int lz4_dec(const uint8_t* s,size_t sl,uint8_t* d,size_t dl){
 size_t sp=0,dp=0;
 while(sp<sl){
  uint8_t t=s[sp++];size_t ll=t>>4;
  if(ll==15u){uint8_t b;do{if(sp>=sl)return -1;b=s[sp++];ll+=b;}while(b==255u);}
  if(sp+ll>sl||dp+ll>dl)return -1;
  if(ll){memcpy(d+dp,s+sp,ll);sp+=ll;dp+=ll;}
  if(sp>=sl)break;
  if(sp+2u>sl)return -1;
  size_t off=rd16l(s+sp);sp+=2u;if(!off||off>dp)return -1;
  size_t ml=(t&15u)+4u;
  if((t&15u)==15u){uint8_t b;do{if(sp>=sl)return -1;b=s[sp++];ml+=b;}while(b==255u);}
  if(dp+ml>dl)return -1;
  for(size_t k=0;k<ml;k++){d[dp]=d[dp-off];dp++;}
 }
 return dp==dl?0:-1;
}

static size_t lz4_enc(const uint8_t* s,size_t sl,uint8_t* d,size_t dc){
 if(!sl||dc<sl+16u)return 0;
 uint32_t* ht=calloc(16384u,4);if(!ht)return 0;
 size_t ip=0,anc=0,op=0,mf=sl>12u?sl-12u:0;
 while(ip<mf){
  uint32_t v=rd32l(s+ip),h=(v*2654435761u)>>18,r1=ht[h];ht[h]=(uint32_t)(ip+1u);
  if(!r1||(ip+1u-r1)>65535u||rd32l(s+r1-1u)!=v){ip++;continue;}
  size_t mp=r1-1u,ll=ip-anc,ms=ip+4u,rp=mp+4u;
  while(ms<sl-5u&&s[ms]==s[rp]){ms++;rp++;}
  size_t ml=ms-ip-4u;
  if(op+1u+ll/255u+1u+ll+2u+ml/255u+1u>=dc){free(ht);return 0;}
  d[op++]=(uint8_t)(((ll<15u?ll:15u)<<4)|(ml<15u?ml:15u));
  if(ll>=15u){size_t r=ll-15u;while(r>=255u){d[op++]=255u;r-=255u;}d[op++]=(uint8_t)r;}
  if(ll){memcpy(d+op,s+anc,ll);op+=ll;}
  wr16l(d+op,(uint16_t)(ip-mp));op+=2u;
  if(ml>=15u){size_t r=ml-15u;while(r>=255u){d[op++]=255u;r-=255u;}d[op++]=(uint8_t)r;}
  ip=ms;anc=ip;
 }
 size_t tl=sl-anc;if(op+1u+tl/255u+1u+tl>=dc){free(ht);return 0;}
 d[op++]=(uint8_t)((tl<15u?tl:15u)<<4);
 if(tl>=15u){size_t r=tl-15u;while(r>=255u){d[op++]=255u;r-=255u;}d[op++]=(uint8_t)r;}
 if(tl){memcpy(d+op,s+anc,tl);op+=tl;}
 free(ht);return op;
}

typedef struct{const uint8_t* p,*e;uint32_t rg,cd;}LRC;
static inline uint8_t rci(LRC* r){return r->p<r->e?*r->p++:0;}
static int rcb(LRC* r,uint16_t* pr){
 uint32_t b=(r->rg>>11)*(*pr);int bit=0;
 if(r->cd<b){r->rg=b;*pr=(uint16_t)(*pr+((2048u-*pr)>>5));}
 else{r->rg-=b;r->cd-=b;*pr=(uint16_t)(*pr-(*pr>>5));bit=1;}
 if(r->rg<0x01000000u){r->rg<<=8;r->cd=(r->cd<<8)|rci(r);}
 return bit;
}
static uint32_t rcbt(LRC* r,uint16_t* pr,int n){uint32_t m=1u;for(int i=0;i<n;i++)m=(m<<1)|(uint32_t)rcb(r,&pr[m]);return m-(1u<<n);}
static uint32_t rcbtr(LRC* r,uint16_t* pr,int n){uint32_t m=1u,s=0;for(int i=0;i<n;i++){int b=rcb(r,&pr[m]);m=(m<<1)|(uint32_t)b;s|=(uint32_t)b<<i;}return s;}
static uint32_t rcdir(LRC* r,int n){
 uint32_t s=0;
 for(int i=0;i<n;i++){r->rg>>=1;s<<=1;if(r->cd>=r->rg){r->cd-=r->rg;s|=1u;}if(r->rg<0x01000000u){r->rg<<=8;r->cd=(r->cd<<8)|rci(r);}}
 return s;
}
typedef struct{uint16_t c1,c2,lo[16][8],mi[16][8],hi[256];}LLD;
static uint32_t ldec(LLD* l,LRC* r,uint32_t ps){
 if(!rcb(r,&l->c1))return rcbt(r,l->lo[ps],3);
 if(!rcb(r,&l->c2))return 8u+rcbt(r,l->mi[ps],3);
 return 16u+rcbt(r,l->hi,8);
}
static uint8_t lzma_lit(LRC* rc,uint16_t* pr,uint32_t st,uint8_t prev,uint8_t mb,uint32_t op,uint32_t lc,uint32_t lm){
 uint16_t* p=&pr[0x300u*(((op&lm)<<lc)+(prev>>(8u-lc)))];uint32_t sym=1u;
 if(st>=7u){
  do{uint32_t m=(mb>>7)&1u;mb<<=1;uint32_t b=(uint32_t)rcb(rc,&p[((1u+m)<<8)+sym]);sym=(sym<<1)|b;if(m!=b)break;}while(sym<0x100u);
 }
 while(sym<0x100u)sym=(sym<<1)|(uint32_t)rcb(rc,&p[sym]);
 return (uint8_t)(sym-0x100u);
}
static uint32_t lzma_dist(LRC* rc,uint16_t psd[4][64],uint16_t* pd,uint16_t* pa,uint32_t len){
 uint32_t lps=len-2u<4u?len-2u:3u,s=rcbt(rc,psd[lps],6);if(s<4u)return s+1u;
 uint32_t nb=(s>>1)-1u,dt=(2u|(s&1u))<<nb;
 if(s<14u)dt+=rcbtr(rc,&pd[dt-s],(int)nb);else{dt+=rcdir(rc,(int)(nb-4u))<<4;dt+=rcbtr(rc,pa,4);}
 return dt+1u;
}
static void lzma_rep(LRC* rc,uint16_t* g1,uint16_t* g2,uint32_t st,uint32_t* r0,uint32_t* r1,uint32_t* r2,uint32_t* r3){
 uint32_t dt;if(!rcb(rc,&g1[st]))dt=*r1;else{if(!rcb(rc,&g2[st]))dt=*r2;else{dt=*r3;*r3=*r2;}*r2=*r1;}*r1=*r0;*r0=dt;
}
typedef struct{
 LRC rc;LLD ld,rld;uint16_t* lpr;
 uint16_t im[12][16],ir[12],g0[12],g1[12],g2[12],r0l[12][16],psd[4][64],pd[128],pa[16];
 uint32_t st,r0,r1,r2,r3,lc,pm,lm;
}LzmaCtx;
static int lzma_step(LzmaCtx* c,uint8_t* dst,size_t dl,size_t* op){
 uint32_t ps=(uint32_t)(*op)&c->pm;
 if(!rcb(&c->rc,&c->im[c->st][ps])){
  dst[*op]=lzma_lit(&c->rc,c->lpr,c->st,*op?dst[*op-1u]:0,c->r0<=*op?dst[*op-c->r0]:0,(uint32_t)(*op),c->lc,c->lm);
  (*op)++;c->st=c->st<4u?0u:(c->st<10u?c->st-3u:c->st-6u);return 0;
 }
 uint32_t len;
 if(rcb(&c->rc,&c->ir[c->st])){
  if(!rcb(&c->rc,&c->g0[c->st])){
   if(!rcb(&c->rc,&c->r0l[c->st][ps])){c->st=c->st<7u?9u:11u;if(!c->r0||c->r0>*op)return -1;dst[*op]=dst[*op-c->r0];(*op)++;return 0;}
  }else lzma_rep(&c->rc,c->g1,c->g2,c->st,&c->r0,&c->r1,&c->r2,&c->r3);
  len=ldec(&c->rld,&c->rc,ps)+2u;c->st=c->st<7u?8u:11u;
 }else{
  c->r3=c->r2;c->r2=c->r1;c->r1=c->r0;len=ldec(&c->ld,&c->rc,ps)+2u;c->st=c->st<7u?7u:10u;
  c->r0=lzma_dist(&c->rc,c->psd,c->pd,c->pa,len);if(!c->r0)return 1;
 }
 if(c->r0>*op)return -1;
 for(uint32_t k=0;k<len&&*op<dl;k++){dst[*op]=dst[*op-c->r0];(*op)++;}
 return 0;
}
static int lzma_dec(const uint8_t* src,size_t sl,uint8_t* dst,size_t dl){
 if(sl<10u||src[0]>=225u)return -1;
 uint32_t p0=src[0],lc=p0%9u,rem=p0/9u,lp=rem%5u,pb=rem/5u;if(lc+lp>8u)return -1;
 size_t lcnt=(size_t)0x300u<<(lc+lp);
 LzmaCtx* c=calloc(1,sizeof(LzmaCtx));if(!c)return -1;
 c->lpr=malloc(lcnt*2);if(!c->lpr){free(c);return -1;}
 for(size_t i=0;i<lcnt;i++)c->lpr[i]=1024u;
 uint16_t *p1=(uint16_t*)&c->ld,*p2=(uint16_t*)&c->rld;
 for(size_t i=0;i<sizeof(LLD)/2;i++)p1[i]=p2[i]=1024u;
 for(int i=0;i<12;i++){c->ir[i]=c->g0[i]=c->g1[i]=c->g2[i]=1024u;for(int j=0;j<16;j++)c->im[i][j]=c->r0l[i][j]=1024u;}
 for(int i=0;i<4;i++)for(int j=0;j<64;j++)c->psd[i][j]=1024u;
 for(int i=0;i<128;i++)c->pd[i]=1024u;
 for(int i=0;i<16;i++)c->pa[i]=1024u;
 c->lc=lc;c->pm=(1u<<pb)-1u;c->lm=(1u<<lp)-1u;c->r0=c->r1=c->r2=c->r3=1u;
 c->rc=(LRC){src+5u,src+sl,0xFFFFFFFFu,0u};
 if(rci(&c->rc)!=0){free(c->lpr);free(c);return -1;}
 for(int i=0;i<4;i++)c->rc.cd=(c->rc.cd<<8)|rci(&c->rc);
 size_t op=0;int rc=0;while(op<dl&&(rc=lzma_step(c,dst,dl,&op))==0){}
 free(c->lpr);free(c);return(rc>=0&&op==dl)?0:-1;
}

static void unpack_rgb565(uint16_t c,uint8_t* r,uint8_t* g,uint8_t* b){
 uint8_t r5=(uint8_t)((c>>11)&31u),g6=(uint8_t)((c>>5)&63u),b5=(uint8_t)(c&31u);
 *r=(uint8_t)((r5<<3)|(r5>>2));*g=(uint8_t)((g6<<2)|(g6>>4));*b=(uint8_t)((b5<<3)|(b5>>2));
}
static void dec_bc4_blk(const uint8_t* blk,uint8_t out[16]){
 uint8_t a[8];a[0]=blk[0];a[1]=blk[1];
 if(a[0]>a[1])for(int i=1;i<=6;i++)a[i+1]=(uint8_t)(((7-i)*a[0]+i*a[1]+3)/7);
 else{for(int i=1;i<=4;i++)a[i+1]=(uint8_t)(((5-i)*a[0]+i*a[1]+2)/5);a[6]=0u;a[7]=255u;}
 uint64_t al=0;for(int i=0;i<6;i++)al|=((uint64_t)blk[2+i])<<(8*i);
 for(int i=0;i<16;i++)out[i]=a[(uint32_t)((al>>(i*3))&7u)];
}
static void dec_dxt1_blk(const uint8_t* blk,uint8_t out[64],int f4){
 uint16_t c0=rd16l(blk),c1=rd16l(blk+2);uint32_t lut=rd32l(blk+4);uint8_t pal[4][4];
 unpack_rgb565(c0,&pal[0][0],&pal[0][1],&pal[0][2]);pal[0][3]=255u;
 unpack_rgb565(c1,&pal[1][0],&pal[1][1],&pal[1][2]);pal[1][3]=255u;
 if(f4||c0>c1){
  for(int c=0;c<3;c++){pal[2][c]=(uint8_t)((2u*pal[0][c]+pal[1][c]+1u)/3u);pal[3][c]=(uint8_t)((pal[0][c]+2u*pal[1][c]+1u)/3u);}
  pal[2][3]=pal[3][3]=255u;
 }else{for(int c=0;c<3;c++){pal[2][c]=(uint8_t)((pal[0][c]+pal[1][c])/2u);pal[3][c]=0u;}pal[2][3]=255u;pal[3][3]=0u;}
 for(int i=0;i<16;i++)memcpy(out+i*4,pal[(lut>>(i*2))&3u],4);
}
static void dec_dxt5_blk(const uint8_t* blk,uint8_t out[64]){
 uint8_t av[16];dec_bc4_blk(blk,av);
 dec_dxt1_blk(blk+8,out,1);
 for(int i=0;i<16;i++)out[i*4+3]=av[i];
}
typedef struct{const uint8_t* b;int pos;}BitRd;
static uint32_t br_bits(BitRd* r,int n){uint32_t v=0;for(int i=0;i<n;i++){int p=r->pos++;v|=(((uint32_t)(r->b[p>>3]>>(p&7))&1u)<<i);}return v;}
static uint8_t bc7_uq(uint32_t v,int bits){v<<=(8-bits);return(uint8_t)(v|(v>>bits));}
static uint8_t bc7_lrp(uint8_t e0,uint8_t e1,int idx,int ib){
 static const uint8_t w2[4]={0,21,43,64},w3[8]={0,9,18,27,37,46,55,64},w4[16]={0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64};
 uint32_t w=(ib==2)?w2[idx&3]:(ib==3)?w3[idx&7]:w4[idx&15];return(uint8_t)(((64u-w)*e0+w*e1+32u)>>6);
}
static int bc7_sub(int ns,int part,int t){
 static const uint16_t p2[16]={0x3333u,0x1111u,0x7777u,0x1337u,0x0113u,0x377Fu,0x137Fu,0x0137u,0x0013u,0x37FFu,0x017Fu,0x0017u,0x17FFu,0x00FFu,0x0FFFu,0x000Fu};
 if(ns<=1)return 0;
 int x=t&3,y=t>>2;
 if(ns==2){if(part<16)return(p2[part]>>t)&1;int ax=(part&3)+1,ay=((part>>2)&3)+1,thr=((part>>4)&1)?(ax*2+ay):(ax+ay*2);return(ax*x+ay*y>=thr)?1:0;}
 int d=x+y,m=part&3;if(m==0)return(x==0)?0:(x<3?1:2);if(m==1)return(y==0)?0:(y<3?1:2);if(m==2)return(d<2)?0:(d<4?1:2);return(x<2)?((y<2)?0:1):2;
}
static void dec_bc7_blk(const uint8_t* blk,uint8_t out[64]){
 static const uint8_t sp[8][10]={{3,4,0,0,4,0,1,0,3,0},{2,6,0,0,6,0,0,1,3,0},{3,6,0,0,5,0,0,0,2,0},{2,6,0,0,7,0,1,0,2,0},{1,0,2,1,5,6,0,0,2,3},{1,0,2,0,7,8,0,0,2,2},{1,0,0,0,7,7,1,0,4,0},{2,6,0,0,5,5,1,0,2,0}};
 int mode=-1;for(int m=0;m<8;m++)if((blk[0]>>m)&1u){mode=m;break;}
 if(mode<0){memset(out,0,64);return;}
 BitRd br={blk,mode+1};int ns=sp[mode][0],part=sp[mode][1]?(int)br_bits(&br,sp[mode][1]):0,rot=sp[mode][2]?(int)br_bits(&br,sp[mode][2]):0,imod=sp[mode][3]?(int)br_bits(&br,sp[mode][3]):0;
 int cb=sp[mode][4],ab=sp[mode][5],epb=sp[mode][6],spb=sp[mode][7],isb=sp[mode][8],isb2=sp[mode][9],nep=ns*2;
 uint8_t ep[6][4];memset(ep,255,sizeof(ep));
 for(int ch=0;ch<3;ch++)for(int e=0;e<nep;e++)ep[e][ch]=(uint8_t)br_bits(&br,cb);
 if(ab>0)for(int e=0;e<nep;e++)ep[e][3]=(uint8_t)br_bits(&br,ab);
 if(epb){for(int e=0;e<nep;e++){uint32_t pb=br_bits(&br,1);for(int ch=0;ch<(ab?4:3);ch++)ep[e][ch]=(uint8_t)((ep[e][ch]<<1)|pb);}}
 else if(spb){for(int s=0;s<ns;s++){uint32_t pb=br_bits(&br,1);for(int ch=0;ch<3;ch++){ep[s*2][ch]=(uint8_t)((ep[s*2][ch]<<1)|pb);ep[s*2+1][ch]=(uint8_t)((ep[s*2+1][ch]<<1)|pb);}}}
 int ct=cb+(epb||spb),at=ab+epb;
 for(int e=0;e<nep;e++){for(int ch=0;ch<3;ch++)ep[e][ch]=bc7_uq(ep[e][ch],ct);ep[e][3]=ab?bc7_uq(ep[e][3],at):255u;}
 int anc[3]={0,-1,-1};uint8_t sub[16],ci[16]={0},ai[16]={0};
 for(int t=0;t<16;t++){int s=bc7_sub(ns,part,t);sub[t]=(uint8_t)s;if(s>0&&s<3&&(t==15||anc[s]<0))anc[s]=t;}
 int cb2=(mode==4&&imod)?isb2:isb,ab2=(mode==4&&imod)?isb:isb2;
 for(int t=0;t<16;t++)ci[t]=(uint8_t)br_bits(&br,(t==anc[sub[t]])?(cb2-1):cb2);
 if(isb2>0)for(int t=0;t<16;t++)ai[t]=(uint8_t)br_bits(&br,(t==0)?(ab2-1):ab2);
 for(int t=0;t<16;t++){
  int s=sub[t];const uint8_t* e0=ep[s*2],*e1=ep[s*2+1];uint8_t rgba[4];
  for(int ch=0;ch<3;ch++)rgba[ch]=bc7_lrp(e0[ch],e1[ch],ci[t],cb2);
  rgba[3]=isb2?bc7_lrp(e0[3],e1[3],ai[t],ab2):bc7_lrp(e0[3],e1[3],ci[t],cb2);
  if(rot==1){uint8_t q=rgba[3];rgba[3]=rgba[0];rgba[0]=q;}else if(rot==2){uint8_t q=rgba[3];rgba[3]=rgba[1];rgba[1]=q;}else if(rot==3){uint8_t q=rgba[3];rgba[3]=rgba[2];rgba[2]=q;}
  memcpy(out+t*4,rgba,4);
 }
}
static float half_to_float(uint16_t h){
 uint32_t s=(uint32_t)(h>>15)<<31,e=(uint32_t)((h>>10)&31u),m=(uint32_t)(h&1023u),u;
 if(e==31u)return 0.0f;
 if(e==0u){
  if(m==0u){u=s;}
  else{
   uint32_t shift=0u;
   while((m&1024u)==0u){m<<=1;shift++;}
   m&=1023u;
   u=s|((127u-14u-shift)<<23)|(m<<13);
  }
 }else{
  u=s|((e+112u)<<23)|(m<<13);
 }
 float f;memcpy(&f,&u,4);return f;
}
static uint8_t f01_to_u8(float v){
 if(!(v>0.0f))return 0u;
 if(v>=1.0f)return 255u;
 return(uint8_t)(v*255.0f+0.5f);
}

static int decode_tex_to_rgba32(const uint8_t* src,size_t sl,int w,int h,int fmt,uint8_t* dst){
 if(w<=0||h<=0||!src||!dst)return -1;
 size_t npx=(size_t)w*(size_t)h;
 if(fmt==4){if(sl<npx*4u)return -1;memcpy(dst,src,npx*4u);return 0;}
 if(fmt==3){if(sl<npx*3u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*3];dst[i*4+1]=src[i*3+1];dst[i*4+2]=src[i*3+2];dst[i*4+3]=255u;}return 0;}
 if(fmt==5){if(sl<npx*4u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*4+1];dst[i*4+1]=src[i*4+2];dst[i*4+2]=src[i*4+3];dst[i*4+3]=src[i*4];}return 0;}
 if(fmt==14){if(sl<npx*4u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*4+2];dst[i*4+1]=src[i*4+1];dst[i*4+2]=src[i*4];dst[i*4+3]=src[i*4+3];}return 0;}
 if(fmt==1||fmt==63){
  if(sl<npx)return -1;
  for(size_t i=0;i<npx;i++){uint8_t v=src[i];if(fmt==1){dst[i*4]=255;dst[i*4+1]=255;dst[i*4+2]=255;dst[i*4+3]=v;}else{dst[i*4]=v;dst[i*4+1]=v;dst[i*4+2]=v;dst[i*4+3]=255;}}
  return 0;
 }
 if(fmt==2){ /* ARGB4444 */
  if(sl<npx*2u)return -1;
  for(size_t i=0;i<npx;i++){uint16_t p=rd16l(src+i*2u);uint8_t a=(uint8_t)((p>>12)&15u),r=(uint8_t)((p>>8)&15u),g=(uint8_t)((p>>4)&15u),b=(uint8_t)(p&15u);dst[i*4]=(uint8_t)((r<<4)|r);dst[i*4+1]=(uint8_t)((g<<4)|g);dst[i*4+2]=(uint8_t)((b<<4)|b);dst[i*4+3]=(uint8_t)((a<<4)|a);}
  return 0;
 }
 if(fmt==13){ /* RGBA4444 */
  if(sl<npx*2u)return -1;
  for(size_t i=0;i<npx;i++){uint16_t p=rd16l(src+i*2u);uint8_t r=(uint8_t)((p>>12)&15u),g=(uint8_t)((p>>8)&15u),b=(uint8_t)((p>>4)&15u),a=(uint8_t)(p&15u);dst[i*4]=(uint8_t)((r<<4)|r);dst[i*4+1]=(uint8_t)((g<<4)|g);dst[i*4+2]=(uint8_t)((b<<4)|b);dst[i*4+3]=(uint8_t)((a<<4)|a);}
  return 0;
 }
 if(fmt==7){ /* RGB565 */
  if(sl<npx*2u)return -1;
  for(size_t i=0;i<npx;i++){unpack_rgb565(rd16l(src+i*2u),&dst[i*4],&dst[i*4+1],&dst[i*4+2]);dst[i*4+3]=255u;}
  return 0;
 }
 if(fmt==9){ /* R16 */
  if(sl<npx*2u)return -1;
  for(size_t i=0;i<npx;i++){uint8_t v=(uint8_t)(rd16l(src+i*2u)>>8);dst[i*4]=v;dst[i*4+1]=v;dst[i*4+2]=v;dst[i*4+3]=255u;}
  return 0;
 }
 if(fmt==62){ /* RG16 */
  if(sl<npx*2u)return -1;
  for(size_t i=0;i<npx;i++){dst[i*4]=src[i*2];dst[i*4+1]=src[i*2+1];dst[i*4+2]=0u;dst[i*4+3]=255u;}
  return 0;
 }
 if(fmt==17){ /* RGBAHalf */
  if(sl<npx*8u)return -1;
  for(size_t i=0;i<npx;i++){for(int c=0;c<4;c++)dst[i*4+c]=f01_to_u8(half_to_float(rd16l(src+i*8u+(size_t)c*2u)));}
  return 0;
 }
 if(fmt==20){ /* RGBAFloat */
  if(sl<npx*16u)return -1;
  for(size_t i=0;i<npx;i++){for(int c=0;c<4;c++)dst[i*4+c]=f01_to_u8(rdf32l(src+i*16u+(size_t)c*4u));}
  return 0;
 }
 if(fmt==10||fmt==12||fmt==25||fmt==26||fmt==27){
  int bw=(w+3)/4,bh=(h+3)/4;
  size_t bsz=(fmt==10||fmt==26)?8u:16u;
  if(sl<(size_t)bw*(size_t)bh*bsz)return -1;
  for(int by=0;by<bh;by++)for(int bx=0;bx<bw;bx++){
   uint8_t px[64];const uint8_t* blk=src+((size_t)by*(size_t)bw+(size_t)bx)*bsz;
   if(fmt==10)dec_dxt1_blk(blk,px,0);
   else if(fmt==12)dec_dxt5_blk(blk,px);
   else if(fmt==25)dec_bc7_blk(blk,px);
   else if(fmt==26){
    uint8_t rch[16];dec_bc4_blk(blk,rch);
    for(int i=0;i<16;i++){px[i*4]=rch[i];px[i*4+1]=rch[i];px[i*4+2]=rch[i];px[i*4+3]=255u;}
   }else{
    uint8_t rch[16],gch[16];dec_bc4_blk(blk,rch);dec_bc4_blk(blk+8,gch);
    for(int i=0;i<16;i++){px[i*4]=rch[i];px[i*4+1]=gch[i];px[i*4+2]=0u;px[i*4+3]=255u;}
   }
   for(int py=0;py<4;py++){int y=by*4+py;if(y>=h)continue;for(int px_i=0;px_i<4;px_i++){int x=bx*4+px_i;if(x>=w)continue;memcpy(dst+((size_t)y*(size_t)w+(size_t)x)*4u,px+(py*4+px_i)*4,4);}}
  }
  return 0;
 }
 return -1;
}

static void sanitize_name(const char* in,char* out,size_t cap){
 size_t j=0;for(size_t i=0;in&&in[i]&&j+1<cap;i++){unsigned char c=(unsigned char)in[i];out[j++]=(isalnum(c)||c=='.'||c=='_'||c=='-')?(char)c:'_';}
 while(j>0&&out[j-1]=='_')j--;
 if(j==0&&cap>5){memcpy(out,"skin",5);return;}
 out[j]='\0';
}
static int ends_with_ci(const char* s,const char* suf){size_t ls=strlen(s),lf=strlen(suf);return ls>=lf&&strcasecmp(s+ls-lf,suf)==0;}
static void json_esc(FILE* fp,const char* s){
 fputc('"',fp);
 for(const unsigned char* p=(const unsigned char*)s;p&&*p;p++){
  if(*p=='"'||*p=='\\'){fputc('\\',fp);fputc(*p,fp);}
  else if(*p=='\n')fputs("\\n",fp);
  else if(*p=='\r')fputs("\\r",fp);
  else if(*p=='\t')fputs("\\t",fp);
  else if(*p<0x20)fprintf(fp,"\\u%04x",*p);
  else fputc(*p,fp);
 }
 fputc('"',fp);
}

/* [PATCH:cbb-voices-graffiti] */
typedef struct{
 int has_stream;
 char id[64];
 char name[128];
 int32_t unlock_type;
 int32_t default_movestyle;
 int32_t idle_dance;
 int has_graf;
 char graf_title[128];
 char graf_author[128];
}StreamFooterInfo;

static int rd_cs_str(const uint8_t* f,size_t end,size_t* p,char* out,size_t cap){
 uint32_t len=0,sh=0;
 for(int i=0;i<5;i++){
  if(*p>=end)return -1;
  uint8_t b=f[(*p)++];
  len|=(uint32_t)(b&0x7Fu)<<sh;
  if(!(b&0x80u))break;
  sh+=7u;
 }
 if(*p+len>end)return -1;
 size_t cp=len<cap?len:(cap?cap-1u:0u);
 if(out&&cap){if(cp)memcpy(out,f+*p,cp);out[cp]='\0';}
 *p+=len;
 return 0;
}

static void parse_stream_footer(const uint8_t* f,size_t fl,StreamFooterInfo* si){
 memset(si,0,sizeof(*si));
 si->default_movestyle=-1;
 si->idle_dance=-1;
 if(fl<16u)return;
 if(memcmp(f+fl-7u,"STREAM",6)!=0||f[fl-1u]!=0u)return;
 uint32_t soff=rd32l(f+fl-11u);
 size_t end=fl-11u;
 if(soff==0||soff>=end)return;
 size_t p=(size_t)soff;
 uint8_t ver=f[p++];
 if(ver!=0u)return;
 if(rd_cs_str(f,end,&p,si->id,sizeof(si->id))!=0)return;
 if(p+8u>end)return;
 si->unlock_type=rdi32l(f+p);
 si->default_movestyle=rdi32l(f+p+4u);
 p+=8u;
 if(rd_cs_str(f,end,&p,si->name,sizeof(si->name))!=0)return;
 if(p+1u>end)return;
 si->has_graf=(f[p++]!=0u)?1:0;
 if(rd_cs_str(f,end,&p,si->graf_title,sizeof(si->graf_title))!=0)return;
 if(rd_cs_str(f,end,&p,si->graf_author,sizeof(si->graf_author))!=0)return;
 if(p+4u>end)return;
 si->idle_dance=rdi32l(f+p);p+=4u;
 si->has_stream=1;
}

typedef struct{char* name;uint8_t* data;size_t size;uint32_t flags;}UfsNode;
static int parse_unityfs_ex(const uint8_t* f,size_t fl,UfsNode** out_n,size_t* out_cnt,char* uv,size_t uvc,uint32_t* out_fmt,uint32_t* out_flg,int* out_bad_bfl){
 if(out_fmt)*out_fmt=0u;
 if(out_flg)*out_flg=0u;
 if(out_bad_bfl)*out_bad_bfl=0;
 if(fl<64||memcmp(f,"UnityFS\0",8)!=0)return -1;
 uint32_t fmt=rd32b(f+8);size_t p=12;while(p<fl&&f[p])p++;p++;
 size_t us=p;while(p<fl&&f[p])p++;if(p>=fl)return -1;
 size_t ul=p-us;if(ul>=uvc)ul=uvc-1u;memcpy(uv,f+us,ul);uv[ul]='\0';p++;
 if(p+20u>fl)return -1;
 uint64_t m_sz=rd64b(f+p);
 uint32_t csz=rd32b(f+p+8),dsz=rd32b(f+p+12),flg=rd32b(f+p+16);p+=20u;
 if(out_fmt)*out_fmt=fmt;
 if(out_flg)*out_flg=flg;
 size_t bundle_end=(m_sz>=64u&&m_sz<=fl)?(size_t)m_sz:fl;
 size_t bp0=(flg&0x80u)?(bundle_end-csz):(fmt>=7u?aln16(p):p);
 if(bp0<p||bp0+csz>bundle_end||!dsz||dsz>64u*1024u*1024u)return -2;
 uint8_t* bi=malloc(dsz);if(!bi)return -3;
 uint32_t bc0=flg&0x3Fu;
 if(bc0==0){if(csz<dsz){free(bi);return -4;}memcpy(bi,f+bp0,dsz);}
 else if(bc0==2u||bc0==3u){if(lz4_dec(f+bp0,csz,bi,dsz)!=0){free(bi);return -4;}}
 else{free(bi);return -4;}
 size_t dp0=(flg&0x80u)?((fmt>=7u||(flg&0x200u))?aln16(p):p):((flg&0x200u)?aln16(bp0+csz):(bp0+csz));
 if(dsz<24u){free(bi);return -5;}
 size_t bp=16u;uint32_t bcnt=rd32b(bi+bp);bp+=4u;
 if(bcnt>65535u||bp+(size_t)bcnt*10u+4u>dsz){free(bi);return -5;}
 size_t traw=0;for(uint32_t i=0;i<bcnt;i++)traw+=rd32b(bi+bp+(size_t)i*10u);
 if(!traw||traw>512u*1024u*1024u){free(bi);return -5;}
 uint8_t* raw=malloc(traw);if(!raw){free(bi);return -3;}
 size_t rp=0,sp=dp0;
 for(uint32_t i=0;i<bcnt;i++){
  uint32_t usz=rd32b(bi+bp),cb=rd32b(bi+bp+4u);uint16_t bfl=rd16b(bi+bp+8u);bp+=10u;
  if((bfl&0x40u)&&out_bad_bfl)*out_bad_bfl=1;
  if(sp+cb>bundle_end||rp+usz>traw){free(raw);free(bi);return -6;}
  uint16_t k=bfl&0x3Fu;int ok=0;
  if(k==0){if(cb>=usz){memcpy(raw+rp,f+sp,usz);ok=1;}}
  else if(k==1u)ok=(lzma_dec(f+sp,cb,raw+rp,usz)==0);
  else if(k==2u||k==3u)ok=(lz4_dec(f+sp,cb,raw+rp,usz)==0);
  if(!ok){free(raw);free(bi);return -7;}
  sp+=cb;rp+=usz;
 }
 if(bp+4u>dsz){free(raw);free(bi);return -5;}
 uint32_t ncnt=rd32b(bi+bp);bp+=4u;if(!ncnt||ncnt>1024u){free(raw);free(bi);return -5;}
 UfsNode* ns=calloc(ncnt,sizeof(UfsNode));if(!ns){free(raw);free(bi);return -3;}
 for(uint32_t i=0;i<ncnt;i++){
  if(bp+20u>dsz){for(uint32_t j=0;j<i;j++){free(ns[j].name);free(ns[j].data);}free(ns);free(raw);free(bi);return -5;}
  uint64_t no=rd64b(bi+bp),nz=rd64b(bi+bp+8u);uint32_t nf=rd32b(bi+bp+16u);bp+=20u;size_t s0=bp;
  while(bp<dsz&&bi[bp])bp++;
  if(bp>=dsz||no+nz>traw){for(uint32_t j=0;j<i;j++){free(ns[j].name);free(ns[j].data);}free(ns);free(raw);free(bi);return -5;}
  ns[i].name=strdup((const char*)(bi+s0));ns[i].size=(size_t)nz;ns[i].flags=nf;
  ns[i].data=malloc((size_t)nz+1u);if(ns[i].data){memcpy(ns[i].data,raw+no,(size_t)nz);ns[i].data[nz]='\0';}
  bp++;
 }
 free(raw);free(bi);*out_n=ns;*out_cnt=ncnt;return 0;
}
static int parse_unityfs(const uint8_t* f,size_t fl,UfsNode** out_n,size_t* out_cnt,char* uv,size_t uvc){
 return parse_unityfs_ex(f,fl,out_n,out_cnt,uv,uvc,NULL,NULL,NULL);
}

static int pack_unityfs(const char* opath,const char* uv,UfsNode* ns,size_t ncnt){
 size_t traw=0;for(size_t i=0;i<ncnt;i++)traw+=ns[i].size;
 uint8_t* raw=malloc(traw?traw:1u);if(!raw)return -1;
 size_t rp=0;for(size_t i=0;i<ncnt;i++){if(ns[i].size)memcpy(raw+rp,ns[i].data,ns[i].size);rp+=ns[i].size;}
 const size_t CH=131072u;size_t nb=(traw+CH-1u)/CH;if(!nb)nb=1u;
 BB bi={0},blk={0};bb_add(&bi,NULL,16u);bb32b(&bi,(uint32_t)nb);
 uint8_t* ct=malloc(CH+256u);if(!ct){free(raw);free(bi.d);return -1;}
 for(size_t b=0;b<nb;b++){
  /* Block flags MUST NOT include 0x40 (Streamed): libunity.so routes streamed LZ4
     through vtable+0x30 (0xb423cc), which unconditionally returns false. */
  size_t off=b*CH,uz=(off+CH<=traw)?CH:(traw-off),cz=lz4_enc(raw+off,uz,ct,CH+256u);uint16_t fl=0x03u;
  if(!cz||cz>=uz){cz=uz;fl=0x00u;bb_add(&blk,raw+off,uz);}else bb_add(&blk,ct,cz);
  bb32b(&bi,(uint32_t)uz);bb32b(&bi,(uint32_t)cz);bb16b(&bi,fl);
 }
 free(ct);free(raw);bb32b(&bi,(uint32_t)ncnt);uint64_t no=0;
 for(size_t i=0;i<ncnt;i++){bb64b(&bi,no);bb64b(&bi,(uint64_t)ns[i].size);bb32b(&bi,ns[i].flags);bb_add(&bi,ns[i].name,strlen(ns[i].name)+1u);no+=(uint64_t)ns[i].size;}
 size_t bc=bi.len+256u;uint8_t* bco=malloc(bc);size_t bcz=bco?lz4_enc(bi.d,bi.len,bco,bc):0;
 /* Match stock Unity 2021.3.27f1 Android bundles: fmt=8, 0x200|0x40|(0x03|0x00), 16-byte aligned sections. */
 uint32_t fl=0x243u;const uint8_t* bo=bco;if(!bcz||bcz>=bi.len){bo=bi.d;bcz=bi.len;fl=0x240u;}
 BB hd={0};bb_add(&hd,"UnityFS\0",8);bb32b(&hd,8u);bb_add(&hd,"5.x.x\0",6);
 const char* v=BRC_UNITY_VERSION;(void)uv;bb_add(&hd,v,strlen(v)+1u);size_t hm=hd.len;
 bb64b(&hd,0);bb32b(&hd,(uint32_t)bcz);bb32b(&hd,(uint32_t)bi.len);bb32b(&hd,fl);
 size_t hpad=aln16(hd.len)-hd.len;if(hpad)bb_add(&hd,NULL,hpad);
 size_t bp0=hd.len,dp0=aln16(bp0+bcz),dpad=dp0-(bp0+bcz);
 wr64b(hd.d+hm,(uint64_t)dp0+(uint64_t)blk.len);
 FILE* fp=fopen(opath,"wb");if(!fp){free(hd.d);free(bi.d);free(bco);free(blk.d);return -1;}
 static const uint8_t zeros[16]={0};
 fwrite(hd.d,1,hd.len,fp);fwrite(bo,1,bcz,fp);if(dpad)fwrite(zeros,1,dpad,fp);fwrite(blk.d,1,blk.len,fp);fclose(fp);
 free(hd.d);free(bi.d);free(bco);free(blk.d);return 0;
}

typedef struct{char** items;size_t count;}StrList;
static void sl_add(StrList* l,const char* s){
 if(!s||!s[0])return;
 for(size_t i=0;i<l->count;i++)if(!strcmp(l->items[i],s))return;
 char** np=realloc(l->items,(l->count+1u)*sizeof(char*));
 if(np){l->items=np;l->items[l->count++]=strdup(s);}
}
static void sl_free(StrList* l){for(size_t i=0;i<l->count;i++)free(l->items[i]);free(l->items);l->items=NULL;l->count=0;}

static const uint8_t* find_ress(UfsNode* ns,size_t n,size_t* sz){
 for(size_t i=0;i<n;i++)if(ends_with_ci(ns[i].name,".resS")){*sz=ns[i].size;return ns[i].data;}
 *sz=0;return NULL;
}

typedef struct{
 uint32_t ver;
 char sf_uv[64];
 uint32_t tp;
 uint8_t tt;
 int32_t tc;
 int32_t oc;
 uint64_t df;
 size_t meta_end;
 size_t types_off;
 size_t ot;
 int ot_aligned;
}CabInfo;

static int cab_inspect_info(const uint8_t* d,size_t sz,CabInfo* ci,int32_t** out_tcls){
 memset(ci,0,sizeof(*ci));
 if(out_tcls)*out_tcls=NULL;
 if(sz<64u||d[16]!=0)return -1;
 uint32_t ver=rd32b(d+8u);
 if(ver<22u)return -1;
 uint32_t msz=rd32b(d+20u);
 uint64_t df=rd64b(d+32u);
 if(df<48u||df>=sz)return -1;
 size_t meta_end=(size_t)df;
 if(msz>0u&&48u+(size_t)msz<=df)meta_end=48u+(size_t)msz;
 size_t p=48u,us=p;
 while(p<df&&d[p])p++;
 if(p>=df)return -1;
 size_t ul=p-us;if(ul>=sizeof(ci->sf_uv))ul=sizeof(ci->sf_uv)-1u;
 memcpy(ci->sf_uv,d+us,ul);ci->sf_uv[ul]='\0';
 p++;
 if(p+5u>df)return -1;
 uint32_t tp=rd32l(d+p);p+=4u;
 uint8_t tt=d[p++];
 if(p+4u>df)return -1;
 int32_t tc=rdi32l(d+p);p+=4u;
 if(tc<=0||tc>20000)return -1;
 size_t types_off=p;
 int32_t* cl=calloc((size_t)tc,4);if(!cl)return -1;
 for(int32_t i=0;i<tc;i++){
  if(p+7u>df){free(cl);return -1;}
  int32_t cid=rdi32l(d+p);p+=5u;
  int16_t si=(int16_t)rd16l(d+p);p+=2u;
  cl[i]=cid;
  if(si>=0||cid==114)p+=16u;
  p+=16u;
  if(tt){
   if(p+8u>df){free(cl);return -1;}
   uint32_t nc=rd32l(d+p),sbs=rd32l(d+p+4u);
   p+=8u+(size_t)nc*32u+(size_t)sbs;
   if(p+4u>df){free(cl);return -1;}
   uint32_t dc=rd32l(d+p);
   p+=4u+(size_t)dc*4u;
  }
  if(p>df){free(cl);return -1;}
 }
 if(p+4u>df){free(cl);return -1;}
 int32_t oc=rdi32l(d+p);p+=4u;
 if(oc<=0||oc>500000){free(cl);return -1;}
 size_t cd[2]={aln4(p),p},ot=(size_t)-1;
 int ot_al=1;
 for(int c=0;c<2;c++){
  size_t q=cd[c];if(q+(size_t)oc*24u>df)continue;
  int ok=1,ck=oc<8?oc:8;
  for(int k=0;k<ck;k++){
   int64_t bs=rdi64l(d+q+(size_t)k*24u+8u);
   uint32_t bz=rd32l(d+q+(size_t)k*24u+16u);
   int32_t ti=rdi32l(d+q+(size_t)k*24u+20u);
   if(bs<0||!bz||ti<0||ti>=tc||df+(uint64_t)bs+bz>sz){ok=0;break;}
  }
  if(ok){ot=q;ot_al=(q==aln4(p));break;}
 }
 if(ot==(size_t)-1){free(cl);return -1;}
 if(meta_end<ot+(size_t)oc*24u)meta_end=(size_t)df;
 ci->ver=ver;ci->tp=tp;ci->tt=tt;ci->tc=tc;ci->oc=oc;
 ci->df=df;ci->meta_end=meta_end;ci->types_off=types_off;ci->ot=ot;ci->ot_aligned=ot_al;
 if(out_tcls)*out_tcls=cl;else free(cl);
 return 0;
}

static int cab_needs_android_rewrite(const uint8_t* d,size_t sz,CabInfo* out_ci){
 CabInfo ci;
 if(cab_inspect_info(d,sz,&ci,NULL)!=0)return -1;
 if(out_ci)*out_ci=ci;
 if(strcmp(ci.sf_uv,BRC_UNITY_VERSION)!=0)return 1;
 if(ci.tp!=BRC_TARGET_PLATFORM)return 1;
 if(ci.tt==0)return 1;
 return 0;
}

static void bb_emit_dummy_typetree(BB* m){
 static const char strbuf[12]={'O','b','j','e','c','t','\0','B','a','s','e','\0'};
 bb32l(m,1u);
 bb32l(m,(uint32_t)sizeof(strbuf));
 uint8_t node[32];
 memset(node,0,sizeof(node));
 wr16l(node+0u,2u);
 wr32l(node+4u,0u);
 wr32l(node+8u,7u);
 wr32l(node+12u,0xFFFFFFFFu);
 bb_add(m,node,sizeof(node));
 bb_add(m,strbuf,sizeof(strbuf));
 bb32l(m,0u);
}

static int cab_rebuild_for_android(const uint8_t* orig_d,size_t orig_sz,const CabInfo* ci,
                                   const uint8_t* new_objs_table,const uint8_t* data_ptr,size_t data_len,
                                   uint8_t** out_buf,size_t* out_sz){
 BB m={0};
 if(bb_add(&m,orig_d,48u)!=0)return -1;
 bb_add(&m,BRC_UNITY_VERSION,strlen(BRC_UNITY_VERSION)+1u);
 bb32l(&m,BRC_TARGET_PLATFORM);
 bb8(&m,1u);
 bb32l(&m,(uint32_t)ci->tc);
 size_t p=ci->types_off;
 for(int32_t i=0;i<ci->tc;i++){
  size_t tstart=p;
  if(p+7u>ci->df){free(m.d);return -1;}
  int32_t cid=rdi32l(orig_d+p);p+=5u;
  int16_t si=(int16_t)rd16l(orig_d+p);p+=2u;
  if(si>=0||cid==114)p+=16u;
  p+=16u;
  if(ci->tt){
   if(p+8u>ci->df){free(m.d);return -1;}
   uint32_t nc=rd32l(orig_d+p),sbs=rd32l(orig_d+p+4u);
   p+=8u+(size_t)nc*32u+(size_t)sbs;
   if(p+4u>ci->df){free(m.d);return -1;}
   uint32_t dc=rd32l(orig_d+p);
   p+=4u+(size_t)dc*4u;
   if(p>ci->df){free(m.d);return -1;}
   bb_add(&m,orig_d+tstart,p-tstart);
  }else{
   if(p>ci->df){free(m.d);return -1;}
   bb_add(&m,orig_d+tstart,p-tstart);
   bb_emit_dummy_typetree(&m);
  }
 }
 bb32l(&m,(uint32_t)ci->oc);
 if(ci->ot_aligned){
  size_t ap=aln4(m.len);
  if(ap>m.len)bb_add(&m,NULL,ap-m.len);
 }
 bb_add(&m,new_objs_table,(size_t)ci->oc*24u);
 size_t tail_off=ci->ot+(size_t)ci->oc*24u;
 if(ci->meta_end>tail_off&&ci->meta_end<=orig_sz){
  bb_add(&m,orig_d+tail_off,ci->meta_end-tail_off);
 }
 size_t new_df=aln16(m.len);
 if(new_df>m.len)bb_add(&m,NULL,new_df-m.len);
 size_t fcs=new_df+data_len;
 uint8_t* fc=malloc(fcs);
 if(!fc){free(m.d);return -1;}
 memcpy(fc,m.d,new_df);
 free(m.d);
 if(data_len)memcpy(fc+new_df,data_ptr,data_len);
 wr32b(fc+0u,0u);wr32b(fc+4u,0u);wr32b(fc+8u,ci->ver);wr32b(fc+12u,0u);
 wr32b(fc+20u,(uint32_t)(new_df-48u));
 wr64b(fc+24u,(uint64_t)fcs);
 wr64b(fc+32u,(uint64_t)new_df);
 *out_buf=fc;*out_sz=fcs;
 return 0;
}

/* CrewBoom structured extraction */
#define CB_MAX_OUTFITS 4
#define CB_MAX_RENDS 64
#define CB_MAX_MATS_PER_REND 16
#define CB_VOICE_SLOTS 7
#define CB_MAX_VOICE_CLIPS 16

typedef struct{
 int64_t pid;
 int32_t cid;
 uint64_t obs;
 uint32_t obz;
}CabEnt;

typedef struct{
 int64_t pid;
 int64_t go_pid;
 int32_t cid;
 char name[128];
 int is_cutout;
 char* container_key;
}CabObj;

typedef struct{
 char asset_key[256];
 int use_shader;
 int cutout;
}CbMatSlot;

typedef struct{
 char renderer_name[128];
 int enabled;
 CbMatSlot mats[CB_MAX_MATS_PER_REND];
 int mat_count;
}CbOutfitRend;

typedef struct{
 char name[64];
 CbOutfitRend rends[CB_MAX_RENDS];
 int rend_count;
}CbOutfit;

typedef struct{
 int valid;
 char char_name[128];
 char guid[64];
 int32_t freestyle_anim;
 int32_t bounce_anim;
 int32_t default_ms;
 int32_t can_blink;
 int64_t root_go_pid;
 char root_prefab_key[256];
 char renderer_names[CB_MAX_RENDS][128];
 int64_t renderer_pids[CB_MAX_RENDS];
 int renderer_count;
 CbOutfit outfits[CB_MAX_OUTFITS];
 int outfit_count;
 char graf_mat_key[256]; char graf_tex_key[256];
 char graf_title[128]; char graf_artist[128];
 char voice_keys[CB_VOICE_SLOTS][CB_MAX_VOICE_CLIPS][128];
 int voice_counts[CB_VOICE_SLOTS];
}CbDef;

typedef struct{
 int64_t pid;
 char key[256];
}ContainerExtra;

static int rd_unity_str(const uint8_t* o,uint32_t oz,size_t* p,char* out,size_t cap){
 if(*p+4u>oz)return -1;
 uint32_t l=rd32l(o+*p);*p+=4u;
 if(l>65535u||*p+l>oz)return -1;
 if(out&&cap){size_t c=l<cap?l:cap-1u;if(c)memcpy(out,o+*p,c);out[c]='\0';}
 *p+=aln4(l);
 return (*p<=oz)?0:-1;
}

static int find_obj_idx(const CabObj* objs,int n,int64_t pid){
 for(int i=0;i<n;i++)if(objs[i].pid==pid)return i;
 return -1;
}

static int has_substr_ci(const char* h,const char* n){
 if(!h||!n||!n[0])return 0;
 size_t nl=strlen(n);
 for(const char* p=h;*p;p++)if(strncasecmp(p,n,nl)==0)return 1;
 return 0;
}

static void inspect_material_obj(const uint8_t* o,uint32_t oz,char* out_name,size_t ncap,int* out_cutout){
 *out_cutout=0;if(ncap)out_name[0]='\0';
 size_t op=0;
 if(rd_unity_str(o,oz,&op,out_name,ncap)!=0)return;
 if(op+12u>oz)return;
 op+=12u; /* PPtr<Shader> */
 /* Unity 2021.3+: m_ValidKeywords (vec<str>), m_InvalidKeywords (vec<str>) */
 for(int kwv=0;kwv<2&&op+4u<=oz;kwv++){
  uint32_t kc=rd32l(o+op);if(kc>256u)return;
  op+=4u;
  for(uint32_t i=0;i<kc;i++){
   char kw[96];if(rd_unity_str(o,oz,&op,kw,sizeof(kw))!=0)return;
   if(kwv==0&&(strcasecmp(kw,"_ALPHATEST_ON")==0||strcasecmp(kw,"_ALPHABLEND_ON")==0||strcasecmp(kw,"_ALPHAPREMULTIPLY_ON")==0))
    *out_cutout=1;
  }
 }
 if(op+12u>oz)return;
 /* m_LightmapFlags(4), m_EnableInstancingVariants+m_DoubleSidedGI+pad(4), m_CustomRenderQueue(4) */
 int32_t rq=rdi32l(o+op+8u);
 op+=12u;
 if(rq>=2450&&rq<=3500)*out_cutout=1;
 /* stringTagMap */
 if(op+4u<=oz){
  uint32_t tc=rd32l(o+op);op+=4u;
  if(tc<=64u){
   for(uint32_t i=0;i<tc;i++){
    char k[64],v[64];
    if(rd_unity_str(o,oz,&op,k,sizeof(k))!=0||rd_unity_str(o,oz,&op,v,sizeof(v))!=0)return;
    if(strcasecmp(k,"RenderType")==0&&(has_substr_ci(v,"Cutout")||has_substr_ci(v,"Transparent")))*out_cutout=1;
   }
  }else return;
 }
 /* disabledShaderPasses */
 if(op+4u<=oz){
  uint32_t dc=rd32l(o+op);op+=4u;
  if(dc<=64u){for(uint32_t i=0;i<dc;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0)return;}}else return;
 }
 /* m_TexEnvs */
 if(op+4u<=oz){
  uint32_t tec=rd32l(o+op);op+=4u;
  if(tec<=128u){
   for(uint32_t i=0;i<tec;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0||op+28u>oz)return;op+=28u;}
  }else return;
 }
 /* m_Ints (Unity 2021.1+) */
 if(op+4u<=oz){
  uint32_t ic=rd32l(o+op);op+=4u;
  if(ic<=256u){for(uint32_t i=0;i<ic;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0||op+4u>oz)return;op+=4u;}}else return;
 }
 /* m_Floats */
 if(op+4u<=oz){
  uint32_t fc=rd32l(o+op);op+=4u;
  if(fc<=256u){
   for(uint32_t i=0;i<fc;i++){
    char fn[64];if(rd_unity_str(o,oz,&op,fn,sizeof(fn))!=0||op+4u>oz)return;
    float fv=rdf32l(o+op);op+=4u;
    if((strcasecmp(fn,"_AlphaClip")==0||strcasecmp(fn,"_Mode")==0)&&fv>=0.5f)*out_cutout=1;
   }
  }
 }
}

static int64_t find_material_maintex_pid(const uint8_t* o,uint32_t oz){
 size_t op=0;
 if(rd_unity_str(o,oz,&op,NULL,0)!=0)return 0;
 if(op+12u>oz)return 0;
 op+=12u; /* PPtr<Shader> */
 for(int kwv=0;kwv<2&&op+4u<=oz;kwv++){
  uint32_t kc=rd32l(o+op);if(kc>256u)return 0;
  op+=4u;
  for(uint32_t i=0;i<kc;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0)return 0;}
 }
 if(op+12u>oz)return 0;
 op+=12u;
 if(op+4u<=oz){
  uint32_t tc=rd32l(o+op);op+=4u;
  if(tc>64u)return 0;
  for(uint32_t i=0;i<tc;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0||rd_unity_str(o,oz,&op,NULL,0)!=0)return 0;}
 }
 if(op+4u<=oz){
  uint32_t dc=rd32l(o+op);op+=4u;
  if(dc>64u)return 0;
  for(uint32_t i=0;i<dc;i++){if(rd_unity_str(o,oz,&op,NULL,0)!=0)return 0;}
 }
 int64_t fallback_pid=0;
 if(op+4u<=oz){
  uint32_t tec=rd32l(o+op);op+=4u;
  if(tec>128u)return 0;
  for(uint32_t i=0;i<tec;i++){
   char tn[64]="";
   if(rd_unity_str(o,oz,&op,tn,sizeof(tn))!=0||op+28u>oz)return 0;
   int32_t tfid=rdi32l(o+op);
   int64_t tpid=rdi64l(o+op+4u);
   op+=28u;
   if(tfid==0&&tpid!=0){
    if(strcmp(tn,"_MainTex")==0)return tpid;
    if(!fallback_pid&&(strcmp(tn,"_BaseMap")==0||strcmp(tn,"_BaseColorMap")==0||
       strcmp(tn,"_Albedo")==0||strcmp(tn,"_AlbedoMap")==0||
       strcmp(tn,"_Diffuse")==0||strcmp(tn,"_Tex")==0)){
     fallback_pid=tpid;
    }
   }
  }
 }
 return fallback_pid;
}
static int add_container_extra(ContainerExtra** out_extras,int* out_extra_cnt,CabObj* objs,int32_t oc,int64_t pid,const char* key){
 int oi=find_obj_idx(objs,oc,pid);
 if(oi<0||!key||!key[0])return 0;
 if(objs[oi].container_key)return 1;
 ContainerExtra* ne=realloc(*out_extras,(size_t)(*out_extra_cnt+1)*sizeof(ContainerExtra));
 if(!ne)return 0;
 *out_extras=ne;
 ne[*out_extra_cnt].pid=pid;
 snprintf(ne[*out_extra_cnt].key,sizeof(ne[*out_extra_cnt].key),"%s",key);
 (*out_extra_cnt)++;
 objs[oi].container_key=strdup(key);
 return 1;
}
static int is_valid_outfit_obj(
  const uint8_t* d, size_t df, const CabEnt* ents, int32_t oc, CabObj* objs, int64_t opid){
 int oi=find_obj_idx(objs,oc,opid);
 if(oi<0||objs[oi].cid!=114)return 0;
 const uint8_t* oo=d+df+ents[oi].obs;uint32_t ooz=ents[oi].obz;
 if(ooz<44u)return 0;
 size_t q=28u;
 if(rd_unity_str(oo,ooz,&q,NULL,0)!=0)return 0;
 char oname[96]="";
 if(rd_unity_str(oo,ooz,&q,oname,sizeof(oname))!=0||!oname[0])return 0;
 for(size_t k=0;oname[k];k++)if((unsigned char)oname[k]<32)return 0;
 if(q+4u>ooz)return 0;
 uint32_t ecnt=rd32l(oo+q);q+=4u;
 if(ecnt<1u||ecnt>CB_MAX_RENDS||q+aln4(ecnt)+4u>ooz)return 0;
 q+=aln4(ecnt);
 uint32_t mcnt=rd32l(oo+q);q+=4u;
 if(mcnt<1u||mcnt>CB_MAX_RENDS||q+(size_t)mcnt*12u>ooz)return 0;
 int ok_ref=0;
 for(uint32_t r=0;r<mcnt;r++){
  int32_t rfid=rdi32l(oo+q+(size_t)r*12u);
  int64_t rpid=rdi64l(oo+q+(size_t)r*12u+4u);
  if(rfid==0&&rpid!=0){
   int ri=find_obj_idx(objs,oc,rpid);
   if(ri>=0&&objs[ri].cid==114)ok_ref=1;
  }
 }
 return ok_ref;
}

static int try_parse_chardef_body(
  const uint8_t* d, size_t df, const CabEnt* ents, int32_t oc, CabObj* objs,
  const uint8_t* obj, uint32_t obz, size_t p_rcnt, int64_t go_pid,
  const char* cname, int32_t free_a, int32_t bnc_a, int32_t dms,
  CbDef* cb, ContainerExtra** out_extras, int* out_extra_cnt){
 if(p_rcnt+4u>obz)return 0;
 uint32_t rcnt=rd32l(obj+p_rcnt);
 size_t p=p_rcnt+4u;
 if(rcnt<1u||rcnt>CB_MAX_RENDS||p+(size_t)rcnt*12u+4u>obz)return 0;
 for(uint32_t r=0;r<rcnt;r++){
  int32_t rfid=rdi32l(obj+p+(size_t)r*12u);
  int64_t rpid=rdi64l(obj+p+(size_t)r*12u+4u);
  if(rfid!=0)return 0;
  int ri=find_obj_idx(objs,oc,rpid);
  if(ri<0||(objs[ri].cid!=137&&objs[ri].cid!=23))return 0;
 }
 size_t r_off=p;p+=(size_t)rcnt*12u;
 uint32_t ocnt=rd32l(obj+p);p+=4u;
 if(ocnt>16u||p+(size_t)ocnt*12u>obz)return 0;
 for(uint32_t o=0;o<ocnt;o++){
  int32_t ofid=rdi32l(obj+p+(size_t)o*12u);
  int64_t opid=rdi64l(obj+p+(size_t)o*12u+4u);
  if(opid!=0){
   if(ofid!=0)return 0;
   int oi=find_obj_idx(objs,oc,opid);
   if(oi<0||objs[oi].cid!=114)return 0;
  }
 }
 cb->valid=1;
 snprintf(cb->char_name,sizeof(cb->char_name),"%s",cname);
 cb->freestyle_anim=free_a;cb->bounce_anim=bnc_a;cb->default_ms=dms;
 cb->root_go_pid=go_pid;
 cb->renderer_count=(int)rcnt;
 for(uint32_t r=0;r<rcnt;r++){
  int64_t rpid=rdi64l(obj+r_off+(size_t)r*12u+4u);
  cb->renderer_pids[r]=rpid;
  int ri=find_obj_idx(objs,oc,rpid);
  snprintf(cb->renderer_names[r],sizeof(cb->renderer_names[r]),"%s",(ri>=0&&objs[ri].name[0])?objs[ri].name:"Renderer");
 }
 size_t o_off=p;p+=(size_t)ocnt*12u;
 if(p+12u<=obz){
  int32_t gfid=rdi32l(obj+p);
  int64_t gpid=rdi64l(obj+p+4u);
  p+=12u;
  char gtitle[128]="",gartist[128]="";
  if(rd_unity_str(obj,obz,&p,gtitle,sizeof(gtitle))==0&&rd_unity_str(obj,obz,&p,gartist,sizeof(gartist))==0){
   if(gtitle[0])snprintf(cb->graf_title,sizeof(cb->graf_title),"%s",gtitle);
   if(gartist[0])snprintf(cb->graf_artist,sizeof(cb->graf_artist),"%s",gartist);
   if(gfid==0&&gpid!=0){
    int gi=find_obj_idx(objs,oc,gpid);
    if(gi>=0&&objs[gi].cid==21){
     char gkey[256];
     int g_extra_ok=1;
     if(objs[gi].container_key)snprintf(gkey,sizeof(gkey),"%s",objs[gi].container_key);
     else{
      snprintf(gkey,sizeof(gkey),"__brc_graf/graffiti.mat");
      g_extra_ok=add_container_extra(out_extras,out_extra_cnt,objs,oc,gpid,gkey);
     }
     if(g_extra_ok)snprintf(cb->graf_mat_key,sizeof(cb->graf_mat_key),"%s",gkey);
     int64_t tpid=find_material_maintex_pid(d+df+ents[gi].obs,ents[gi].obz);
     if(tpid!=0){
      int ti=find_obj_idx(objs,oc,tpid);
      if(ti>=0&&objs[ti].cid==28){
       char tkey[256];
       int t_ok=1;
       if(objs[ti].container_key)snprintf(tkey,sizeof(tkey),"%s",objs[ti].container_key);
       else{
        snprintf(tkey,sizeof(tkey),"__brc_graf/graffiti.tex");
        t_ok=add_container_extra(out_extras,out_extra_cnt,objs,oc,tpid,tkey);
       }
       if(t_ok)snprintf(cb->graf_tex_key,sizeof(cb->graf_tex_key),"%s",tkey);
      }
     }
    }else if(gi>=0&&objs[gi].cid==28){
     char tkey[256];
     int t_ok=1;
     if(objs[gi].container_key)snprintf(tkey,sizeof(tkey),"%s",objs[gi].container_key);
     else{
      snprintf(tkey,sizeof(tkey),"__brc_graf/graffiti.tex");
      t_ok=add_container_extra(out_extras,out_extra_cnt,objs,oc,gpid,tkey);
     }
     if(t_ok)snprintf(cb->graf_tex_key,sizeof(cb->graf_tex_key),"%s",tkey);
    }
   }
   static const char* const v_slot_names[CB_VOICE_SLOTS]={"die","diefall","talk","boosttrick","combo","gethit","jump"};
   int v_ok=1;
   for(int v=0;v<CB_VOICE_SLOTS;v++){
    if(p+4u>obz){v_ok=0;break;}
    uint32_t vc=rd32l(obj+p);p+=4u;
    if(vc>256u||p+(size_t)vc*12u>obz){v_ok=0;break;}
    int saved=0;
    for(uint32_t k=0;k<vc;k++){
     int32_t vfid=rdi32l(obj+p+(size_t)k*12u);
     int64_t vpid=rdi64l(obj+p+(size_t)k*12u+4u);
     if(vfid==0&&vpid!=0&&saved<CB_MAX_VOICE_CLIPS){
      int vi=find_obj_idx(objs,oc,vpid);
      if(vi>=0&&objs[vi].cid==83){
       char vkey[128];
       int v_extra_ok=1;
       if(objs[vi].container_key){
        snprintf(vkey,sizeof(vkey),"%s",objs[vi].container_key);
       }else{
        char vsn[48];
        sanitize_name(objs[vi].name[0]?objs[vi].name:"clip",vsn,sizeof(vsn));
        for(char* c=vsn;*c;c++)*c=(char)tolower((unsigned char)*c);
        snprintf(vkey,sizeof(vkey),"__brc_voice/%s_%d_%s.clip",v_slot_names[v],saved,vsn);
        v_extra_ok=add_container_extra(out_extras,out_extra_cnt,objs,oc,vpid,vkey);
       }
       if(v_extra_ok){
        snprintf(cb->voice_keys[v][saved],sizeof(cb->voice_keys[v][saved]),"%s",vkey);
        saved++;
       }
      }
     }
    }
    cb->voice_counts[v]=saved;
    p+=(size_t)vc*12u;
   }
   if(v_ok&&p+8u<=obz){
    cb->can_blink=(rd32l(obj+p)!=0)?1:0;p+=4u;
    rd_unity_str(obj,obz,&p,cb->guid,sizeof(cb->guid));
   }
  }
 }
 int out_max=(int)ocnt<CB_MAX_OUTFITS?(int)ocnt:CB_MAX_OUTFITS;
 for(int oidx=0;oidx<out_max;oidx++){
  int64_t opid=rdi64l(obj+o_off+(size_t)oidx*12u+4u);
  int oi=find_obj_idx(objs,oc,opid);
  if(oi<0||objs[oi].cid!=114)continue;
  const uint8_t* oo=d+df+ents[oi].obs;uint32_t ooz=ents[oi].obz;
  size_t q=28u;
  if(rd_unity_str(oo,ooz,&q,NULL,0)!=0)continue;
  CbOutfit* co=&cb->outfits[cb->outfit_count];
  memset(co,0,sizeof(*co));
  if(rd_unity_str(oo,ooz,&q,co->name,sizeof(co->name))!=0)continue;
  if(!co->name[0])snprintf(co->name,sizeof(co->name),"Outfit %d",oidx+1);
  if(q+4u>ooz)continue;
  uint32_t ecnt=rd32l(oo+q);q+=4u;
  if(ecnt>CB_MAX_RENDS||q+aln4(ecnt)+4u>ooz)continue;
  const uint8_t* enb=oo+q;q+=aln4(ecnt);
  uint32_t mcnt=rd32l(oo+q);q+=4u;
  if(mcnt>CB_MAX_RENDS||q+(size_t)mcnt*12u>ooz)continue;
  int nrend=cb->renderer_count;
  if((int)ecnt<nrend)nrend=(int)ecnt;
  if((int)mcnt<nrend)nrend=(int)mcnt;
  co->rend_count=nrend;
  for(int r=0;r<nrend;r++){
   CbOutfitRend* cr=&co->rends[r];
   snprintf(cr->renderer_name,sizeof(cr->renderer_name),"%s",cb->renderer_names[r]);
   cr->enabled=enb[r]?1:0;
   int64_t rpid=rdi64l(oo+q+(size_t)r*12u+4u);
   int ri=find_obj_idx(objs,oc,rpid);
   if(ri<0||objs[ri].cid!=114)continue;
   const uint8_t* ro=d+df+ents[ri].obs;uint32_t roz=ents[ri].obz;
   size_t u=28u;
   if(rd_unity_str(ro,roz,&u,NULL,0)!=0||u+4u>roz)continue;
   uint32_t nmat=rd32l(ro+u);u+=4u;
   if(nmat>64u||u+(size_t)nmat*12u>roz)continue;
   size_t mp=u;u+=(size_t)nmat*12u;
   const uint8_t* us=NULL;
   uint32_t nuse=0;
   int single_us=1;
   if(u+4u<=roz){
    nuse=rd32l(ro+u);u+=4u;
    if(u==roz&&nuse<=1u)single_us=(nuse!=0u)?1:0;
    else if(nuse<=64u&&u+aln4(nuse)<=roz)us=ro+u;
   }
   int nm=(int)nmat<CB_MAX_MATS_PER_REND?(int)nmat:CB_MAX_MATS_PER_REND;
   cr->mat_count=nm;
   for(int m=0;m<nm;m++){
    int32_t mfid=rdi32l(ro+mp+(size_t)m*12u);
    int64_t mpid=rdi64l(ro+mp+(size_t)m*12u+4u);
    cr->mats[m].use_shader=(us&&m<(int)nuse)?(us[m]?1:0):single_us;
    if(mfid==0&&mpid!=0){
     int mi=find_obj_idx(objs,oc,mpid);
     if(mi>=0){
      cr->mats[m].cutout=objs[mi].is_cutout;
      if(objs[mi].container_key){
       snprintf(cr->mats[m].asset_key,sizeof(cr->mats[m].asset_key),"%s",objs[mi].container_key);
      }else{
       char msn[96];sanitize_name(objs[mi].name[0]?objs[mi].name:"mat",msn,sizeof(msn));
       for(char* c=msn;*c;c++)*c=(char)tolower((unsigned char)*c);
       snprintf(cr->mats[m].asset_key,sizeof(cr->mats[m].asset_key),"__brc_mat/%lld_%s.mat",(long long)mpid,msn);
       objs[mi].container_key=strdup(cr->mats[m].asset_key);
       ContainerExtra* ne=realloc(*out_extras,(size_t)(*out_extra_cnt+1)*sizeof(ContainerExtra));
       if(ne){
        *out_extras=ne;
        ne[*out_extra_cnt].pid=mpid;
        snprintf(ne[*out_extra_cnt].key,sizeof(ne[*out_extra_cnt].key),"%s",cr->mats[m].asset_key);
        (*out_extra_cnt)++;
       }
      }
     }
    }
   }
  }
  cb->outfit_count++;
 }
 return 1;
}

static void parse_crewboom_cab(
  const uint8_t* d,size_t df,const CabEnt* ents,int32_t oc,
  const StreamFooterInfo* sfi,CbDef* cb,
  ContainerExtra** out_extras,int* out_extra_cnt,
  StrList* pf,StrList* ms,int* has_container){
 memset(cb,0,sizeof(*cb));
 cb->freestyle_anim=-1;cb->bounce_anim=-1;cb->default_ms=-1;
 *out_extras=NULL;*out_extra_cnt=0;*has_container=0;
 CabObj* objs=calloc((size_t)oc,sizeof(CabObj));
 if(!objs)return;
 for(int32_t i=0;i<oc;i++){
  objs[i].pid=ents[i].pid;objs[i].cid=ents[i].cid;
  const uint8_t* obj=d+df+ents[i].obs;uint32_t obz=ents[i].obz;
  if(ents[i].cid==1&&obz>=12u){
   uint32_t cc=rd32l(obj);size_t np=4u+(size_t)cc*12u+4u;
   objs[i].go_pid=ents[i].pid;
   if(np+4u<=obz){size_t tp=np;rd_unity_str(obj,obz,&tp,objs[i].name,sizeof(objs[i].name));}
  }else if((ents[i].cid==137||ents[i].cid==23)&&obz>=16u){
   objs[i].go_pid=rdi64l(obj+4u);
  }else if(ents[i].cid==21&&obz>=16u){
   inspect_material_obj(obj,obz,objs[i].name,sizeof(objs[i].name),&objs[i].is_cutout);
  }else if(ents[i].cid==43&&obz>4u){
   size_t tp=0;rd_unity_str(obj,obz,&tp,objs[i].name,sizeof(objs[i].name));
   if(objs[i].name[0])sl_add(ms,objs[i].name);
  }else if((ents[i].cid==83||ents[i].cid==28)&&obz>4u){
   size_t tp=0;rd_unity_str(obj,obz,&tp,objs[i].name,sizeof(objs[i].name));
  }
 }
 /* Resolve renderer GameObject names + scan AssetBundle m_Container */
 for(int32_t i=0;i<oc;i++){
  if((objs[i].cid==137||objs[i].cid==23)&&objs[i].go_pid){
   int gi=find_obj_idx(objs,oc,objs[i].go_pid);
   if(gi>=0)snprintf(objs[i].name,sizeof(objs[i].name),"%s",objs[gi].name);
  }
  if(ents[i].cid==142&&ents[i].obz>16u){
   *has_container=1;
   const uint8_t* o=d+df+ents[i].obs;uint32_t osz=ents[i].obz;size_t op=0;
   if(rd_unity_str(o,osz,&op,NULL,0)==0&&op+4u<=osz){
    uint32_t plc=rd32l(o+op);op+=4u+(size_t)plc*12u;
    if(op+4u<=osz){
     uint32_t cc=rd32l(o+op);op+=4u;
     for(uint32_t k=0;k<cc&&op+4u<=osz;k++){
      char path[512]="";if(rd_unity_str(o,osz,&op,path,sizeof(path))!=0||op+20u>osz)break;
      int32_t fid=rdi32l(o+op+8u);int64_t apid=rdi64l(o+op+12u);op+=20u;
      if(ends_with_ci(path,".prefab"))sl_add(pf,path);
      if(fid==0&&apid!=0){
       int oi=find_obj_idx(objs,oc,apid);
       if(oi>=0&&!objs[oi].container_key)objs[oi].container_key=strdup(path);
      }
     }
    }
   }
  }
 }

  /* Find CharacterDefinition MonoBehaviour (cid == 114): LD-CrewBoom (A), Standard CrewBoom (B), Minimal (C) */
 for(int32_t i=0;i<oc&&!cb->valid;i++){
  if(ents[i].cid!=114||ents[i].obz<64u)continue;
  const uint8_t* obj=d+df+ents[i].obs;uint32_t obz=ents[i].obz;
  int64_t go_pid=rdi64l(obj+4u);
  size_t op=28u;
  if(rd_unity_str(obj,obz,&op,NULL,0)!=0)continue;
  size_t p=op;
  char cname[128]="";
  if(rd_unity_str(obj,obz,&p,cname,sizeof(cname))!=0||!cname[0]||p+12u>obz)continue;
  int bad=0;for(size_t k=0;cname[k];k++)if((unsigned char)cname[k]<32){bad=1;break;}
  if(bad)continue;
  int32_t free_a=rdi32l(obj+p),bnc_a=rdi32l(obj+p+4u);
  if(free_a<-1||free_a>64||bnc_a<-1||bnc_a>64)continue;
  if(p+20u<=obz){
   int32_t dms=rdi32l(obj+p+8u),utype=rdi32l(obj+p+12u);
   size_t pa=p+16u;char boe[128]="";
   if(dms>=0&&dms<=10&&utype>=0&&utype<=10&&rd_unity_str(obj,obz,&pa,boe,sizeof(boe))==0&&pa+8u<=obz&&rd32l(obj+pa)<=1u){
    if(try_parse_chardef_body(d,df,ents,oc,objs,obj,obz,pa+4u,go_pid,cname,free_a,bnc_a,dms,cb,out_extras,out_extra_cnt))continue;
   }
  }
  if(p+16u<=obz){
   int32_t dms=rdi32l(obj+p+8u);
   if(dms>=0&&dms<=10&&try_parse_chardef_body(d,df,ents,oc,objs,obj,obz,p+12u,go_pid,cname,free_a,bnc_a,dms,cb,out_extras,out_extra_cnt))continue;
  }
  try_parse_chardef_body(d,df,ents,oc,objs,obj,obz,p+8u,go_pid,cname,free_a,bnc_a,-1,cb,out_extras,out_extra_cnt);
 }
 /* Structural fallback scan: find [rcnt][PPtr<SMR/MR>*rcnt][ocnt][PPtr<CharacterOutfit>*ocnt] in any cid==114 >=80 bytes */
 if(!cb->valid){
  for(int32_t i=0;i<oc&&!cb->valid;i++){
   if(ents[i].cid!=114||ents[i].obz<80u)continue;
   const uint8_t* obj=d+df+ents[i].obs;uint32_t obz=ents[i].obz;
   int64_t go_pid=rdi64l(obj+4u);
   size_t body=28u;
   if(rd_unity_str(obj,obz,&body,NULL,0)!=0)continue;
   for(size_t pos=aln4(body);pos+24u<=obz;pos+=4u){
    uint32_t rcnt=rd32l(obj+pos);
    if(rcnt<1u||rcnt>CB_MAX_RENDS)continue;
    size_t rp=pos+4u;
    if(rp+(size_t)rcnt*12u+4u>obz)continue;
    int r_ok=1;
    for(uint32_t r=0;r<rcnt;r++){
     int32_t rfid=rdi32l(obj+rp+(size_t)r*12u);
     int64_t rpid=rdi64l(obj+rp+(size_t)r*12u+4u);
     if(rfid!=0){r_ok=0;break;}
     int ri=find_obj_idx(objs,oc,rpid);
     if(ri<0||(objs[ri].cid!=137&&objs[ri].cid!=23)){r_ok=0;break;}
    }
    if(!r_ok)continue;
    size_t op_off=rp+(size_t)rcnt*12u;
    uint32_t ocnt=rd32l(obj+op_off);
    if(ocnt<1u||ocnt>16u||op_off+4u+(size_t)ocnt*12u>obz)continue;
    int o_ok=1,valid_outfits=0;
    for(uint32_t o=0;o<ocnt;o++){
     int32_t ofid=rdi32l(obj+op_off+4u+(size_t)o*12u);
     int64_t opid=rdi64l(obj+op_off+4u+(size_t)o*12u+4u);
     if(opid!=0){
      if(ofid!=0){o_ok=0;break;}
      int oi=find_obj_idx(objs,oc,opid);
      if(oi<0||objs[oi].cid!=114){o_ok=0;break;}
      if(is_valid_outfit_obj(d,df,ents,oc,objs,opid))valid_outfits++;
     }
    }
    if(!o_ok||valid_outfits<1)continue;
    char cname[128]="";
    size_t sp=body;
    if(sp+4u<=pos){
     char tmp[128]="";
     if(rd_unity_str(obj,pos,&sp,tmp,sizeof(tmp))==0&&tmp[0]){
      int bad=0;for(size_t k=0;tmp[k];k++)if((unsigned char)tmp[k]<32){bad=1;break;}
      if(!bad)snprintf(cname,sizeof(cname),"%s",tmp);
     }
    }
    if(!cname[0]&&go_pid!=0){
     int gi=find_obj_idx(objs,oc,go_pid);
     if(gi>=0&&objs[gi].name[0])snprintf(cname,sizeof(cname),"%s",objs[gi].name);
    }
    if(!cname[0]&&sfi&&sfi->has_stream&&sfi->name[0])snprintf(cname,sizeof(cname),"%s",sfi->name);
    if(try_parse_chardef_body(d,df,ents,oc,objs,obj,obz,pos,go_pid,cname,-1,-1,-1,cb,out_extras,out_extra_cnt)){
     cbb_log("cd_scan_hit pid=%lld go=%lld sz=%u pos=%zu cname='%s' rends=%d outfits=%d",
             (long long)ents[i].pid,(long long)go_pid,obz,pos,cb->char_name,cb->renderer_count,cb->outfit_count);
     break;
    }
   }
  }
 }
 if(!cb->valid){
  int logged=0;
  for(int pass=0;pass<2&&logged==0;pass++){
   uint32_t min_sz=(pass==0)?100u:64u;
   for(int32_t i=0;i<oc&&logged<6;i++){
    if(ents[i].cid!=114||ents[i].obz<min_sz)continue;
    const uint8_t* obj=d+df+ents[i].obs;uint32_t obz=ents[i].obz;
    int64_t go_pid=rdi64l(obj+4u);
    size_t op=28u;char mn[64]="",s1[64]="";
    if(rd_unity_str(obj,obz,&op,mn,sizeof(mn))!=0)continue;
    size_t p=op;
    int s1ok=(rd_unity_str(obj,obz,&p,s1,sizeof(s1))==0);
    int32_t v0=0,v1=0,v2=0,v3=0;
    if(s1ok&&p+16u<=obz){v0=rdi32l(obj+p);v1=rdi32l(obj+p+4u);v2=rdi32l(obj+p+8u);v3=rdi32l(obj+p+12u);}
    cbb_log("cd_cand pid=%lld go=%lld sz=%u mn='%s' s1='%s'(%d) i=[%d,%d,%d,%d]",
            (long long)ents[i].pid,(long long)go_pid,obz,mn,s1,s1ok,v0,v1,v2,v3);
    logged++;
   }
  }
 }
 /* Resolve exact character prefab from CharacterDefinition root_go_pid (injecting into m_Container if needed) */
 if(cb->valid&&cb->root_go_pid!=0){
  int gi=find_obj_idx(objs,oc,cb->root_go_pid);
  if(gi>=0){
   if(objs[gi].container_key){
    snprintf(cb->root_prefab_key,sizeof(cb->root_prefab_key),"%s",objs[gi].container_key);
    sl_add(pf,objs[gi].container_key);
   }else if(*has_container){
    char gsn[96];sanitize_name(objs[gi].name[0]?objs[gi].name:"character",gsn,sizeof(gsn));
    for(char* c=gsn;*c;c++)*c=(char)tolower((unsigned char)*c);
    char key[256];snprintf(key,sizeof(key),"__brc_prefab/%s.prefab",gsn);
    ContainerExtra* ne=realloc(*out_extras,(size_t)(*out_extra_cnt+1)*sizeof(ContainerExtra));
    if(ne){
     *out_extras=ne;
     ne[*out_extra_cnt].pid=cb->root_go_pid;
     snprintf(ne[*out_extra_cnt].key,sizeof(ne[*out_extra_cnt].key),"%s",key);
     (*out_extra_cnt)++;
     snprintf(cb->root_prefab_key,sizeof(cb->root_prefab_key),"%s",key);
     sl_add(pf,key);
    }
   }
  }
 }

 if(sfi&&sfi->has_stream){
  if(!cb->char_name[0]&&sfi->name[0])snprintf(cb->char_name,sizeof(cb->char_name),"%s",sfi->name);
  if(!cb->guid[0]&&sfi->id[0])snprintf(cb->guid,sizeof(cb->guid),"%s",sfi->id);
  if(cb->default_ms<0&&sfi->default_movestyle>=0)cb->default_ms=sfi->default_movestyle;
  if(cb->bounce_anim<0&&sfi->idle_dance>=0)cb->bounce_anim=sfi->idle_dance;
  if(!cb->graf_title[0]&&sfi->graf_title[0])snprintf(cb->graf_title,sizeof(cb->graf_title),"%s",sfi->graf_title);
  if(!cb->graf_artist[0]&&sfi->graf_author[0])snprintf(cb->graf_artist,sizeof(cb->graf_artist),"%s",sfi->graf_author);
 }

 for(int32_t i=0;i<oc;i++)if(objs[i].container_key)free(objs[i].container_key);
 free(objs);
}

typedef struct{char* key;uint8_t info[20];}AbContEnt;
static int ab_cont_cmp(const void* a,const void* b){
 const AbContEnt* ea=(const AbContEnt*)a,*eb=(const AbContEnt*)b;
 return strcmp(ea->key,eb->key);
}
static int patch_assetbundle_container(const uint8_t* o,uint32_t osz,const ContainerExtra* ex,int n_ex,BB* nd,uint32_t* nbsz){
 if(n_ex<=0||osz<16u)return 0;
 size_t op=0;
 if(rd_unity_str(o,osz,&op,NULL,0)!=0||op+4u>osz)return 0;
 uint32_t plc=rd32l(o+op);op+=4u+(size_t)plc*12u;
 if(op+4u>osz)return 0;
 size_t cc_off=op;uint32_t cc=rd32l(o+op);op+=4u;
 size_t max_tot=(size_t)cc+(size_t)n_ex;
 if(max_tot>65535u)return 0;
 AbContEnt* arr=calloc(max_tot?max_tot:1u,sizeof(AbContEnt));
 if(!arr)return 0;
 size_t tot=0;int bad=0;
 for(uint32_t k=0;k<cc;k++){
  if(op+4u>osz){bad=1;break;}
  uint32_t kl=rd32l(o+op);op+=4u;
  if(kl>65535u||op+aln4(kl)+20u>osz){bad=1;break;}
  char* ks=malloc((size_t)kl+1u);
  if(!ks){bad=1;break;}
  if(kl)memcpy(ks,o+op,kl);
  ks[kl]='\0';
  op+=aln4(kl);
  arr[tot].key=ks;
  memcpy(arr[tot].info,o+op,20u);
  op+=20u;tot++;
 }
 if(bad){for(size_t i=0;i<tot;i++)free(arr[i].key);free(arr);return 0;}
 size_t ins_off=op;
 for(int i=0;i<n_ex;i++){
  int dup=0;
  for(size_t j=0;j<tot;j++){if(strcmp(arr[j].key,ex[i].key)==0){dup=1;break;}}
  if(dup)continue;
  arr[tot].key=strdup(ex[i].key);
  if(!arr[tot].key){for(size_t j=0;j<tot;j++)free(arr[j].key);free(arr);return 0;}
  memset(arr[tot].info,0,20u);
  wr32l(arr[tot].info+12u,(uint32_t)ex[i].pid);
  wr32l(arr[tot].info+16u,(uint32_t)((uint64_t)ex[i].pid>>32));
  tot++;
 }
 if(tot>1u)qsort(arr,tot,sizeof(AbContEnt),ab_cont_cmp);
 size_t bb0=nd->len;
 bb_add(nd,o,cc_off);
 bb32l(nd,(uint32_t)tot);
 for(size_t i=0;i<tot;i++){
  uint32_t kl=(uint32_t)strlen(arr[i].key);
  bb32l(nd,kl);
  bb_add(nd,arr[i].key,kl);
  size_t pad=aln4(kl)-kl;if(pad)bb_add(nd,NULL,pad);
  bb_add(nd,arr[i].info,20u);
  free(arr[i].key);
 }
 free(arr);
 if(ins_off<osz)bb_add(nd,o+ins_off,osz-ins_off);
 *nbsz=(uint32_t)(nd->len-bb0);
 return 1;
}

static int cab_patch_tex(const uint8_t* o,uint32_t osz,const uint8_t* ress,size_t rsz,StrList* tx,BB* nd,uint32_t* nbsz,int* dec_ok,int* dec_fail){
 size_t op=0;uint32_t nl=rd32l(o);op+=4u;char tn[256]="tex";
 if(nl>0&&nl<256u&&op+nl<=osz){memcpy(tn,o+op,nl);tn[nl]='\0';}
 op+=aln4(nl);if(op+68u>osz)return 0;
 op+=8u;size_t po=op;int32_t w=rdi32l(o+op),h=rdi32l(o+op+4u),fm=rdi32l(o+op+16u);
 op+=24u+4u+12u+24u+8u;if(op+4u>osz)return 0;
 uint32_t pbl=rd32l(o+op);size_t he=op;op+=4u+aln4(pbl);if(op+4u>osz)return 0;
 uint32_t il=rd32l(o+op);size_t id=op+4u;op+=4u+aln4(il);if(op+16u>osz)return 0;
 uint64_t so=rd64l(o+op);uint32_t ss=rd32l(o+op+8u),sp=rd32l(o+op+12u);op+=16u+aln4(sp);
 if((op!=osz&&aln4(op)!=osz)||w<=0||h<=0||w>8192||h>8192)return 0;
 const uint8_t* spx=(il>0&&id+il<=osz)?(o+id):((ss>0&&ress&&so+ss<=rsz)?(ress+so):NULL);
 size_t ssz=(il>0&&id+il<=osz)?il:ss,rsz2=(size_t)w*(size_t)h*4u;
 uint8_t* rgba=spx?malloc(rsz2):NULL;if(!rgba){if(dec_fail)(*dec_fail)++;return 0;}
 if(decode_tex_to_rgba32(spx,ssz,w,h,fm,rgba)!=0){free(rgba);if(dec_fail)(*dec_fail)++;return 0;}
 sl_add(tx,tn);if(dec_ok)(*dec_ok)++;
 size_t bb0=nd->len;bb_add(nd,o,he);uint8_t* ho=nd->d+bb0;
 wr32l(ho+po+8u,(uint32_t)rsz2);wr32l(ho+po+12u,0u);wr32l(ho+po+16u,4u);wr32l(ho+po+20u,1u);
 ho[po+27u]=0u;wr32l(ho+po+32u,1u);
 bb32l(nd,0u);bb32l(nd,(uint32_t)rsz2);bb_add(nd,rgba,rsz2);bb_add(nd,NULL,16u);
 *nbsz=(uint32_t)(nd->len-bb0);free(rgba);return 1;
}

static int process_cab(UfsNode* cab,UfsNode* ns,size_t ncnt,const StreamFooterInfo* sfi,
                       StrList* pf,StrList* ms,StrList* tx,CbDef* cb_out,
                       int* tex_ok,int* tex_fail){
 CabInfo ci;int32_t* cl=NULL;
 if(cab_inspect_info(cab->data,cab->size,&ci,&cl)!=0){
  cbb_log("cab_inspect fail: name=%s sz=%zu",cab->name?cab->name:"?",cab->size);
  return -1;
 }
 uint64_t df=ci.df;int32_t oc=ci.oc;size_t ot=ci.ot;
 uint8_t* d=cab->data;size_t sz=cab->size,rsz=0;const uint8_t* ress=find_ress(ns,ncnt,&rsz);
 CabEnt* ents=calloc((size_t)oc,sizeof(CabEnt));if(!ents){free(cl);return -1;}
 for(int32_t i=0;i<oc;i++){
  const uint8_t* ent=d+ot+(size_t)i*24u;
  ents[i].pid=rdi64l(ent);ents[i].obs=(uint64_t)rdi64l(ent+8u);
  ents[i].obz=rd32l(ent+16u);ents[i].cid=cl[rdi32l(ent+20u)];
  if(df+ents[i].obs+ents[i].obz>sz){free(ents);free(cl);return -1;}
 }
 ContainerExtra* extras=NULL;int n_extra=0,has_cont=0;
 CbDef* cb_cur=calloc(1,sizeof(CbDef));
 if(!cb_cur){free(ents);free(cl);return -1;}
 parse_crewboom_cab(d,(size_t)df,ents,oc,sfi,cb_cur,&extras,&n_extra,pf,ms,&has_cont);
 if(cb_cur->valid||(!cb_out->valid&&cb_cur->char_name[0]))*cb_out=*cb_cur;
 int cur_valid=cb_cur->valid,cur_outfits=cb_cur->outfit_count,cur_rends=cb_cur->renderer_count;
 char cur_name[128];snprintf(cur_name,sizeof(cur_name),"%s",cb_cur->char_name);
 free(cb_cur);
 uint8_t* new_ot=malloc((size_t)oc*24u);
 if(!new_ot){free(extras);free(ents);free(cl);return -1;}
 memcpy(new_ot,d+ot,(size_t)oc*24u);
 BB nd={0};
 int prev_tok=tex_ok?*tex_ok:0,prev_tfail=tex_fail?*tex_fail:0,ab_patched=0;
 for(int32_t i=0;i<oc;i++){
  uint8_t* ent=new_ot+(size_t)i*24u;
  const uint8_t* obj=d+(size_t)df+ents[i].obs;uint32_t obz=ents[i].obz;int32_t cid=ents[i].cid;
  while(nd.len&7u)bb8(&nd,0);
  uint64_t nbs=(uint64_t)nd.len;uint32_t nbz=obz;
  if(cid==28){if(!cab_patch_tex(obj,obz,ress,rsz,tx,&nd,&nbz,tex_ok,tex_fail))bb_add(&nd,obj,obz);}
  else if(cid==142&&n_extra>0){if(patch_assetbundle_container(obj,obz,extras,n_extra,&nd,&nbz))ab_patched=1;else bb_add(&nd,obj,obz);}
  else bb_add(&nd,obj,obz);
  wr32l(ent+8u,(uint32_t)nbs);wr32l(ent+12u,(uint32_t)(nbs>>32));wr32l(ent+16u,nbz);
 }
 uint8_t* fc=NULL;size_t fcs=0;
 int rrc=cab_rebuild_for_android(d,sz,&ci,new_ot,nd.d,nd.len,&fc,&fcs);
 free(new_ot);free(extras);free(ents);free(cl);free(nd.d);
 if(rrc!=0)return -1;
 cbb_log("cab=%s ver=%u uv=%s->%s tp=%u->%u tt=%u->1 tc=%d oc=%d cont=%d ab_patch=%d ex=%d cb=%d name='%s' rends=%d outfits=%d tex=%d/%d sz=%zu->%zu",
         cab->name?cab->name:"?",ci.ver,ci.sf_uv,BRC_UNITY_VERSION,ci.tp,BRC_TARGET_PLATFORM,ci.tt,
         ci.tc,ci.oc,has_cont,ab_patched,n_extra,cur_valid,cur_name,cur_rends,cur_outfits,
         (tex_ok?*tex_ok:0)-prev_tok,(tex_fail?*tex_fail:0)-prev_tfail,sz,fcs);
 free(d);cab->data=fc;cab->size=fcs;return 0;
}

static int is_garbage_tex_name(const char* s){
 if(!s)return 1;
 return strncasecmp(s,"thry",4)==0||strncasecmp(s,"T_icon",6)==0||strncasecmp(s,"sps_",4)==0
     ||strncasecmp(s,"snc",3)==0||strncasecmp(s,"ssn_",4)==0||strcasecmp(s,"spraycanTex")==0
     ||strcasecmp(s,"boostTex")==0||strcasecmp(s,"graffiti")==0;
}

int brc_convert_cbb_file(const char* in_path,const char* out_dir,char* err_buf,int err_cap){
 if(err_buf&&err_cap>0)err_buf[0]='\0';
 if(!in_path||!out_dir){if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"null");return -1;}
 mkdir(out_dir,0755);FILE* fp=fopen(in_path,"rb");
 if(!fp){if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"open: %s",strerror(errno));return -2;}
 fseek(fp,0,SEEK_END);long fsl=ftell(fp);fseek(fp,0,SEEK_SET);
 if(fsl<64||fsl>256L*1024L*1024L){fclose(fp);if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"size");return -3;}
 size_t fl=(size_t)fsl;uint8_t* fb=malloc(fl);
 if(!fb||fread(fb,1,fl,fp)!=fl){fclose(fp);free(fb);if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"read");return -4;}
 fclose(fp);
 StreamFooterInfo sfi;parse_stream_footer(fb,fl,&sfi);
 UfsNode* ns=NULL;size_t nc=0;char uv[64]={0};
 int rc=parse_unityfs(fb,fl,&ns,&nc,uv,sizeof(uv));free(fb);
 cbb_log("convert start: in=%s sz=%zu rc=%d uv=%s nodes=%zu sfi=%d",in_path,fl,rc,uv,nc,sfi.has_stream);
 if(rc!=0){if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"ufs=%d",rc);return -5;}
 StrList pf={0},ms={0},tx={0};
 CbDef* cb=calloc(1,sizeof(CbDef));
 if(!cb){
  for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
  if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"oom");
  return -3;
 }
 cb->freestyle_anim=-1;cb->bounce_anim=-1;cb->default_ms=-1;
 int tex_ok=0,tex_fail=0,cab_cnt=0,cab_err=0;
 for(size_t i=0;i<nc;i++){
  if(!ends_with_ci(ns[i].name,".resS")&&!ends_with_ci(ns[i].name,".resource")){
   cab_cnt++;
   if(process_cab(&ns[i],ns,nc,&sfi,&pf,&ms,&tx,cb,&tex_ok,&tex_fail)!=0)cab_err++;
  }
 }
 if(!cab_cnt||cab_err==cab_cnt){
  free(cb);
  for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
  sl_free(&pf);sl_free(&ms);sl_free(&tx);
  if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"cab=%d",cab_err);
  return -7;
 }
 const char* sl=strrchr(in_path,'/'),*bs=sl?sl+1:in_path;
 char sr[256],st[256];strncpy(sr,bs,sizeof(sr)-1);sr[sizeof(sr)-1]='\0';
 if(ends_with_ci(sr,".in"))sr[strlen(sr)-3]='\0';
 if(ends_with_ci(sr,".cbb"))sr[strlen(sr)-4]='\0';
 else{char* dt=strrchr(sr,'.');if(dt)*dt='\0';}
 sanitize_name(sr,st,sizeof(st));
 char obn[300],obp[1024];snprintf(obn,sizeof(obn),"%s.bundle",st);snprintf(obp,sizeof(obp),"%s/%s",out_dir,obn);
 rc=pack_unityfs(obp,uv,ns,nc);
 for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
 if(rc!=0){free(cb);if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"pack");sl_free(&pf);sl_free(&ms);sl_free(&tx);return -6;}

 const char* char_disp=cb->char_name[0]?cb->char_name:(sfi.has_stream&&sfi.name[0]?sfi.name:st);
 const char* guid_str=cb->guid[0]?cb->guid:(sfi.has_stream?sfi.id:"");
 int32_t dms=(cb->default_ms>=0)?cb->default_ms:sfi.default_movestyle;
 StrList ar={0};
 if(cb->valid&&cb->outfit_count>0){
  for(int r=0;r<cb->outfits[0].rend_count;r++)if(cb->outfits[0].rends[r].enabled)sl_add(&ar,cb->outfits[0].rends[r].renderer_name);
 }else if(cb->valid){
  for(int r=0;r<cb->renderer_count;r++)sl_add(&ar,cb->renderer_names[r]);
 }

 const char* ppf=cb->root_prefab_key[0]?cb->root_prefab_key:(pf.count?pf.items[0]:"");
 if(!cb->root_prefab_key[0]){
  for(size_t i=0;i<pf.count;i++)if(strstr(pf.items[i],"_character.prefab")||strstr(pf.items[i],"_Character.prefab")){ppf=pf.items[i];break;}
 }
 const char* pms=ar.count?ar.items[0]:(ms.count?ms.items[0]:"");
 if(!ar.count)for(size_t i=0;i<ms.count;i++)if(!strstr(ms.items[i],"skate")&&!strstr(ms.items[i],"phone")&&!strstr(ms.items[i],"spray")&&!strstr(ms.items[i],"boost")){pms=ms.items[i];break;}
 const char* ptx=tx.count?tx.items[0]:"";
 for(size_t i=0;i<tx.count;i++)if(!is_garbage_tex_name(tx.items[i])){ptx=tx.items[i];break;}

 char mfp[1024];snprintf(mfp,sizeof(mfp),"%s/skin_manifest.json",out_dir);
 FILE* mf=fopen(mfp,"w");
 if(mf){
  fprintf(mf,"{\n  \"manifestVer\": 3,\n  \"name\": ");json_esc(mf,st);
  fprintf(mf,",\n  \"characterName\": ");json_esc(mf,char_disp);
  fprintf(mf,",\n  \"id\": ");json_esc(mf,guid_str);
  fprintf(mf,",\n  \"freestyleAnim\": %d",cb->freestyle_anim);
  fprintf(mf,",\n  \"bounceAnim\": %d",cb->bounce_anim);
  fprintf(mf,",\n  \"defaultMovestyle\": %d",dms);
  fprintf(mf,",\n  \"canBlink\": %s",cb->can_blink?"true":"false");
  fprintf(mf,",\n  \"decodedTextures\": %d",tex_ok);
  fprintf(mf,",\n  \"unsupportedTextures\": %d",tex_fail);
  fprintf(mf,",\n  \"target\": \"Android\",\n  \"bundles\": [");json_esc(mf,obn);
  fprintf(mf,"],\n  \"prefabs\": [");for(size_t i=0;i<pf.count;i++){if(i)fputs(", ",mf);json_esc(mf,pf.items[i]);}
  fprintf(mf,"],\n  \"renderers\": [");for(int i=0;i<cb->renderer_count;i++){if(i)fputs(", ",mf);json_esc(mf,cb->renderer_names[i]);}
  fprintf(mf,"],\n  \"activeRenderers\": [");for(size_t i=0;i<ar.count;i++){if(i)fputs(", ",mf);json_esc(mf,ar.items[i]);}
  fprintf(mf,"],\n  \"outfits\": [");
  for(int o=0;o<cb->outfit_count;o++){
   const CbOutfit* co=&cb->outfits[o];
   if(o)fputs(", ",mf);
   fprintf(mf,"\n    {\"name\": ");json_esc(mf,co->name);
   fprintf(mf,", \"enabledRenderers\": [");
   int fe=1;for(int r=0;r<co->rend_count;r++)if(co->rends[r].enabled){if(!fe)fputs(", ",mf);fe=0;json_esc(mf,co->rends[r].renderer_name);}
   fprintf(mf,"], \"rendererMaterials\": [");
   for(int r=0;r<co->rend_count;r++){
    const CbOutfitRend* cr=&co->rends[r];
    if(r)fputs(", ",mf);
    fprintf(mf,"{\"renderer\": ");json_esc(mf,cr->renderer_name);
    fprintf(mf,", \"enabled\": %s, \"materials\": [",cr->enabled?"true":"false");
    for(int m=0;m<cr->mat_count;m++){
     if(m)fputs(", ",mf);
     fprintf(mf,"{\"asset\": ");json_esc(mf,cr->mats[m].asset_key);
     fprintf(mf,", \"useShader\": %s, \"cutout\": %s}",cr->mats[m].use_shader?"true":"false",cr->mats[m].cutout?"true":"false");
    }
    fputs("]}",mf);
   }
   fputs("]}",mf);
  }
  fprintf(mf,"\n  ],\n  \"meshes\": [");for(size_t i=0;i<ms.count;i++){if(i)fputs(", ",mf);json_esc(mf,ms.items[i]);}
  fprintf(mf,"],\n  \"textures\": [");for(size_t i=0;i<tx.count;i++){if(i)fputs(", ",mf);json_esc(mf,tx.items[i]);}
  fprintf(mf,"],\n  \"primaryPrefab\": ");json_esc(mf,ppf);
  fprintf(mf,",\n  \"primaryMesh\": ");json_esc(mf,pms);
  fprintf(mf,",\n  \"primaryTexture\": ");json_esc(mf,ptx);
  fprintf(mf,",\n  \"graffiti\": {\"asset\": ");json_esc(mf,cb->graf_mat_key);
  fprintf(mf,", \"texAsset\": ");json_esc(mf,cb->graf_tex_key);
  fprintf(mf,", \"title\": ");json_esc(mf,cb->graf_title);
  fprintf(mf,", \"artist\": ");json_esc(mf,cb->graf_artist);
  fputs("}",mf);
  {
   static const char* const vjk[CB_VOICE_SLOTS]={"die","dieFall","talk","boostTrick","combo","getHit","jump"};
   fputs(",\n  \"voices\": {",mf);
   for(int v=0;v<CB_VOICE_SLOTS;v++){
    if(v)fputs(", ",mf);
    fprintf(mf,"\"%s\": [",vjk[v]);
    for(int k=0;k<cb->voice_counts[v];k++){
     if(k)fputs(", ",mf);
     json_esc(mf,cb->voice_keys[v][k]);
    }
    fputs("]",mf);
   }
   fputs("}",mf);
  }
  fprintf(mf,"\n}\n");fclose(mf);
 }
 {int vtot=0;for(int v=0;v<CB_VOICE_SLOTS;v++)vtot+=cb->voice_counts[v];
  cbb_log("convert done: out=%s ppf='%s' outfits=%d rends=%d tex=%d/%d pf=%zu ms=%zu graf='%s'/'%s' voices=%d",obp,ppf,cb->outfit_count,cb->renderer_count,tex_ok,tex_fail,pf.count,ms.count,cb->graf_mat_key,cb->graf_tex_key,vtot);}
 free(cb);sl_free(&pf);sl_free(&ms);sl_free(&tx);sl_free(&ar);return 0;
}

int brc_repair_bundle_file(const char* bundle_path,char* info_buf,int info_cap){
 if(info_buf&&info_cap>0)info_buf[0]='\0';
 if(!bundle_path||!bundle_path[0]){
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"null");
  return -1;
 }
 FILE* fp=fopen(bundle_path,"rb");
 if(!fp){
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"open:%s",strerror(errno));
  return -2;
 }
 fseek(fp,0,SEEK_END);long fsl=ftell(fp);fseek(fp,0,SEEK_SET);
 if(fsl<64||fsl>256L*1024L*1024L){
  fclose(fp);
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"bad_sz:%ld",fsl);
  return -3;
 }
 size_t fl=(size_t)fsl;uint8_t* fb=malloc(fl);
 if(!fb||fread(fb,1,fl,fp)!=fl){
  fclose(fp);free(fb);
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"read_fail");
  return -4;
 }
 fclose(fp);
 UfsNode* ns=NULL;size_t nc=0;char uv[64]={0};
 uint32_t ufs_fmt=0u,ufs_flg=0u;int ufs_bad_bfl=0;
 int rc=parse_unityfs_ex(fb,fl,&ns,&nc,uv,sizeof(uv),&ufs_fmt,&ufs_flg,&ufs_bad_bfl);free(fb);
 if(rc!=0){
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"ufs=%d",rc);
  return -5;
 }
 int need_uv=(strcmp(uv,BRC_UNITY_VERSION)!=0);
 int need_ufs=(ufs_fmt<7u)||((ufs_flg&0x200u)==0u)||ufs_bad_bfl;
 int fixed_cabs=0,cab_cnt=0,cab_err=0;
 char first_desc[224]="";
 for(size_t i=0;i<nc;i++){
  if(ends_with_ci(ns[i].name,".resS")||ends_with_ci(ns[i].name,".resource"))continue;
  cab_cnt++;
  CabInfo ci;
  int need=cab_needs_android_rewrite(ns[i].data,ns[i].size,&ci);
  if(need<0){cab_err++;continue;}
  if(!first_desc[0]){
   snprintf(first_desc,sizeof(first_desc),"fmt=%u flg=0x%x bb=%d uv=%s sf_uv=%s tp=%u tt=%u tc=%d oc=%d",
            ufs_fmt,ufs_flg,ufs_bad_bfl,uv,ci.sf_uv,ci.tp,ci.tt,ci.tc,ci.oc);
  }
  if(need>0){
   uint8_t* fc=NULL;size_t fcs=0;
   size_t data_len=(ci.df<ns[i].size)?(ns[i].size-(size_t)ci.df):0u;
   if(cab_rebuild_for_android(ns[i].data,ns[i].size,&ci,ns[i].data+ci.ot,
                              ns[i].data+ci.df,data_len,&fc,&fcs)==0){
    free(ns[i].data);ns[i].data=fc;ns[i].size=fcs;
    fixed_cabs++;
    cbb_log("repair cab=%s: sf_uv=%s->%s tp=%u->%u tt=%u->1 sz=%zu",
            ns[i].name?ns[i].name:"?",ci.sf_uv,BRC_UNITY_VERSION,ci.tp,BRC_TARGET_PLATFORM,ci.tt,fcs);
   }else{
    cab_err++;
   }
  }
 }
 if(!need_uv&&!need_ufs&&fixed_cabs==0){
  for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"ok %s",first_desc);
  cbb_log("repair skip (already ok): %s (%s)",bundle_path,first_desc);
  return 0;
 }
 char tmp_path[1080];
 snprintf(tmp_path,sizeof(tmp_path),"%s.tmp",bundle_path);
 rc=pack_unityfs(tmp_path,BRC_UNITY_VERSION,ns,nc);
 for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
 if(rc!=0){
  remove(tmp_path);
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"repack=%d",rc);
  return -6;
 }
 if(rename(tmp_path,bundle_path)!=0){
  remove(tmp_path);
  if(info_buf&&info_cap>0)snprintf(info_buf,(size_t)info_cap,"rename:%s",strerror(errno));
  return -7;
 }
 if(info_buf&&info_cap>0){
  snprintf(info_buf,(size_t)info_cap,"fixed=%d/%d uv=%d ufs=%d (%s)",fixed_cabs,cab_cnt,need_uv,need_ufs,first_desc);
 }
 cbb_log("repair done: %s fixed=%d/%d need_uv=%d need_ufs=%d err=%d (%s)",
         bundle_path,fixed_cabs,cab_cnt,need_uv,need_ufs,cab_err,first_desc);
 return 1;
}
