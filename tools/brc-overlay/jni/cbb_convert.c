#include "cbb_convert.h"
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
static inline uint16_t rd16b(const uint8_t* p){return (uint16_t)((p[0]<<8)|p[1]);}
static inline uint32_t rd32b(const uint8_t* p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static inline uint64_t rd64b(const uint8_t* p){return ((uint64_t)rd32b(p)<<32)|rd32b(p+4);}
static inline uint16_t rd16l(const uint8_t* p){return (uint16_t)(p[0]|(p[1]<<8));}
static inline uint32_t rd32l(const uint8_t* p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static inline int32_t rdi32l(const uint8_t* p){return (int32_t)rd32l(p);}
static inline uint64_t rd64l(const uint8_t* p){return (uint64_t)rd32l(p)|((uint64_t)rd32l(p+4)<<32);}
static inline int64_t rdi64l(const uint8_t* p){return (int64_t)rd64l(p);}
static inline void wr16b(uint8_t* p,uint16_t v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static inline void wr32b(uint8_t* p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static inline void wr64b(uint8_t* p,uint64_t v){wr32b(p,(uint32_t)(v>>32));wr32b(p+4,(uint32_t)v);}
static inline void wr16l(uint8_t* p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static inline void wr32l(uint8_t* p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static inline size_t aln4(size_t v){return (v+3u)&~(size_t)3u;}
static inline size_t aln16(size_t v){return (v+15u)&~(size_t)15u;}
typedef struct{uint8_t* d;size_t len,cap;}BB;
static int bb_add(BB* b,const void* s,size_t n){
 if(!n)return 0;
 if(b->len+n>b->cap){size_t c=b->cap?b->cap*2:4096;while(c<b->len+n)c*=2;uint8_t* p=realloc(b->d,c);if(!p)return -1;b->d=p;b->cap=c;}
 if(s)memcpy(b->d+b->len,s,n);else memset(b->d+b->len,0,n);
 b->len+=n;return 0;
}
static inline int bb8(BB* b,uint8_t v){return bb_add(b,&v,1);}
static inline int bb16b(BB* b,uint16_t v){uint8_t t[2];wr16b(t,v);return bb_add(b,t,2);}
static inline int bb32b(BB* b,uint32_t v){uint8_t t[4];wr32b(t,v);return bb_add(b,t,4);}
static inline int bb64b(BB* b,uint64_t v){uint8_t t[8];wr64b(t,v);return bb_add(b,t,8);}
static inline int bb32l(BB* b,uint32_t v){uint8_t t[4];wr32l(t,v);return bb_add(b,t,4);}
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
 for(int i=0;i<128;i++)c->pd[i]=1024u;for(int i=0;i<16;i++)c->pa[i]=1024u;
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
 uint8_t a[8];a[0]=blk[0];a[1]=blk[1];
 if(a[0]>a[1])for(int i=1;i<=6;i++)a[i+1]=(uint8_t)(((7-i)*a[0]+i*a[1]+3)/7);
 else{for(int i=1;i<=4;i++)a[i+1]=(uint8_t)(((5-i)*a[0]+i*a[1]+2)/5);a[6]=0u;a[7]=255u;}
 dec_dxt1_blk(blk+8,out,1);uint64_t al=0;for(int i=0;i<6;i++)al|=((uint64_t)blk[2+i])<<(8*i);
 for(int i=0;i<16;i++)out[i*4+3]=a[(uint32_t)((al>>(i*3))&7u)];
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
 if(ns<=1)return 0;int x=t&3,y=t>>2;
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
static int decode_tex_to_rgba32(const uint8_t* src,size_t sl,int w,int h,int fmt,uint8_t* dst){
 if(w<=0||h<=0||!src||!dst)return -1;size_t npx=(size_t)w*(size_t)h;
 if(fmt==4){if(sl<npx*4u)return -1;memcpy(dst,src,npx*4u);return 0;}
 if(fmt==3){if(sl<npx*3u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*3];dst[i*4+1]=src[i*3+1];dst[i*4+2]=src[i*3+2];dst[i*4+3]=255u;}return 0;}
 if(fmt==5){if(sl<npx*4u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*4+1];dst[i*4+1]=src[i*4+2];dst[i*4+2]=src[i*4+3];dst[i*4+3]=src[i*4];}return 0;}
 if(fmt==14){if(sl<npx*4u)return -1;for(size_t i=0;i<npx;i++){dst[i*4]=src[i*4+2];dst[i*4+1]=src[i*4+1];dst[i*4+2]=src[i*4];dst[i*4+3]=src[i*4+3];}return 0;}
 if(fmt==1||fmt==63){
  if(sl<npx)return -1;
  for(size_t i=0;i<npx;i++){uint8_t v=src[i];if(fmt==1){dst[i*4]=255;dst[i*4+1]=255;dst[i*4+2]=255;dst[i*4+3]=v;}else{dst[i*4]=v;dst[i*4+1]=v;dst[i*4+2]=v;dst[i*4+3]=255;}}
  return 0;
 }
 if(fmt==10||fmt==12||fmt==25){
  int bw=(w+3)/4,bh=(h+3)/4;size_t bsz=(fmt==10)?8u:16u;
  if(sl<(size_t)bw*(size_t)bh*bsz)return -1;
  for(int by=0;by<bh;by++)for(int bx=0;bx<bw;bx++){
   uint8_t px[64];const uint8_t* blk=src+((size_t)by*(size_t)bw+(size_t)bx)*bsz;
   if(fmt==10)dec_dxt1_blk(blk,px,0);else if(fmt==12)dec_dxt5_blk(blk,px);else dec_bc7_blk(blk,px);
   for(int py=0;py<4;py++){int y=by*4+py;if(y>=h)continue;for(int px_i=0;px_i<4;px_i++){int x=bx*4+px_i;if(x>=w)continue;memcpy(dst+((size_t)y*(size_t)w+(size_t)x)*4u,px+(py*4+px_i)*4,4);}}
  }
  return 0;
 }
 return -1;
}
static void sanitize_name(const char* in,char* out,size_t cap){
 size_t j=0;for(size_t i=0;in&&in[i]&&j+1<cap;i++){unsigned char c=(unsigned char)in[i];out[j++]=(isalnum(c)||c=='.'||c=='_'||c=='-')?(char)c:'_';}
 while(j>0&&out[j-1]=='_')j--;if(j==0&&cap>5){memcpy(out,"skin",5);return;}out[j]='\0';
}
static int ends_with_ci(const char* s,const char* suf){size_t ls=strlen(s),lf=strlen(suf);return ls>=lf&&strcasecmp(s+ls-lf,suf)==0;}
static void json_esc(FILE* fp,const char* s){
 fputc('"',fp);for(const unsigned char* p=(const unsigned char*)s;p&&*p;p++){if(*p=='"'||*p=='\\'){fputc('\\',fp);fputc(*p,fp);}else if(*p<0x20)fprintf(fp,"\\u%04x",*p);else fputc(*p,fp);}fputc('"',fp);
}
typedef struct{char* name;uint8_t* data;size_t size;uint32_t flags;}UfsNode;
static int parse_unityfs(const uint8_t* f,size_t fl,UfsNode** out_n,size_t* out_cnt,char* uv,size_t uvc){
 if(fl<64||memcmp(f,"UnityFS\0",8)!=0)return -1;
 uint32_t fmt=rd32b(f+8);size_t p=12;while(p<fl&&f[p])p++;p++;
 size_t us=p;while(p<fl&&f[p])p++;if(p>=fl)return -1;
 size_t ul=p-us;if(ul>=uvc)ul=uvc-1u;memcpy(uv,f+us,ul);uv[ul]='\0';p++;
 if(p+20u>fl)return -1;
 uint32_t csz=rd32b(f+p+8),dsz=rd32b(f+p+12),flg=rd32b(f+p+16);p+=20u;
 size_t bp0=(flg&0x80u)?(fl-csz):(fmt>=7u?aln16(p):p);
 if(bp0+csz>fl||!dsz||dsz>64u*1024u*1024u)return -2;
 uint8_t* bi=malloc(dsz);if(!bi)return -3;
 uint32_t bc0=flg&0x3Fu;
 if(bc0==0){if(csz<dsz){free(bi);return -4;}memcpy(bi,f+bp0,dsz);}
 else if(bc0==2u||bc0==3u){if(lz4_dec(f+bp0,csz,bi,dsz)!=0){free(bi);return -4;}}
 else{free(bi);return -4;}
 size_t dp0=(flg&0x80u)?(fmt>=7u?aln16(p):p):((flg&0x200u)?aln16(bp0+csz):(bp0+csz));
 if(dsz<24u){free(bi);return -5;}
 size_t bp=16u;uint32_t bcnt=rd32b(bi+bp);bp+=4u;
 if(bcnt>65535u||bp+(size_t)bcnt*10u+4u>dsz){free(bi);return -5;}
 size_t traw=0;for(uint32_t i=0;i<bcnt;i++)traw+=rd32b(bi+bp+(size_t)i*10u);
 if(!traw||traw>512u*1024u*1024u){free(bi);return -5;}
 uint8_t* raw=malloc(traw);if(!raw){free(bi);return -3;}
 size_t rp=0,sp=dp0;
 for(uint32_t i=0;i<bcnt;i++){
  uint32_t usz=rd32b(bi+bp),cb=rd32b(bi+bp+4u);uint16_t bfl=rd16b(bi+bp+8u);bp+=10u;
  if(sp+cb>fl||rp+usz>traw){free(raw);free(bi);return -6;}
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
  if(bp+20u>dsz){free(ns);free(raw);free(bi);return -5;}
  uint64_t no=rd64b(bi+bp),nz=rd64b(bi+bp+8u);uint32_t nf=rd32b(bi+bp+16u);bp+=20u;size_t s0=bp;
  while(bp<dsz&&bi[bp])bp++;
  if(bp>=dsz||no+nz>traw){free(ns);free(raw);free(bi);return -5;}
  ns[i].name=strdup((const char*)(bi+s0));ns[i].size=(size_t)nz;ns[i].flags=nf;
  ns[i].data=malloc((size_t)nz+1u);if(ns[i].data)memcpy(ns[i].data,raw+no,(size_t)nz);bp++;
 }
 free(raw);free(bi);*out_n=ns;*out_cnt=ncnt;return 0;
}
static int pack_unityfs(const char* opath,const char* uv,UfsNode* ns,size_t ncnt){
 size_t traw=0;for(size_t i=0;i<ncnt;i++)traw+=ns[i].size;
 uint8_t* raw=malloc(traw?traw:1u);if(!raw)return -1;
 size_t rp=0;for(size_t i=0;i<ncnt;i++){if(ns[i].size)memcpy(raw+rp,ns[i].data,ns[i].size);rp+=ns[i].size;}
 const size_t CH=131072u;size_t nb=(traw+CH-1u)/CH;if(!nb)nb=1u;
 BB bi={0},blk={0};bb_add(&bi,NULL,16u);bb32b(&bi,(uint32_t)nb);
 uint8_t* ct=malloc(CH+256u);if(!ct){free(raw);return -1;}
 for(size_t b=0;b<nb;b++){
  size_t off=b*CH,uz=(off+CH<=traw)?CH:(traw-off),cz=lz4_enc(raw+off,uz,ct,CH+256u);uint16_t fl=0x43u;
  if(!cz||cz>=uz){cz=uz;fl=0x40u;bb_add(&blk,raw+off,uz);}else bb_add(&blk,ct,cz);
  bb32b(&bi,(uint32_t)uz);bb32b(&bi,(uint32_t)cz);bb16b(&bi,fl);
 }
 free(ct);free(raw);bb32b(&bi,(uint32_t)ncnt);uint64_t no=0;
 for(size_t i=0;i<ncnt;i++){bb64b(&bi,no);bb64b(&bi,(uint64_t)ns[i].size);bb32b(&bi,ns[i].flags);bb_add(&bi,ns[i].name,strlen(ns[i].name)+1u);no+=(uint64_t)ns[i].size;}
 size_t bc=bi.len+256u;uint8_t* bco=malloc(bc);size_t bcz=bco?lz4_enc(bi.d,bi.len,bco,bc):0;
 uint32_t fl=0x43u;const uint8_t* bo=bco;if(!bcz||bcz>=bi.len){bo=bi.d;bcz=bi.len;fl=0x40u;}
 BB hd={0};bb_add(&hd,"UnityFS\0",8);bb32b(&hd,6u);bb_add(&hd,"5.x.x\0",6);
 const char* v=uv[0]?uv:"2021.3.27f1";bb_add(&hd,v,strlen(v)+1u);size_t hm=hd.len;
 bb64b(&hd,0);bb32b(&hd,(uint32_t)bcz);bb32b(&hd,(uint32_t)bi.len);bb32b(&hd,fl);
 wr64b(hd.d+hm,(uint64_t)hd.len+(uint64_t)bcz+(uint64_t)blk.len);
 FILE* fp=fopen(opath,"wb");if(!fp){free(hd.d);free(bi.d);free(bco);free(blk.d);return -1;}
 fwrite(hd.d,1,hd.len,fp);fwrite(bo,1,bcz,fp);fwrite(blk.d,1,blk.len,fp);fclose(fp);
 free(hd.d);free(bi.d);free(bco);free(blk.d);return 0;
}
typedef struct{char** items;size_t count;}StrList;
static void sl_add(StrList* l,const char* s){
 if(!s||!s[0])return;for(size_t i=0;i<l->count;i++)if(!strcmp(l->items[i],s))return;
 char** np=realloc(l->items,(l->count+1u)*sizeof(char*));if(np){l->items=np;l->items[l->count++]=strdup(s);}
}
static void sl_free(StrList* l){for(size_t i=0;i<l->count;i++)free(l->items[i]);free(l->items);l->items=NULL;l->count=0;}
static const uint8_t* find_ress(UfsNode* ns,size_t n,size_t* sz){
 for(size_t i=0;i<n;i++)if(ends_with_ci(ns[i].name,".resS")){*sz=ns[i].size;return ns[i].data;}
 *sz=0;return NULL;
}
static int cab_meta(uint8_t* d,size_t sz,uint64_t* doff,int32_t** tcls,int32_t* ocnt,size_t* otoff){
 if(sz<64u||rd32b(d+8)<22u||d[16]!=0)return -1;
 uint64_t df=rd64b(d+32);if(df>=sz)return -1;
 size_t p=48u;while(p<df&&d[p])p++;p++;if(p+5u>df)return -1;
 wr32l(d+p,13u);p+=4u;uint8_t tt=d[p++];if(p+4u>df)return -1;
 int32_t tc=rdi32l(d+p);p+=4u;if(tc<=0||tc>10000)return -1;
 int32_t* cl=calloc((size_t)tc,4);if(!cl)return -1;
 for(int32_t i=0;i<tc;i++){
  if(p+7u>df){free(cl);return -1;}
  int32_t cid=rdi32l(d+p);p+=5u;int16_t si=(int16_t)rd16l(d+p);p+=2u;cl[i]=cid;
  if(si>=0||cid==114)p+=16u;p+=16u;
  if(tt){if(p+8u>df){free(cl);return -1;}p+=8u+(size_t)rd32l(d+p)*32u+(size_t)rd32l(d+p+4u);if(p+4u>df){free(cl);return -1;}p+=4u+(size_t)rd32l(d+p)*4u;}
  if(p>df){free(cl);return -1;}
 }
 if(p+4u>df){free(cl);return -1;}
 int32_t oc=rdi32l(d+p);p+=4u;if(oc<=0||oc>500000){free(cl);return -1;}
 size_t cd[2]={p,aln4(p)},ot=(size_t)-1;
 for(int c=0;c<2;c++){
  size_t q=cd[c];if(q+(size_t)oc*24u>df)continue;
  int ok=1,ck=oc<8?oc:8;
  for(int k=0;k<ck;k++){
   int64_t bs=rdi64l(d+q+(size_t)k*24u+8u);uint32_t bz=rd32l(d+q+(size_t)k*24u+16u);int32_t ti=rdi32l(d+q+(size_t)k*24u+20u);
   if(bs<0||!bz||ti<0||ti>=tc||df+(uint64_t)bs+bz>sz){ok=0;break;}
  }
  if(ok){ot=q;break;}
 }
 if(ot==(size_t)-1){free(cl);return -1;}
 *doff=df;*tcls=cl;*ocnt=oc;*otoff=ot;return 0;
}
typedef struct{int64_t pid;int64_t go_pid;char name[128];}CabObjInfo;
static void parse_chardef_and_smrs(const uint8_t* d,size_t df,int32_t* cl,int32_t oc,size_t ot,
                                   char* char_name,size_t cn_cap,int32_t* def_ms,StrList* active_rends){
 if(!d||!cl||oc<=0)return;
 CabObjInfo* gos=calloc((size_t)oc,sizeof(CabObjInfo));
 CabObjInfo* smrs=calloc((size_t)oc,sizeof(CabObjInfo));
 int ngo=0,nsmr=0;
 for(int32_t i=0;i<oc;i++){
  const uint8_t* ent=d+ot+(size_t)i*24u;
  int64_t pid=rdi64l(ent);uint64_t obs=(uint64_t)rdi64l(ent+8u);uint32_t obz=rd32l(ent+16u);
  int32_t cid=cl[rdi32l(ent+20u)];const uint8_t* obj=d+(size_t)df+(size_t)obs;
  if(cid==1&&obz>=20u){
   uint32_t cc=rd32l(obj);size_t np=4u+(size_t)cc*12u+4u;
   if(np+4u<=obz){
    uint32_t nl=rd32l(obj+np);
    if(nl>0&&nl<sizeof(gos[0].name)&&np+4u+nl<=obz){
     gos[ngo].pid=pid;gos[ngo].go_pid=pid;
     memcpy(gos[ngo].name,obj+np+4u,nl);gos[ngo].name[nl]='\0';ngo++;
    }
   }
  }else if((cid==137||cid==23)&&obz>=16u){
   smrs[nsmr].pid=pid;smrs[nsmr].go_pid=rdi64l(obj+4u);nsmr++;
  }
 }
 for(int32_t i=0;i<oc;i++){
  const uint8_t* ent=d+ot+(size_t)i*24u;
  uint64_t obs=(uint64_t)rdi64l(ent+8u);uint32_t obz=rd32l(ent+16u);
  int32_t cid=cl[rdi32l(ent+20u)];const uint8_t* obj=d+(size_t)df+(size_t)obs;
  if(cid!=114||obz<96u)continue;
  /* CharacterDefinition layout: 28b MonoBehaviour header + m_Name(0) + string Id(32) + string CharacterName + int32[3] + vector<PPtr Renderers> */
  size_t op=28u;
  if(op+4u>obz)continue;
  uint32_t mn=rd32l(obj+op);op+=4u;if(op+aln4(mn)+4u>obz)continue;
  op+=aln4(mn);
  uint32_t l1=rd32l(obj+op);op+=4u;if(l1>=cn_cap||op+aln4(l1)+4u>obz)continue;
  char s1[128];memcpy(s1,obj+op,l1);s1[l1]='\0';op+=aln4(l1);
  uint32_t l2=rd32l(obj+op);op+=4u;if(!l2||l2>=cn_cap||op+aln4(l2)+16u>obz)continue;
  char s2[128];memcpy(s2,obj+op,l2);s2[l2]='\0';op+=aln4(l2);
  /* Validate printable ASCII name */
  int ok=1;for(uint32_t k=0;k<l2;k++)if((unsigned char)s2[k]<32||(unsigned char)s2[k]>126){ok=0;break;}
  if(!ok)continue;
  uint32_t l3=rd32l(obj+op);op+=4u;if(l3>=cn_cap||op+aln4(l3)+16u>obz)continue;
  op+=aln4(l3);
  int32_t dms=rdi32l(obj+op+8u);op+=12u;
  uint32_t rcnt=rd32l(obj+op);op+=4u;
  if(rcnt==0||rcnt>64u||op+(size_t)rcnt*12u>obz)continue;
  snprintf(char_name,cn_cap,"%s",s2);
  if(dms>=0&&dms<=4)*def_ms=dms;
  for(uint32_t r=0;r<rcnt;r++){
   int64_t rpid=rdi64l(obj+op+(size_t)r*12u+4u);
   int64_t gpid=rpid;
   for(int s=0;s<nsmr;s++)if(smrs[s].pid==rpid){gpid=smrs[s].go_pid;break;}
   for(int g=0;g<ngo;g++)if(gos[g].pid==gpid){sl_add(active_rends,gos[g].name);break;}
  }
  if(active_rends->count>0)break;
 }
 free(gos);free(smrs);
}
static void cab_scan_meta(const uint8_t* o,uint32_t osz,int32_t cid,StrList* pf,StrList* ms){
 if(cid==142&&osz>16u){
  size_t op=0;uint32_t nl=rd32l(o);op+=4u;if(op+nl>osz)return;op+=aln4(nl);
  if(op+4u>osz)return;op+=4u+(size_t)rd32l(o+op)*12u;if(op+4u>osz)return;
  uint32_t cc=rd32l(o+op);op+=4u;
  for(uint32_t k=0;k<cc&&op+4u<=osz;k++){
   uint32_t pl=rd32l(o+op);op+=4u;
   if(pl>0&&pl<512u&&op+pl<=osz){char b[512];memcpy(b,o+op,pl);b[pl]='\0';if(ends_with_ci(b,".prefab"))sl_add(pf,b);}
   op+=aln4(pl)+20u;
  }
 }else if(cid==43&&osz>4u){
  uint32_t nl=rd32l(o);if(nl>0&&nl<256u&&4u+nl<=osz){char b[256];memcpy(b,o+4u,nl);b[nl]='\0';sl_add(ms,b);}
 }
}
static int cab_patch_tex(const uint8_t* o,uint32_t osz,const uint8_t* ress,size_t rsz,StrList* tx,BB* nd,uint32_t* nbsz){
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
 uint8_t* rgba=spx?malloc(rsz2):NULL;if(!rgba)return 0;
 if(decode_tex_to_rgba32(spx,ssz,w,h,fm,rgba)!=0){free(rgba);return 0;}
 sl_add(tx,tn);
 size_t bb0=nd->len;bb_add(nd,o,he);uint8_t* ho=nd->d+bb0;
 wr32l(ho+po+8u,(uint32_t)rsz2);wr32l(ho+po+12u,0u);wr32l(ho+po+16u,4u);wr32l(ho+po+20u,1u);
 ho[po+27u]=0u;wr32l(ho+po+32u,1u);
 bb32l(nd,0u);bb32l(nd,(uint32_t)rsz2);bb_add(nd,rgba,rsz2);bb_add(nd,NULL,16u);
 *nbsz=(uint32_t)(nd->len-bb0);free(rgba);return 1;
}
static int process_cab(UfsNode* cab,UfsNode* ns,size_t ncnt,StrList* pf,StrList* ms,StrList* tx,
                       char* char_name,size_t cn_cap,int32_t* def_ms,StrList* active_rends){
 uint64_t df=0;int32_t* cl=NULL,oc=0;size_t ot=0;
 if(cab_meta(cab->data,cab->size,&df,&cl,&oc,&ot)!=0)return -1;
 uint8_t* d=cab->data;size_t sz=cab->size,rsz=0;const uint8_t* ress=find_ress(ns,ncnt,&rsz);
 parse_chardef_and_smrs(d,(size_t)df,cl,oc,ot,char_name,cn_cap,def_ms,active_rends);
 BB nd={0};
 for(int32_t i=0;i<oc;i++){
  uint8_t* ent=d+ot+(size_t)i*24u;uint64_t obs=(uint64_t)rdi64l(ent+8u);uint32_t obz=rd32l(ent+16u);
  int32_t cid=cl[rdi32l(ent+20u)];const uint8_t* obj=d+(size_t)df+(size_t)obs;
  if((size_t)df+(size_t)obs+obz>sz){free(nd.d);free(cl);return -1;}
  while(nd.len&7u)bb8(&nd,0);uint64_t nbs=(uint64_t)nd.len;uint32_t nbz=obz;
  if(cid==142||cid==43){cab_scan_meta(obj,obz,cid,pf,ms);bb_add(&nd,obj,obz);}
  else if(cid==28){if(!cab_patch_tex(obj,obz,ress,rsz,tx,&nd,&nbz))bb_add(&nd,obj,obz);}
  else bb_add(&nd,obj,obz);
  wr32l(ent+8u,(uint32_t)nbs);wr32l(ent+12u,(uint32_t)(nbs>>32));wr32l(ent+16u,nbz);
 }
 size_t fcs=(size_t)df+nd.len;uint8_t* fc=malloc(fcs);if(!fc){free(nd.d);free(cl);return -1;}
 memcpy(fc,d,(size_t)df);if(nd.len)memcpy(fc+df,nd.d,nd.len);wr64b(fc+24u,(uint64_t)fcs);
 free(d);cab->data=fc;cab->size=fcs;free(nd.d);free(cl);return 0;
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
 fclose(fp);UfsNode* ns=NULL;size_t nc=0;char uv[64]={0};
 int rc=parse_unityfs(fb,fl,&ns,&nc,uv,sizeof(uv));free(fb);
 if(rc!=0){if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"ufs=%d",rc);return -5;}
 StrList pf={0},ms={0},tx={0},ar={0};
 char cname[128]={0};int32_t dms=-1;
 for(size_t i=0;i<nc;i++)if(!ends_with_ci(ns[i].name,".resS")&&!ends_with_ci(ns[i].name,".resource"))
  process_cab(&ns[i],ns,nc,&pf,&ms,&tx,cname,sizeof(cname),&dms,&ar);
 const char* sl=strrchr(in_path,'/'),*bs=sl?sl+1:in_path;
 char sr[256],st[256];strncpy(sr,bs,sizeof(sr)-1);sr[sizeof(sr)-1]='\0';
 if(ends_with_ci(sr,".in"))sr[strlen(sr)-3]='\0';
 if(ends_with_ci(sr,".cbb"))sr[strlen(sr)-4]='\0';
 else{char* dt=strrchr(sr,'.');if(dt)*dt='\0';}
 sanitize_name(sr,st,sizeof(st));
 char obn[300],obp[1024];snprintf(obn,sizeof(obn),"%s.bundle",st);snprintf(obp,sizeof(obp),"%s/%s",out_dir,obn);
 rc=pack_unityfs(obp,uv,ns,nc);
 for(size_t i=0;i<nc;i++){free(ns[i].name);free(ns[i].data);}free(ns);
 if(rc!=0){if(err_buf&&err_cap>0)snprintf(err_buf,(size_t)err_cap,"pack");sl_free(&pf);sl_free(&ms);sl_free(&tx);sl_free(&ar);return -6;}
 const char* ppf=pf.count?pf.items[0]:"";
 for(size_t i=0;i<pf.count;i++)if(strstr(pf.items[i],"_character.prefab")||strstr(pf.items[i],"_Character.prefab")){ppf=pf.items[i];break;}
 const char* pms=ar.count?ar.items[0]:(ms.count?ms.items[0]:"");
 if(!ar.count)for(size_t i=0;i<ms.count;i++)if(!strstr(ms.items[i],"skate")&&!strstr(ms.items[i],"phone")&&!strstr(ms.items[i],"spray")&&!strstr(ms.items[i],"boost")){pms=ms.items[i];break;}
 const char* ptx=tx.count?tx.items[0]:"";
 for(size_t i=0;i<tx.count;i++)if(!is_garbage_tex_name(tx.items[i])){ptx=tx.items[i];break;}
 char mfp[1024];snprintf(mfp,sizeof(mfp),"%s/skin_manifest.json",out_dir);
 FILE* mf=fopen(mfp,"w");
 if(mf){
  fprintf(mf,"{\n  \"name\": ");json_esc(mf,st);
  fprintf(mf,",\n  \"characterName\": ");json_esc(mf,cname[0]?cname:st);
  fprintf(mf,",\n  \"defaultMovestyle\": %d",dms);
  fprintf(mf,",\n  \"target\": \"Android\",\n  \"bundles\": [");json_esc(mf,obn);
  fprintf(mf,"],\n  \"prefabs\": [");for(size_t i=0;i<pf.count;i++){if(i)fputs(", ",mf);json_esc(mf,pf.items[i]);}
  fprintf(mf,"],\n  \"activeRenderers\": [");for(size_t i=0;i<ar.count;i++){if(i)fputs(", ",mf);json_esc(mf,ar.items[i]);}
  fprintf(mf,"],\n  \"meshes\": [");for(size_t i=0;i<ms.count;i++){if(i)fputs(", ",mf);json_esc(mf,ms.items[i]);}
  fprintf(mf,"],\n  \"textures\": [");for(size_t i=0;i<tx.count;i++){if(i)fputs(", ",mf);json_esc(mf,tx.items[i]);}
  fprintf(mf,"],\n  \"primaryPrefab\": ");json_esc(mf,ppf);
  fprintf(mf,",\n  \"primaryMesh\": ");json_esc(mf,pms);
  fprintf(mf,",\n  \"primaryTexture\": ");json_esc(mf,ptx);
  fprintf(mf,"\n}\n");fclose(mf);
 }
 sl_free(&pf);sl_free(&ms);sl_free(&tx);sl_free(&ar);return 0;
}
