/* FRF_PSRGB_V0112_MODE_ENGINE - included by sal_video.c after its globals. */
#include "psrgb_features.h"
#include <stdio.h>
#include <string.h>
#include <graphics/gfxbase.h>
#if PSRGB_HAVE_CGX
#include <exec/libraries.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>
#endif

enum {
    PSRGB_M_RGB32=0, PSRGB_M_EHB64, PSRGB_M_AGA64, PSRGB_M_AGA128,
    PSRGB_M_AGA256, PSRGB_M_HAM6, PSRGB_M_HAM8, PSRGB_M_RTG16, PSRGB_M_RTG24
};
static int psrgb_mode_kind=PSRGB_M_RGB32;
static UBYTE psrgb_output_depth=5;
static const char *psrgb_output_mode_name="rgb32";
static UBYTE pal_rgb[256][3];
static unsigned int pal_count=32;
static UBYTE *rtg_rgb24;
#if PSRGB_HAVE_CGX
struct Library *CyberGfxBase=NULL;
#endif

#ifdef PSRGB_USE_MAME_C2P
extern void psrgb_c2p6(unsigned int,unsigned int,unsigned int,unsigned int,
                       unsigned int,const UBYTE*,struct BitMap*);
#endif

static unsigned long werr(unsigned int r,unsigned int g,unsigned int b,
                          unsigned int rr,unsigned int gg,unsigned int bb)
{
    long dr=(long)r-(long)rr,dg=(long)g-(long)gg,db=(long)b-(long)bb;
    return (unsigned long)(3*dr*dr+6*dg*dg+2*db*db);
}
static UBYTE lev(unsigned int i,unsigned int n)
{ return n<=1?0:(UBYTE)((i*255U+(n-1U)/2U)/(n-1U)); }
static void palette_cube(unsigned int nr,unsigned int ng,unsigned int nb)
{
    unsigned int r,g,b,i=0;
    for(r=0;r<nr;r++) for(g=0;g<ng;g++) for(b=0;b<nb;b++)
    { pal_rgb[i][0]=lev(r,nr); pal_rgb[i][1]=lev(g,ng); pal_rgb[i][2]=lev(b,nb); i++; }
    pal_count=i;
}
static void prepare_palette(void)
{
    unsigned int r,g,b,i=0;
    memset(pal_rgb,0,sizeof(pal_rgb));
    switch(psrgb_mode_kind)
    {
    case PSRGB_M_EHB64:
        /* Brighter-than-linear bases are intentional: EHB supplies the
         * half-bright partners, producing useful dark/mid levels too. */
        { static const UBYTE q[4]={0,96,176,255};
          for(r=0;r<4;r++) for(g=0;g<4;g++) for(b=0;b<2;b++)
          { pal_rgb[i][0]=q[r]; pal_rgb[i][1]=q[g]; pal_rgb[i][2]=b?255:0; i++; }
          pal_count=32; }
        break;
    case PSRGB_M_AGA64:  palette_cube(4,4,4); break;
    case PSRGB_M_AGA128: palette_cube(4,8,4); break;
    case PSRGB_M_AGA256: palette_cube(8,8,4); break;
    case PSRGB_M_HAM6:   palette_cube(2,4,2); break;
    case PSRGB_M_HAM8:   palette_cube(4,4,4); break;
    default:              palette_cube(4,4,2); break;
    }
}

static UBYTE nearest_base(unsigned int r,unsigned int g,unsigned int b)
{
    unsigned int i,best=0; unsigned long be=~0UL,e;
    for(i=0;i<pal_count;i++)
    {
        e=werr(r,g,b,pal_rgb[i][0],pal_rgb[i][1],pal_rgb[i][2]);
        if(e<be){be=e;best=i;if(!e)break;}
    }
    return (UBYTE)best;
}

s32 psrgb_video_set_mode_name(const char *n)
{
    if(!n||!*n||!strcmp(n,"auto")||!strcmp(n,"rgb32")||!strcmp(n,"5plane"))
      { psrgb_mode_kind=PSRGB_M_RGB32; psrgb_output_depth=5; psrgb_output_mode_name="rgb32"; return SAL_OK; }
    if(!strcmp(n,"ehb64")||!strcmp(n,"ehb"))
      { psrgb_mode_kind=PSRGB_M_EHB64; psrgb_output_depth=6; psrgb_output_mode_name="ehb64"; return SAL_OK; }
    if(!strcmp(n,"aga64"))
      { psrgb_mode_kind=PSRGB_M_AGA64; psrgb_output_depth=6; psrgb_output_mode_name="aga64"; return SAL_OK; }
    if(!strcmp(n,"aga128"))
      { psrgb_mode_kind=PSRGB_M_AGA128; psrgb_output_depth=7; psrgb_output_mode_name="aga128"; return SAL_OK; }
    if(!strcmp(n,"aga256"))
      { psrgb_mode_kind=PSRGB_M_AGA256; psrgb_output_depth=8; psrgb_output_mode_name="aga256"; return SAL_OK; }
    if(!strcmp(n,"ham6"))
      { psrgb_mode_kind=PSRGB_M_HAM6; psrgb_output_depth=6; psrgb_output_mode_name="ham6"; return SAL_OK; }
    if(!strcmp(n,"ham8"))
      { psrgb_mode_kind=PSRGB_M_HAM8; psrgb_output_depth=8; psrgb_output_mode_name="ham8"; return SAL_OK; }
    if(!strcmp(n,"rtg")||!strcmp(n,"rtg16"))
      { psrgb_mode_kind=PSRGB_M_RTG16; psrgb_output_depth=16; psrgb_output_mode_name="rtg16"; return SAL_OK; }
    if(!strcmp(n,"rtg24"))
      { psrgb_mode_kind=PSRGB_M_RTG24; psrgb_output_depth=24; psrgb_output_mode_name="rtg24"; return SAL_OK; }
    return SAL_ERROR;
}
const char *psrgb_video_mode_name(void){return psrgb_output_mode_name;}
static int is_rtg(void){return psrgb_mode_kind==PSRGB_M_RTG16||psrgb_mode_kind==PSRGB_M_RTG24;}
static int is_ham(void){return psrgb_mode_kind==PSRGB_M_HAM6||psrgb_mode_kind==PSRGB_M_HAM8;}

static s32 mode_preopen(void)
{
#if PSRGB_HAVE_CGX
    if(is_rtg() && !CyberGfxBase)
    {
        CyberGfxBase=OpenLibrary("cybergraphics.library",40);
        if(!CyberGfxBase) return SAL_ERROR;
    }
#else
    if(is_rtg()) return SAL_ERROR;
#endif
    return SAL_OK;
}
static void mode_cleanup(void)
{
    if(rtg_rgb24){FreeVec(rtg_rgb24);rtg_rgb24=NULL;}
#if PSRGB_HAVE_CGX
    if(CyberGfxBase){CloseLibrary(CyberGfxBase);CyberGfxBase=NULL;}
#endif
}
static s32 mode_alloc(void)
{
    if(is_rtg() && !rtg_rgb24)
    {
        rtg_rgb24=(UBYTE*)AllocVec(PSRGB_PHYSICAL_WIDTH*PSRGB_PHYSICAL_HEIGHT*3UL,MEMF_PUBLIC);
        if(!rtg_rgb24) return SAL_ERROR;
    }
    return SAL_OK;
}

static ULONG native_monitor_id(void)
{
    if (GfxBase && (GfxBase->DisplayFlags & PAL)) return PAL_MONITOR_ID;
    return NTSC_MONITOR_ID;
}

static ULONG mode_id(void)
{
    ULONG m=INVALID_ID;
    const ULONG mon=native_monitor_id();
#if PSRGB_HAVE_CGX
    if(is_rtg())
      return BestCModeIDTags(CYBRBIDTG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                             CYBRBIDTG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                             CYBRBIDTG_Depth,(ULONG)psrgb_output_depth,TAG_DONE);
#endif

    /* HAM6 and EHB have canonical native chipset ModeIDs.  Using Depth=6 in
     * BestModeID is not enough because BIDTAG_Depth is a MINIMUM and may
     * choose a different HAM-capable mode.  Prefer the exact native key. */
    if(psrgb_mode_kind==PSRGB_M_HAM6)
    {
        m=mon|HAM_KEY;
        if(ModeNotAvailable(m)==0) return m;
        return BestModeID(BIDTAG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                          BIDTAG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                          BIDTAG_DesiredWidth,PSRGB_PHYSICAL_WIDTH,
                          BIDTAG_DesiredHeight,PSRGB_PHYSICAL_HEIGHT,
                          BIDTAG_Depth,6,
                          BIDTAG_DIPFMustHave,DIPF_IS_HAM,
                          BIDTAG_MonitorID,mon,TAG_DONE);
    }
    if(psrgb_mode_kind==PSRGB_M_EHB64)
    {
        m=mon|EXTRAHALFBRITE_KEY;
        if(ModeNotAvailable(m)==0) return m;
        return BestModeID(BIDTAG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                          BIDTAG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                          BIDTAG_DesiredWidth,PSRGB_PHYSICAL_WIDTH,
                          BIDTAG_DesiredHeight,PSRGB_PHYSICAL_HEIGHT,
                          BIDTAG_Depth,6,
                          BIDTAG_DIPFMustHave,DIPF_IS_EXTRAHALFBRITE,
                          BIDTAG_MonitorID,mon,TAG_DONE);
    }
    if(psrgb_mode_kind==PSRGB_M_HAM8)
      return BestModeID(BIDTAG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                        BIDTAG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                        BIDTAG_DesiredWidth,PSRGB_PHYSICAL_WIDTH,
                        BIDTAG_DesiredHeight,PSRGB_PHYSICAL_HEIGHT,
                        BIDTAG_Depth,8,
                        BIDTAG_DIPFMustHave,DIPF_IS_HAM,
                        BIDTAG_MonitorID,mon,TAG_DONE);

    m=BestModeID(BIDTAG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                 BIDTAG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                 BIDTAG_DesiredWidth,PSRGB_PHYSICAL_WIDTH,
                 BIDTAG_DesiredHeight,PSRGB_PHYSICAL_HEIGHT,
                 BIDTAG_Depth,(ULONG)psrgb_output_depth,
                 BIDTAG_DIPFMustNotHave,DIPF_IS_LACE|DIPF_IS_HAM|DIPF_IS_EXTRAHALFBRITE,
                 BIDTAG_MonitorID,mon,TAG_DONE);
    if(m==INVALID_ID && psrgb_mode_kind==PSRGB_M_RGB32)
        m=mon|LORES_KEY;
    return m;
}

static void build_lookup_v112(void)
{
    unsigned int p;
    prepare_palette();
    for(p=0;p<65536U;p++)
    {
        unsigned int r5=(p>>11)&31U,g6=(p>>5)&63U,b5=p&31U;
        unsigned int r=(r5*255U+15U)/31U,g=(g6*255U+31U)/63U,b=(b5*255U+15U)/31U;
        UBYTE base=nearest_base(r,g,b);
        if(psrgb_mode_kind==PSRGB_M_EHB64)
        {
            unsigned int i; UBYTE best=base; unsigned long be=werr(r,g,b,pal_rgb[base][0],pal_rgb[base][1],pal_rgb[base][2]);
            for(i=0;i<32;i++)
            {
                unsigned int rr=pal_rgb[i][0]>>1,gg=pal_rgb[i][1]>>1,bb=pal_rgb[i][2]>>1;
                unsigned long e=werr(r,g,b,rr,gg,bb);
                if(e<be){be=e;best=(UBYTE)(32U+i);}
            }
            rgb565_to_pen[p]=best;
        }
        else rgb565_to_pen[p]=base;
    }
}

static void load_palette_v112(void)
{
    ULONG table[2+256*3]; unsigned int i,n=pal_count;
    if(is_rtg()) return;
    table[0]=((ULONG)n<<16)|0UL;
    for(i=0;i<n;i++)
    {
        table[1+i*3+0]=(ULONG)pal_rgb[i][0]*0x01010101UL;
        table[1+i*3+1]=(ULONG)pal_rgb[i][1]*0x01010101UL;
        table[1+i*3+2]=(ULONG)pal_rgb[i][2]*0x01010101UL;
    }
    table[1+n*3]=0;
    LoadRGB32(&psrgb_screen->ViewPort,table);
}

static UBYTE ham_pixel6(UWORD px,unsigned int *pr,unsigned int *pg,unsigned int *pb)
{
    unsigned int r=(((px>>11)&31U)*255U+15U)/31U,g=(((px>>5)&63U)*255U+31U)/63U,b=((px&31U)*255U+15U)/31U;
    UBYTE base=rgb565_to_pen[px]&15U,best=base,d; unsigned int rr,gg,bb; unsigned long be,e;
    rr=pal_rgb[base][0];gg=pal_rgb[base][1];bb=pal_rgb[base][2];be=werr(r,g,b,rr,gg,bb);
    d=(UBYTE)((b*15U+127U)/255U); rr=*pr;gg=*pg;bb=(unsigned int)d*17U; e=werr(r,g,b,rr,gg,bb); if(e<be){be=e;best=(UBYTE)(0x10U|d);}
    d=(UBYTE)((r*15U+127U)/255U); rr=(unsigned int)d*17U;gg=*pg;bb=*pb; e=werr(r,g,b,rr,gg,bb); if(e<be){be=e;best=(UBYTE)(0x20U|d);}
    d=(UBYTE)((g*15U+127U)/255U); rr=*pr;gg=(unsigned int)d*17U;bb=*pb; e=werr(r,g,b,rr,gg,bb); if(e<be){best=(UBYTE)(0x30U|d);}
    if((best&0x30U)==0){*pr=pal_rgb[best][0];*pg=pal_rgb[best][1];*pb=pal_rgb[best][2];}
    else if((best&0x30U)==0x10U)*pb=(best&15U)*17U;
    else if((best&0x30U)==0x20U)*pr=(best&15U)*17U;
    else *pg=(best&15U)*17U;
    return best;
}
static UBYTE ham_pixel8(UWORD px,unsigned int *pr,unsigned int *pg,unsigned int *pb)
{
    unsigned int r=(((px>>11)&31U)*255U+15U)/31U,g=(((px>>5)&63U)*255U+31U)/63U,b=((px&31U)*255U+15U)/31U;
    UBYTE base=rgb565_to_pen[px]&63U,best=base,d; unsigned int rr,gg,bb; unsigned long be,e;
    rr=pal_rgb[base][0];gg=pal_rgb[base][1];bb=pal_rgb[base][2];be=werr(r,g,b,rr,gg,bb);
    d=(UBYTE)(b>>2); rr=*pr;gg=*pg;bb=((unsigned int)d<<2)|(*pb&3U); e=werr(r,g,b,rr,gg,bb); if(e<be){be=e;best=(UBYTE)(0x40U|d);}
    d=(UBYTE)(r>>2); rr=((unsigned int)d<<2)|(*pr&3U);gg=*pg;bb=*pb; e=werr(r,g,b,rr,gg,bb); if(e<be){be=e;best=(UBYTE)(0x80U|d);}
    d=(UBYTE)(g>>2); rr=*pr;gg=((unsigned int)d<<2)|(*pg&3U);bb=*pb; e=werr(r,g,b,rr,gg,bb); if(e<be){best=(UBYTE)(0xC0U|d);}
    if((best&0xC0U)==0){*pr=pal_rgb[best][0];*pg=pal_rgb[best][1];*pb=pal_rgb[best][2];}
    else if((best&0xC0U)==0x40U)*pb=((best&63U)<<2)|(*pb&3U);
    else if((best&0xC0U)==0x80U)*pr=((best&63U)<<2)|(*pr&3U);
    else *pg=((best&63U)<<2)|(*pg&3U);
    return best;
}
static void encode_chunky(const UWORD *src,UBYTE *dst,unsigned int w,unsigned int h,unsigned int src_pitch_pixels)
{
    unsigned int x,y;
    if(psrgb_mode_kind==PSRGB_M_HAM6 || psrgb_mode_kind==PSRGB_M_HAM8)
    {
        for(y=0;y<h;y++)
        {
            unsigned int pr=pal_rgb[0][0],pg=pal_rgb[0][1],pb=pal_rgb[0][2];
            const UWORD *s=src+y*src_pitch_pixels; UBYTE *d=dst+y*w;
            if(psrgb_mode_kind==PSRGB_M_HAM6) for(x=0;x<w;x++) d[x]=ham_pixel6(s[x],&pr,&pg,&pb);
            else for(x=0;x<w;x++) d[x]=ham_pixel8(s[x],&pr,&pg,&pb);
        }
    }
    else
    {
        for(y=0;y<h;y++)
        { const UWORD *s=src+y*src_pitch_pixels; UBYTE *d=dst+y*w; for(x=0;x<w;x++) d[x]=rgb565_to_pen[s[x]]; }
    }
}

static void c2p_generic(unsigned int w,unsigned int h,unsigned int dx,unsigned int dy,unsigned int pitch,const UBYTE *src,struct BitMap *bm,unsigned int depth)
{
    unsigned int y,xb,p,bit;
    for(y=0;y<h;y++) for(xb=0;xb<w/8U;xb++) for(p=0;p<depth;p++)
    {
        UBYTE out=0; for(bit=0;bit<8U;bit++) if(src[y*pitch+xb*8U+bit]&(1U<<p)) out|=(UBYTE)(1U<<(7U-bit));
        bm->Planes[p][(dy+y)*bm->BytesPerRow+(dx>>3)+xb]=out;
    }
}
static void c2p_dispatch(unsigned int w,unsigned int h,unsigned int dx,unsigned int dy,unsigned int pitch,const UBYTE *src,struct BitMap *bm)
{
#ifdef PSRGB_USE_MAME_C2P
    if(psrgb_output_depth==5) psrgb_c2p5(w,h,dx,dy,pitch,src,bm);
    else if(psrgb_output_depth==6) psrgb_c2p6(w,h,dx,dy,pitch,src,bm);
    else c2p_generic(w,h,dx,dy,pitch,src,bm,psrgb_output_depth);
#else
    if(psrgb_output_depth==5) psrgb_c2p5_c(w,h,dx,dy,pitch,src,bm);
    else c2p_generic(w,h,dx,dy,pitch,src,bm,psrgb_output_depth);
#endif
}

static void rtg_convert(const UWORD *src,unsigned int w,unsigned int h,unsigned int src_pitch_pixels)
{
    unsigned int x,y; UBYTE *d=rtg_rgb24;
    for(y=0;y<h;y++)
    {
        const UWORD *s=src+y*src_pitch_pixels;
        for(x=0;x<w;x++)
        { UWORD p=s[x]; *d++=(UBYTE)((((p>>11)&31U)*255U+15U)/31U); *d++=(UBYTE)((((p>>5)&63U)*255U+31U)/63U); *d++=(UBYTE)(((p&31U)*255U+15U)/31U); }
    }
}
static void rtg_write(struct BitMap *bm,unsigned int y,unsigned int h)
{
#if PSRGB_HAVE_CGX
    struct RastPort rp; InitRastPort(&rp); rp.BitMap=bm;
    WritePixelArray(rtg_rgb24,0,0,PSRGB_PHYSICAL_WIDTH*3U,&rp,0,(UWORD)y,
                    PSRGB_PHYSICAL_WIDTH,(UWORD)h,RECTFMT_RGB);
#else
    (void)bm;(void)y;(void)h;
#endif
}
