#include <exec/types.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <graphics/gfx.h>
#include <graphics/displayinfo.h>
#include <graphics/modeid.h>
#include <graphics/view.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/libraries.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>

#include <sal.h>
#include "sal_amiga_internal.h"

/* FRF_PSRGB_V0130_RUNTIME_LOG_SWITCH
 * Production default: no PocketSNESRGB state/video diagnostic spam.
 * Re-enable at build time with -DPSRGB_RUNTIME_LOGGING=1.
 */
#ifndef PSRGB_RUNTIME_LOGGING
#define PSRGB_RUNTIME_LOGGING 0
#endif
#if PSRGB_RUNTIME_LOGGING
#define PSRGB_LOG(...) fprintf(stderr,__VA_ARGS__)
#else
#define PSRGB_LOG(...) do { } while(0)
#endif


struct Screen *psrgb_screen = NULL;
struct Window *psrgb_window = NULL;

static struct ScreenBuffer *screen_buffers[2] = { NULL, NULL };
static struct MsgPort *safe_port = NULL;
static struct MsgPort *display_port = NULL;
static UBYTE buffer_safe[2] = { 0, 0 };
static UBYTE buffer_displayed[2] = { 0, 0 };
static int front_index = 0;
static int back_index = 1;

static UWORD *rgb565_buffer = NULL;
static UBYTE *indexed_buffer = NULL;
static UBYTE *rgb565_to_pen = NULL;
/* FRF_PSRGB_V0123_FAST_HAM6
 * rgb565_to_pen is reused in HAM6 as a 64K lookup for the best direct
 * 16-colour HAM base code. The hot frame path only tests that precomputed
 * direct code plus B/R/G modify candidates in 4-bit HAM component space.
 */
static UBYTE ham_q5_to_4[32];
static UBYTE ham_q6_to_4[64];
static UWORD *ham_prev_rgb565 = NULL;
static UBYTE ham_prev_valid = 0;
static unsigned int ham_prev_src_y = 0xffffffffU;
static unsigned int ham_prev_height = 0;
static ULONG ham_lines_encoded = 0;
static ULONG ham_lines_reused = 0;
static u32 visible_height = SAL_SCREEN_HEIGHT;
static u32 frame_submitted = 0;
static u32 frame_dropped_busy = 0;

/* FRF_PSRGB_V0117C_REAL_OCS_HAM6 */
/* FRF_PSRGB_V0121B_EHB64_TRUE_FS0
 * RGB32 = 5 planes / 32 indexed colours
 * EHB64 = 6 planes / 32 base + 32 hardware half-bright colours
 * HAM6  = 6 planes / original-chipset Hold-And-Modify
 */
/* FRF_PSRGB_V0122B_RTG_WINDOW_FULLSCREEN */
enum {
    PSRGB_MODE_RGB32 = 0,
    PSRGB_MODE_EHB64 = 1,
    PSRGB_MODE_HAM6  = 2,
    PSRGB_MODE_RTG16 = 3,
    PSRGB_MODE_RTG24 = 4,
    PSRGB_MODE_GREY32 = 5 /* FRF_PSRGB_V0131_NATIVE_GREYSCALE32 */
};
static UBYTE psrgb_output_mode = PSRGB_MODE_RGB32;
static UBYTE psrgb_no_drop_present = 0;
static UBYTE psrgb_rtg_windowed = 0;
/* FRF_PSRGB_V0130_VIDEO_REOPEN_DECLS */
u32 sal_VideoInit(u32 bpp);
void psrgb_video_shutdown(void);

/* FRF_PSRGB_V0128_RUNTIME_RTG_WINDOW_TOGGLE */
static UBYTE psrgb_runtime_reconfigure = 0;
static int psrgb_toggle_saved_native_mode = PSRGB_MODE_RGB32;

static UBYTE *psrgb_rtg_rgb24 = NULL;
struct Library *CyberGfxBase = NULL;

void psrgb_c2p5_c(unsigned int width, unsigned int height,
                  unsigned int dest_x, unsigned int dest_y,
                  unsigned int src_pitch, const UBYTE *src,
                  struct BitMap *bitmap);

#ifdef PSRGB_USE_MAME_C2P
void psrgb_c2p5(unsigned int width, unsigned int height,
                unsigned int dest_x, unsigned int dest_y,
                unsigned int src_pitch, const UBYTE *src,
                struct BitMap *bitmap);
void psrgb_c2p6(unsigned int width, unsigned int height,
                unsigned int dest_x, unsigned int dest_y,
                unsigned int src_pitch, const UBYTE *src,
                struct BitMap *bitmap);
#endif

s32 psrgb_video_set_mode_name(const char *name)
{
    if(!name || !*name || !strcmp(name,"rgb32") || !strcmp(name,"auto") ||
       !strcmp(name,"32") || !strcmp(name,"5plane"))
    {
        psrgb_output_mode=PSRGB_MODE_RGB32;
        return SAL_OK;
    }
    if(!strcmp(name,"ehb64") || !strcmp(name,"ehb") ||
       !strcmp(name,"64") || !strcmp(name,"6plane"))
    {
        psrgb_output_mode=PSRGB_MODE_EHB64;
        return SAL_OK;
    }
    if(!strcmp(name,"ham6") || !strcmp(name,"ham"))
    {
        psrgb_output_mode=PSRGB_MODE_HAM6;
        return SAL_OK;
    }
    if(!strcmp(name,"grey") || !strcmp(name,"gray") ||
       !strcmp(name,"greyscale") || !strcmp(name,"grayscale") ||
       !strcmp(name,"grey32") || !strcmp(name,"gray32"))
    {
        psrgb_output_mode=PSRGB_MODE_GREY32;
        psrgb_rtg_windowed=0;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg") || !strcmp(name,"rtg16"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG16;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg24"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG24;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg-window") || !strcmp(name,"rtg16-window"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG16;
        psrgb_rtg_windowed=1;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg24-window"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG24;
        psrgb_rtg_windowed=1;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg-fullscreen") || !strcmp(name,"rtg16-fullscreen"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG16;
        psrgb_rtg_windowed=0;
        return SAL_OK;
    }
    if(!strcmp(name,"rtg24-fullscreen"))
    {
        psrgb_output_mode=PSRGB_MODE_RTG24;
        psrgb_rtg_windowed=0;
        return SAL_OK;
    }
    return SAL_ERROR;
}

const char *psrgb_video_mode_name(void)
{
    switch(psrgb_output_mode)
    {
        case PSRGB_MODE_GREY32: return "greyscale";
        case PSRGB_MODE_EHB64: return "ehb64";
        case PSRGB_MODE_HAM6:  return "ham6";
        case PSRGB_MODE_RTG16: return "rtg16";
        case PSRGB_MODE_RTG24: return "rtg24";
        default:               return "rgb32";
    }
}


void psrgb_video_set_no_drop(s32 enabled)
{
    psrgb_no_drop_present = enabled ? 1 : 0;
}

void psrgb_video_set_windowed(s32 windowed)
{
    psrgb_rtg_windowed = windowed ? 1 : 0;
}

static int psrgb_is_rtg(void)
{
    return psrgb_output_mode==PSRGB_MODE_RTG16 ||
           psrgb_output_mode==PSRGB_MODE_RTG24;
}

s32 psrgb_video_toggle_rtg_window(void)
{
    int old_mode=psrgb_output_mode;
    UBYTE old_windowed=psrgb_rtg_windowed;
    int target_mode;
    UBYTE target_windowed;

    if(psrgb_is_rtg() && psrgb_rtg_windowed)
    {
        target_mode=psrgb_toggle_saved_native_mode;
        target_windowed=0;
    }
    else
    {
        if(!psrgb_is_rtg())
            psrgb_toggle_saved_native_mode=psrgb_output_mode;

        target_mode=PSRGB_MODE_RTG16;
        target_windowed=1;
    }

    PSRGB_LOG("[PSRGB VIDEO] F9 switch: %s -> %s\n",
            psrgb_video_mode_name(),
            (target_mode==PSRGB_MODE_RTG16 && target_windowed) ?
                "rtg16 window" :
                (target_mode==PSRGB_MODE_HAM6 ? "ham6" :
                 target_mode==PSRGB_MODE_EHB64 ? "ehb64" : "rgb32"));

    psrgb_video_shutdown();

    psrgb_output_mode=target_mode;
    psrgb_rtg_windowed=target_windowed;
    psrgb_runtime_reconfigure=1;

    if(sal_VideoInit(16)!=SAL_OK)
    {
        PSRGB_LOG(
                "[PSRGB VIDEO] F9 target failed; restoring previous display\n");

        psrgb_video_shutdown();
        psrgb_output_mode=old_mode;
        psrgb_rtg_windowed=old_windowed;

        if(sal_VideoInit(16)!=SAL_OK)
        {
            psrgb_runtime_reconfigure=0;
            PSRGB_LOG("[PSRGB VIDEO] F9 rollback failed\n");
            return SAL_ERROR;
        }

        psrgb_runtime_reconfigure=0;
        return SAL_ERROR;
    }

    psrgb_runtime_reconfigure=0;

    PSRGB_LOG("[PSRGB VIDEO] F9 switch complete: %s %s\n",
            psrgb_video_mode_name(),
            (psrgb_is_rtg() && psrgb_rtg_windowed) ? "window" : "fullscreen");

    return SAL_OK;
}

/* FRF_PSRGB_V0130_CTRL_DEPTH_CYCLE_VIDEO
 * direction > 0: higher colour capability
 * direction < 0: lower colour capability
 *
 * Ordered exactly as the PocketSNESRGB backends:
 *   RGB32 -> EHB64 -> HAM6 -> RTG16 -> RTG24
 */
/* FRF_PSRGB_V0131_SIX_MODE_CYCLE */
s32 psrgb_video_cycle_colour_mode(s32 direction)
{
    static const int modes[6]={
        PSRGB_MODE_RGB32,
        PSRGB_MODE_GREY32,
        PSRGB_MODE_EHB64,
        PSRGB_MODE_HAM6,
        PSRGB_MODE_RTG16,
        PSRGB_MODE_RTG24
    };
    int old_mode=psrgb_output_mode;
    UBYTE old_windowed=psrgb_rtg_windowed;
    int old_index=0;
    int new_index;
    int target_mode;
    UBYTE target_windowed;
    int i;

    for(i=0;i<6;++i)
        if(modes[i]==old_mode)
        {
            old_index=i;
            break;
        }

    if(direction<0)
        new_index=(old_index+5)%6;
    else
        new_index=(old_index+1)%6;

    target_mode=modes[new_index];

    if(target_mode==PSRGB_MODE_RTG16 || target_mode==PSRGB_MODE_RTG24)
        target_windowed=psrgb_is_rtg() ? old_windowed : 0;
    else
        target_windowed=0;

    if(!psrgb_is_rtg() &&
       (target_mode==PSRGB_MODE_RTG16 || target_mode==PSRGB_MODE_RTG24))
        psrgb_toggle_saved_native_mode=old_mode;

    PSRGB_LOG("[PSRGB VIDEO] Ctrl depth: %s -> %s\n",
              psrgb_video_mode_name(),
              target_mode==PSRGB_MODE_RGB32  ? "rgb32" :
              target_mode==PSRGB_MODE_GREY32 ? "greyscale" :
              target_mode==PSRGB_MODE_EHB64  ? "ehb64" :
              target_mode==PSRGB_MODE_HAM6   ? "ham6" :
              target_mode==PSRGB_MODE_RTG16  ? "rtg16" : "rtg24");

    psrgb_video_shutdown();
    psrgb_output_mode=target_mode;
    psrgb_rtg_windowed=target_windowed;
    psrgb_runtime_reconfigure=1;

    if(sal_VideoInit(16)!=SAL_OK)
    {
        psrgb_video_shutdown();
        psrgb_output_mode=old_mode;
        psrgb_rtg_windowed=old_windowed;

        if(sal_VideoInit(16)!=SAL_OK)
        {
            psrgb_runtime_reconfigure=0;
            return SAL_ERROR;
        }

        psrgb_runtime_reconfigure=0;
        return SAL_ERROR;
    }

    psrgb_runtime_reconfigure=0;

    if(target_mode==PSRGB_MODE_RGB32 ||
       target_mode==PSRGB_MODE_GREY32 ||
       target_mode==PSRGB_MODE_EHB64 ||
       target_mode==PSRGB_MODE_HAM6)
        psrgb_toggle_saved_native_mode=target_mode;

    return SAL_OK;
}



static ULONG psrgb_rtg_requested_depth(void)
{
    return psrgb_output_mode==PSRGB_MODE_RTG24 ? 24UL : 16UL;
}

static s32 psrgb_rtg_open_library(void)
{
    if(CyberGfxBase) return SAL_OK;
    CyberGfxBase=OpenLibrary("cybergraphics.library",40);
    if(!CyberGfxBase)
    {
        sal_LastErrorSet("cybergraphics.library v40 unavailable");
        return SAL_ERROR;
    }
    return SAL_OK;
}

static void psrgb_rtg_convert(const UWORD *src,unsigned int w,
                              unsigned int h,unsigned int src_pitch_pixels)
{
    unsigned int x,y;
    UBYTE *d=psrgb_rtg_rgb24;
    for(y=0;y<h;++y)
    {
        const UWORD *s=src+y*src_pitch_pixels;
        for(x=0;x<w;++x)
        {
            UWORD p=s[x];
            *d++=(UBYTE)((((p>>11)&31U)*255U+15U)/31U);
            *d++=(UBYTE)((((p>>5)&63U)*255U+31U)/63U);
            *d++=(UBYTE)(((p&31U)*255U+15U)/31U);
        }
    }
}

static void psrgb_rtg_write_bitmap(struct BitMap *bm,unsigned int dx,
                                    unsigned int dy,unsigned int h)
{
    struct RastPort rp;
    InitRastPort(&rp);
    rp.BitMap=bm;
    WritePixelArray(psrgb_rtg_rgb24,0,0,PSRGB_PHYSICAL_WIDTH*3U,
                    &rp,(UWORD)dx,(UWORD)dy,
                    PSRGB_PHYSICAL_WIDTH,(UWORD)h,RECTFMT_RGB);
}

static void psrgb_rtg_write_window(unsigned int dy,unsigned int h)
{
    if(!psrgb_window || !psrgb_window->RPort) return;
    WritePixelArray(psrgb_rtg_rgb24,0,0,PSRGB_PHYSICAL_WIDTH*3U,
                    psrgb_window->RPort,
                    (UWORD)psrgb_window->BorderLeft,
                    (UWORD)(psrgb_window->BorderTop+dy),
                    PSRGB_PHYSICAL_WIDTH,(UWORD)h,RECTFMT_RGB);
}

static void drain_buffer_messages(void)
{
    struct Message *msg;
    int i;

    /* FRF_PSRGB_V0110_CORRECT_SAFE_MESSAGE_OWNERSHIP */
    if (safe_port)
    {
        while ((msg = GetMsg(safe_port)) != NULL)
        {
            for (i = 0; i < 2; ++i)
            {
                if (screen_buffers[i] && screen_buffers[i]->sb_DBufInfo &&
                    msg == &screen_buffers[i]->sb_DBufInfo->dbi_SafeMessage)
                {
                    buffer_safe[i ^ 1] = 1;
                    break;
                }
            }
        }
    }

    if (display_port)
    {
        while ((msg = GetMsg(display_port)) != NULL)
        {
            for (i = 0; i < 2; ++i)
            {
                if (screen_buffers[i] && screen_buffers[i]->sb_DBufInfo &&
                    msg == &screen_buffers[i]->sb_DBufInfo->dbi_DispMessage)
                {
                    buffer_displayed[i] = 1;
                    break;
                }
            }
        }
    }
}

static const UBYTE ham_base_rgb[16][3] = {
    {  0,  0,  0}, {255,255,255}, { 85, 85, 85}, {170,170,170},
    {255,  0,  0}, {  0,255,  0}, {  0,  0,255}, {255,255,  0},
    {  0,255,255}, {255,  0,255}, {128,  0,  0}, {  0,128,  0},
    {  0,  0,128}, {128,128,  0}, {  0,128,128}, {128,  0,128}
};

static void build_rgb32_palette(void)
{
    ULONG table[2 + 32 * 3];
    unsigned int r,g,b,index=0;
    table[0]=(32UL<<16)|0UL;
    for(r=0;r<4;++r)
    {
        for(g=0;g<4;++g)
        {
            for(b=0;b<2;++b)
            {
                ULONG rv=(r*255UL)/3UL;
                ULONG gv=(g*255UL)/3UL;
                ULONG bv=b?255UL:0UL;
                table[1+index*3+0]=rv*0x01010101UL;
                table[1+index*3+1]=gv*0x01010101UL;
                table[1+index*3+2]=bv*0x01010101UL;
                ++index;
            }
        }
    }
    table[1+32*3]=0;
    LoadRGB32(&psrgb_screen->ViewPort,table);
}

static void build_greyscale32_palette(void)
{
    ULONG table[2 + 32 * 3];
    unsigned int i;

    table[0]=(32UL<<16)|0UL;
    for(i=0;i<32;++i)
    {
        ULONG v=(i*255UL+15UL)/31UL;
        ULONG c=v*0x01010101UL;
        table[1+i*3+0]=c;
        table[1+i*3+1]=c;
        table[1+i*3+2]=c;
    }
    table[1+32*3]=0;
    LoadRGB32(&psrgb_screen->ViewPort,table);
}


static void build_ham6_palette(void)
{
    ULONG table[2 + 16 * 3];
    unsigned int i;
    table[0]=(16UL<<16)|0UL;
    for(i=0;i<16;++i)
    {
        table[1+i*3+0]=(ULONG)ham_base_rgb[i][0]*0x01010101UL;
        table[1+i*3+1]=(ULONG)ham_base_rgb[i][1]*0x01010101UL;
        table[1+i*3+2]=(ULONG)ham_base_rgb[i][2]*0x01010101UL;
    }
    table[1+16*3]=0;
    LoadRGB32(&psrgb_screen->ViewPort,table);
}

static ULONG color_error(unsigned int,unsigned int,unsigned int,
                         unsigned int,unsigned int,unsigned int);

static void build_rgb565_lookup(void)
{
    static const unsigned int full4[4] = { 0U, 85U, 170U, 255U };
    static const unsigned int half4[4] = { 0U, 42U, 85U, 127U };
    unsigned int p,i;

    for(i=0;i<32U;++i)
        ham_q5_to_4[i]=(UBYTE)((i*15U+15U)/31U);
    for(i=0;i<64U;++i)
        ham_q6_to_4[i]=(UBYTE)((i*15U+31U)/63U);

    if(psrgb_output_mode==PSRGB_MODE_HAM6)
    {
        for(p=0;p<65536U;++p)
        {
            unsigned int tr=ham_q5_to_4[(p>>11)&31U];
            unsigned int tg=ham_q6_to_4[(p>>5)&63U];
            unsigned int tb=ham_q5_to_4[p&31U];
            ULONG best=0xffffffffUL;
            UBYTE best_code=0;
            for(i=0;i<16U;++i)
            {
                LONG dr=(LONG)tr-(LONG)(ham_base_rgb[i][0]>>4);
                LONG dg=(LONG)tg-(LONG)(ham_base_rgb[i][1]>>4);
                LONG db=(LONG)tb-(LONG)(ham_base_rgb[i][2]>>4);
                ULONG e=(ULONG)(3L*dr*dr + 4L*dg*dg + 2L*db*db);
                if(e<best)
                {
                    best=e;
                    best_code=(UBYTE)i;
                }
            }
            rgb565_to_pen[p]=best_code;
        }
        return;
    }

    for(p=0;p<65536U;++p)
    {
        unsigned int r5=(p>>11)&31U;
        unsigned int g6=(p>>5)&63U;
        unsigned int b5=p&31U;
        unsigned int r=(r5*255U+15U)/31U;
        unsigned int g=(g6*255U+31U)/63U;
        unsigned int b=(b5*255U+15U)/31U;
        unsigned int rf=(r*3U+127U)/255U;
        unsigned int gf=(g*3U+127U)/255U;
        unsigned int bf=b>=128U;
        UBYTE base_pen=(UBYTE)((rf<<3)|(gf<<1)|bf);

        if(psrgb_output_mode!=PSRGB_MODE_EHB64)
        {
            rgb565_to_pen[p]=base_pen;
        }
        else
        {
            unsigned int rh=(r>=106U)?3U:(r>=64U)?2U:(r>=22U)?1U:0U;
            unsigned int gh=(g>=106U)?3U:(g>=64U)?2U:(g>=22U)?1U:0U;
            unsigned int bh=b>=64U;
            UBYTE half_pen=(UBYTE)(32U|(rh<<3)|(gh<<1)|bh);
            ULONG full_err=color_error(r,g,b,full4[rf],full4[gf],bf?255U:0U);
            ULONG half_err=color_error(r,g,b,half4[rh],half4[gh],bh?127U:0U);
            rgb565_to_pen[p]=(half_err<full_err)?half_pen:base_pen;
        }
    }
}

static void build_greyscale565_lookup(void)
{
    unsigned int p;

    for(p=0;p<65536U;++p)
    {
        unsigned int r5=(p>>11)&31U;
        unsigned int g6=(p>>5)&63U;
        unsigned int b5=p&31U;
        unsigned int r=(r5*255U+15U)/31U;
        unsigned int g=(g6*255U+31U)/63U;
        unsigned int b=(b5*255U+15U)/31U;
        unsigned int y=(77U*r + 150U*g + 29U*b + 128U)>>8;
        unsigned int pen=(y*31U+127U)/255U;
        rgb565_to_pen[p]=(UBYTE)pen;
    }
}


static ULONG color_error(unsigned int r0,unsigned int g0,unsigned int b0,
                         unsigned int r1,unsigned int g1,unsigned int b1)
{
    LONG dr=(LONG)r0-(LONG)r1;
    LONG dg=(LONG)g0-(LONG)g1;
    LONG db=(LONG)b0-(LONG)b1;
    /* Perceptual-ish integer weighting: green > red > blue. */
    return (ULONG)(3L*dr*dr + 4L*dg*dg + 2L*db*db);
}

static void ham6_encode_line(const UWORD *src, UBYTE *dst, unsigned int width)
{
    unsigned int x;
    unsigned int pr=0U,pg=0U,pb=0U;

    for(x=0;x<width;++x)
    {
        UWORD p=src[x];
        unsigned int tr=ham_q5_to_4[(p>>11)&31U];
        unsigned int tg=ham_q6_to_4[(p>>5)&63U];
        unsigned int tb=ham_q5_to_4[p&31U];

        UBYTE direct=rgb565_to_pen[p];
        unsigned int dr4=(unsigned int)(ham_base_rgb[direct][0]>>4);
        unsigned int dg4=(unsigned int)(ham_base_rgb[direct][1]>>4);
        unsigned int db4=(unsigned int)(ham_base_rgb[direct][2]>>4);
        LONG er=(LONG)tr-(LONG)dr4;
        LONG eg=(LONG)tg-(LONG)dg4;
        LONG eb=(LONG)tb-(LONG)db4;
        ULONG best=(ULONG)(3L*er*er + 4L*eg*eg + 2L*eb*eb);
        UBYTE best_code=direct;
        unsigned int br=dr4,bg=dg4,bb=db4;

        {
            LONG r=(LONG)tr-(LONG)pr;
            LONG g=(LONG)tg-(LONG)pg;
            ULONG e=(ULONG)(3L*r*r + 4L*g*g);
            if(e<best)
            {
                best=e; best_code=(UBYTE)(0x10U|tb);
                br=pr; bg=pg; bb=tb;
            }
        }

        {
            LONG g=(LONG)tg-(LONG)pg;
            LONG b=(LONG)tb-(LONG)pb;
            ULONG e=(ULONG)(4L*g*g + 2L*b*b);
            if(e<best)
            {
                best=e; best_code=(UBYTE)(0x20U|tr);
                br=tr; bg=pg; bb=pb;
            }
        }

        {
            LONG r=(LONG)tr-(LONG)pr;
            LONG b=(LONG)tb-(LONG)pb;
            ULONG e=(ULONG)(3L*r*r + 2L*b*b);
            if(e<best)
            {
                best_code=(UBYTE)(0x30U|tg);
                br=pr; bg=tg; bb=pb;
            }
        }

        dst[x]=best_code;
        pr=br; pg=bg; pb=bb;
    }
}

static void psrgb_c2p6_c(unsigned int width,unsigned int height,
                         unsigned int dest_x,unsigned int dest_y,
                         unsigned int src_pitch,const UBYTE *src,
                         struct BitMap *bitmap)
{
    unsigned int y,xb,plane,bit;
    for(y=0;y<height;++y)
    {
        for(xb=0;xb<width/8U;++xb)
        {
            for(plane=0;plane<6U;++plane)
            {
                UBYTE out=0;
                for(bit=0;bit<8U;++bit)
                {
                    UBYTE pen=src[y*src_pitch+xb*8U+bit];
                    if(pen&(1U<<plane)) out|=(UBYTE)(1U<<(7U-bit));
                }
                bitmap->Planes[plane][(dest_y+y)*bitmap->BytesPerRow+
                                      (dest_x>>3)+xb]=out;
            }
        }
    }
}

static void clear_bitmap(struct BitMap *bitmap)
{
    if(psrgb_is_rtg())
    {
        struct RastPort rp;
        InitRastPort(&rp);
        rp.BitMap=bitmap;
        SetRast(&rp,0);
    }
    else
    {
        int plane;
        ULONG bytes=(ULONG)bitmap->BytesPerRow*(ULONG)bitmap->Rows;
        for(plane=0;plane<bitmap->Depth;++plane)
            if(bitmap->Planes[plane]) BltClear(bitmap->Planes[plane],bytes,0);
        WaitBlit();
    }
}

static ULONG choose_mode_id(void)
{
    ULONG mode;
    if(psrgb_is_rtg())
    {
        return BestCModeIDTags(CYBRBIDTG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                               CYBRBIDTG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                               CYBRBIDTG_Depth,psrgb_rtg_requested_depth(),
                               TAG_DONE);
    }
    if(psrgb_output_mode==PSRGB_MODE_HAM6)
    {
        mode=(DEFAULT_MONITOR_ID|HAM_KEY);
        return ModeNotAvailable(mode) ? INVALID_ID : mode;
    }
    if(psrgb_output_mode==PSRGB_MODE_EHB64)
    {
        mode=(DEFAULT_MONITOR_ID|EXTRAHALFBRITE_KEY);
        return ModeNotAvailable(mode) ? INVALID_ID : mode;
    }
    mode=BestModeID(BIDTAG_NominalWidth,PSRGB_PHYSICAL_WIDTH,
                    BIDTAG_NominalHeight,PSRGB_PHYSICAL_HEIGHT,
                    BIDTAG_Depth,5,
                    BIDTAG_DIPFMustNotHave,DIPF_IS_LACE,
                    TAG_DONE);
    if(mode==INVALID_ID) mode=DEFAULT_MONITOR_ID|LORES_KEY;
    return mode;
}

u32 sal_VideoInit(u32 bpp)
{
    ULONG mode_id=INVALID_ID;
    ULONG screen_w=PSRGB_PHYSICAL_WIDTH;
    ULONG screen_h=PSRGB_PHYSICAL_HEIGHT;
    ULONG screen_depth=5;
    int i;
    const char *env_mode;
    const char *env_display;

    if(psrgb_screen || psrgb_window) return SAL_OK;
    if(bpp!=16)
    {
        sal_LastErrorSet("PocketSNESRGB Amiga SAL requires RGB565 source");
        return SAL_ERROR;
    }

    if(!psrgb_runtime_reconfigure)
    {
        env_mode=getenv("PSRGB_SCREENMODE");
        if(env_mode && *env_mode && psrgb_video_set_mode_name(env_mode)!=SAL_OK)
        {
            sal_LastErrorSet("invalid PSRGB_SCREENMODE value");
            return SAL_ERROR;
        }
        env_display=getenv("PSRGB_DISPLAY");
        if(env_display && *env_display)
        {
            if(!strcmp(env_display,"window") || !strcmp(env_display,"windowed"))
                psrgb_rtg_windowed=1;
            else if(!strcmp(env_display,"fullscreen") || !strcmp(env_display,"full"))
                psrgb_rtg_windowed=0;
        }

    }

    mBpp=16;
    rgb565_buffer=(UWORD *)AllocVec(SAL_SCREEN_WIDTH*SAL_SCREEN_HEIGHT*2UL,
                                    MEMF_PUBLIC|MEMF_CLEAR);
    if(!rgb565_buffer)
    {
        sal_LastErrorSet("not enough Fast RAM for RGB565 source buffer");
        psrgb_video_shutdown();
        return SAL_ERROR;
    }

    if(psrgb_is_rtg())
    {
        if(psrgb_rtg_open_library()!=SAL_OK)
        {
            psrgb_video_shutdown();
            return SAL_ERROR;
        }
        psrgb_rtg_rgb24=(UBYTE *)AllocVec(PSRGB_PHYSICAL_WIDTH*
                                           PSRGB_PHYSICAL_HEIGHT*3UL,
                                           MEMF_PUBLIC|MEMF_CLEAR);
        if(!psrgb_rtg_rgb24)
        {
            sal_LastErrorSet("not enough Fast RAM for RTG RGB24 staging buffer");
            psrgb_video_shutdown();
            return SAL_ERROR;
        }
    }
    else
    {
        indexed_buffer=(UBYTE *)AllocVec(PSRGB_PHYSICAL_WIDTH*PSRGB_PHYSICAL_HEIGHT,
                                         MEMF_PUBLIC|MEMF_CLEAR);
        rgb565_to_pen=(UBYTE *)AllocVec(65536UL,MEMF_PUBLIC);
        if(psrgb_output_mode==PSRGB_MODE_HAM6)
            ham_prev_rgb565=(UWORD *)AllocVec(SAL_SCREEN_WIDTH*SAL_SCREEN_HEIGHT*2UL,
                                              MEMF_PUBLIC|MEMF_CLEAR);
        if(!indexed_buffer || !rgb565_to_pen ||
           (psrgb_output_mode==PSRGB_MODE_HAM6 && !ham_prev_rgb565))
        {
            sal_LastErrorSet("not enough Fast RAM for native/HAM6 video buffers");
            psrgb_video_shutdown();
            return SAL_ERROR;
        }
        if(psrgb_output_mode==PSRGB_MODE_GREY32) build_greyscale565_lookup();
        else build_rgb565_lookup();
    }

    if(psrgb_is_rtg() && psrgb_rtg_windowed)
    {
        struct Screen *pub=LockPubScreen(NULL);
        ULONG depth=0;
        if(!pub)
        {
            sal_LastErrorSet("unable to lock public screen for RTG window");
            psrgb_video_shutdown();
            return SAL_ERROR;
        }

        psrgb_window=OpenWindowTags(NULL,
            WA_Title,(ULONG)"PocketSNESRGB RTG",
            WA_AutoAdjust,TRUE,
            WA_InnerWidth,PSRGB_PHYSICAL_WIDTH,
            WA_InnerHeight,PSRGB_PHYSICAL_HEIGHT,
            WA_PubScreen,(ULONG)pub,
            WA_IDCMP,IDCMP_RAWKEY|IDCMP_CLOSEWINDOW|
                     IDCMP_ACTIVEWINDOW|IDCMP_INACTIVEWINDOW|IDCMP_REFRESHWINDOW,
            WA_Flags,WFLG_DRAGBAR|WFLG_DEPTHGADGET|WFLG_CLOSEGADGET|
                     WFLG_ACTIVATE|WFLG_RMBTRAP|WFLG_SMART_REFRESH,
            TAG_DONE);
        UnlockPubScreen(NULL,pub);

        if(!psrgb_window)
        {
            sal_LastErrorSet("unable to open RTG Workbench window");
            psrgb_video_shutdown();
            return SAL_ERROR;
        }
        if(!psrgb_window->RPort || !psrgb_window->RPort->BitMap ||
           !GetCyberMapAttr(psrgb_window->RPort->BitMap,(LONG)CYBRMATTR_ISCYBERGFX) ||
           GetCyberMapAttr(psrgb_window->RPort->BitMap,(LONG)CYBRMATTR_DEPTH)<=8)
        {
            sal_LastErrorSet("public screen is not an RTG true-colour screen");
            psrgb_video_shutdown();
            return SAL_ERROR;
        }

        depth=(ULONG)GetCyberMapAttr(psrgb_window->RPort->BitMap,(LONG)CYBRMATTR_DEPTH);
        visible_height=SAL_SCREEN_HEIGHT;
        memset(psrgb_rtg_rgb24,0,PSRGB_PHYSICAL_WIDTH*PSRGB_PHYSICAL_HEIGHT*3UL);
        psrgb_rtg_write_window(0,PSRGB_PHYSICAL_HEIGHT);
        ActivateWindow(psrgb_window);
        PSRGB_LOG("[PSRGB VIDEO] %s RTG window, public-screen depth %lu, 320x256 inner\n",
                psrgb_video_mode_name(),(unsigned long)depth);
        return SAL_OK;
    }

    mode_id=choose_mode_id();
    if(mode_id==INVALID_ID)
    {
        if(psrgb_is_rtg()) sal_LastErrorSet("requested RTG fullscreen mode unavailable");
        else if(psrgb_output_mode==PSRGB_MODE_HAM6) sal_LastErrorSet("HAM6 ModeID unavailable");
        else if(psrgb_output_mode==PSRGB_MODE_EHB64) sal_LastErrorSet("EHB64 ModeID unavailable");
        else sal_LastErrorSet("native rgb32 ModeID unavailable");
        psrgb_video_shutdown();
        return SAL_ERROR;
    }

    if(psrgb_is_rtg())
    {
        screen_w=(ULONG)GetCyberIDAttr(CYBRIDATTR_WIDTH,mode_id);
        screen_h=(ULONG)GetCyberIDAttr(CYBRIDATTR_HEIGHT,mode_id);
        screen_depth=(ULONG)GetCyberIDAttr(CYBRIDATTR_DEPTH,mode_id);
        if(!screen_w) screen_w=PSRGB_PHYSICAL_WIDTH;
        if(!screen_h) screen_h=PSRGB_PHYSICAL_HEIGHT;
        if(!screen_depth) screen_depth=psrgb_rtg_requested_depth();
    }
    else
    {
        screen_depth=(psrgb_output_mode==PSRGB_MODE_RGB32)?5UL:6UL;
    }

    psrgb_screen=OpenScreenTags(NULL,
        SA_DisplayID,mode_id,
        SA_Width,screen_w,
        SA_Height,screen_h,
        SA_Depth,screen_depth,
        SA_Type,CUSTOMSCREEN,
        SA_Quiet,TRUE,
        SA_ShowTitle,FALSE,
        SA_Draggable,FALSE,
        SA_AutoScroll,FALSE,
        TAG_DONE);
    if(!psrgb_screen)
    {
        if(psrgb_is_rtg()) sal_LastErrorSet("OpenScreen RTG fullscreen failed");
        else if(psrgb_output_mode==PSRGB_MODE_HAM6) sal_LastErrorSet("OpenScreen HAM6 failed");
        else if(psrgb_output_mode==PSRGB_MODE_EHB64) sal_LastErrorSet("OpenScreen EHB64 failed");
        else sal_LastErrorSet("OpenScreen rgb32 failed");
        psrgb_video_shutdown();
        return SAL_ERROR;
    }

    psrgb_window=OpenWindowTags(NULL,
        WA_CustomScreen,psrgb_screen,
        WA_Left,0,WA_Top,0,
        WA_Width,psrgb_screen->Width,
        WA_Height,psrgb_screen->Height,
        WA_Backdrop,TRUE,
        WA_Borderless,TRUE,
        WA_Activate,TRUE,
        WA_RMBTrap,TRUE,
        WA_IDCMP,IDCMP_RAWKEY|IDCMP_CLOSEWINDOW,
        TAG_DONE);
    if(!psrgb_window)
    {
        sal_LastErrorSet("unable to open fullscreen input window");
        psrgb_video_shutdown();
        return SAL_ERROR;
    }

    safe_port=CreateMsgPort();
    display_port=CreateMsgPort();
    screen_buffers[0]=AllocScreenBuffer(psrgb_screen,NULL,SB_SCREEN_BITMAP);
    screen_buffers[1]=AllocScreenBuffer(psrgb_screen,NULL,0);
    if(!safe_port || !display_port || !screen_buffers[0] || !screen_buffers[1])
    {
        sal_LastErrorSet("unable to allocate fullscreen ScreenBuffer pair");
        psrgb_video_shutdown();
        return SAL_ERROR;
    }

    for(i=0;i<2;++i)
    {
        screen_buffers[i]->sb_DBufInfo->dbi_SafeMessage.mn_ReplyPort=safe_port;
        screen_buffers[i]->sb_DBufInfo->dbi_DispMessage.mn_ReplyPort=display_port;
        clear_bitmap(screen_buffers[i]->sb_BitMap);
    }

    front_index=0;
    back_index=1;
    buffer_safe[0]=0;
    buffer_safe[1]=1;
    buffer_displayed[0]=1;
    buffer_displayed[1]=0;
    visible_height=SAL_SCREEN_HEIGHT;

    if(!psrgb_is_rtg())
    {
        if(psrgb_output_mode==PSRGB_MODE_HAM6) build_ham6_palette();
        else if(psrgb_output_mode==PSRGB_MODE_GREY32) build_greyscale32_palette();
        else build_rgb32_palette();
    }

    PSRGB_LOG("[PSRGB VIDEO] %s %s, %lux%lu depth %lu, ModeID $%08lx\n",
            psrgb_video_mode_name(),psrgb_is_rtg()?"RTG fullscreen":"native fullscreen",
            (unsigned long)screen_w,(unsigned long)screen_h,
            (unsigned long)screen_depth,(unsigned long)mode_id);
    return SAL_OK;
}

void psrgb_video_shutdown(void)
{
    int i;

    /* Custom-screen modes retain the V0.1.10/V0.1.21B ScreenBuffer teardown.
     * Windowed RTG has no custom ScreenBuffer ownership to drain. */
    if(psrgb_screen && screen_buffers[0] && front_index!=0)
    {
        int tries;
        for(tries=0;tries<8;++tries)
        {
            drain_buffer_messages();
            if(buffer_safe[0] && buffer_displayed[front_index]) break;
            WaitTOF();
        }
        WaitBlit();
        if(buffer_safe[0])
        {
            if(ChangeScreenBuffer(psrgb_screen,screen_buffers[0]))
            {
                front_index=0;
                back_index=1;
                buffer_safe[0]=0;
                buffer_displayed[0]=0;
                WaitTOF();
                WaitTOF();
                drain_buffer_messages();
            }
        }
    }

    if(psrgb_screen && front_index==0)
    {
        int tries;
        for(tries=0;tries<8;++tries)
        {
            drain_buffer_messages();
            if(buffer_safe[1] && buffer_displayed[0]) break;
            WaitTOF();
        }
        drain_buffer_messages();
    }

    if(psrgb_window)
    {
        CloseWindow(psrgb_window);
        psrgb_window=NULL;
    }

    if(psrgb_screen)
    {
        WaitBlit();
        drain_buffer_messages();
        for(i=1;i>=0;--i)
        {
            if(screen_buffers[i])
            {
                FreeScreenBuffer(psrgb_screen,screen_buffers[i]);
                screen_buffers[i]=NULL;
            }
        }
        CloseScreen(psrgb_screen);
        psrgb_screen=NULL;
    }

    if(safe_port){ DeleteMsgPort(safe_port); safe_port=NULL; }
    if(display_port){ DeleteMsgPort(display_port); display_port=NULL; }
    if(psrgb_rtg_rgb24){ FreeVec(psrgb_rtg_rgb24); psrgb_rtg_rgb24=NULL; }
    if(CyberGfxBase){ CloseLibrary(CyberGfxBase); CyberGfxBase=NULL; }
    if(rgb565_buffer){ FreeVec(rgb565_buffer); rgb565_buffer=NULL; }
    if(indexed_buffer){ FreeVec(indexed_buffer); indexed_buffer=NULL; }
    if(rgb565_to_pen){ FreeVec(rgb565_to_pen); rgb565_to_pen=NULL; }
    if(ham_prev_rgb565){ FreeVec(ham_prev_rgb565); ham_prev_rgb565=NULL; }
    ham_prev_valid=0;
    ham_prev_src_y=0xffffffffU;
    ham_prev_height=0;
    screen_buffers[0]=screen_buffers[1]=NULL;
    front_index=0; back_index=1;
    buffer_safe[0]=buffer_safe[1]=0;
    buffer_displayed[0]=buffer_displayed[1]=0;
}

u32 sal_VideoGetWidth(void){ return SAL_SCREEN_WIDTH; }
u32 sal_VideoGetHeight(void){ return SAL_SCREEN_HEIGHT; }
u32 sal_VideoGetPitch(void){ return PSRGB_SOURCE_PITCH; }
void *sal_VideoGetBuffer(void){ return rgb565_buffer; }

void sal_VideoEnterGame(u32 fullscreen_option,u32 pal,u32 refresh_rate)
{
    (void)fullscreen_option;
    visible_height=pal?239U:224U;
    mRefreshRate=refresh_rate;
}

void sal_VideoSetPAL(u32 fullscreen_option,u32 pal)
{
    (void)fullscreen_option;
    visible_height=pal?239U:224U;
}

void sal_VideoExitGame(void)
{
    visible_height=SAL_SCREEN_HEIGHT;
}

void sal_VideoBitmapDim(u16 *img,u32 pixel_count)
{
    u32 i;
    for(i=0;i<pixel_count;++i) img[i]=(u16)((img[i]&0xf7deU)>>1);
}

void sal_VideoFlip(s32 vsync)
{
    unsigned int height=visible_height>SAL_SCREEN_HEIGHT?SAL_SCREEN_HEIGHT:visible_height;
    unsigned int src_y=(SAL_SCREEN_HEIGHT-height)>>1;
    unsigned int dest_y;
    unsigned int dest_x=0;
    unsigned int y;
    struct BitMap *bitmap;

    (void)vsync;
    if(!rgb565_buffer) return;

    /* Workbench/public-screen RTG window: no custom ScreenBuffer handoff. */
    if(psrgb_is_rtg() && psrgb_rtg_windowed && !psrgb_screen)
    {
        if(!psrgb_window || !psrgb_rtg_rgb24) return;
        dest_y=(PSRGB_PHYSICAL_HEIGHT-height)>>1;
        psrgb_rtg_convert(rgb565_buffer+src_y*SAL_SCREEN_WIDTH,
                          PSRGB_PHYSICAL_WIDTH,height,SAL_SCREEN_WIDTH);
        psrgb_rtg_write_window(dest_y,height);
        ++frame_submitted;
        return;
    }

    if(!psrgb_screen) return;
    if(!psrgb_is_rtg() && (!indexed_buffer || !rgb565_to_pen)) return;

    drain_buffer_messages();
    while(!buffer_safe[back_index] || !buffer_displayed[front_index])
    {
        ULONG waitmask=0;
        if(!psrgb_no_drop_present)
        {
            ++frame_dropped_busy;
            return;
        }
        if(!buffer_safe[back_index] && safe_port)
            waitmask|=(1UL<<safe_port->mp_SigBit);
        if(!buffer_displayed[front_index] && display_port)
            waitmask|=(1UL<<display_port->mp_SigBit);
        if(waitmask) Wait(waitmask);
        else WaitTOF();
        drain_buffer_messages();
    }

    bitmap=screen_buffers[back_index]->sb_BitMap;

    if(psrgb_is_rtg())
    {
        if(!psrgb_rtg_rgb24) return;
        dest_x=(psrgb_screen->Width>PSRGB_PHYSICAL_WIDTH) ?
               ((psrgb_screen->Width-PSRGB_PHYSICAL_WIDTH)>>1) : 0;
        dest_y=(psrgb_screen->Height>height) ?
               ((psrgb_screen->Height-height)>>1) : 0;
        psrgb_rtg_convert(rgb565_buffer+src_y*SAL_SCREEN_WIDTH,
                          PSRGB_PHYSICAL_WIDTH,height,SAL_SCREEN_WIDTH);
        psrgb_rtg_write_bitmap(bitmap,dest_x,dest_y,height);
    }
    else
    {
        dest_y=(PSRGB_PHYSICAL_HEIGHT-height)>>1;
        for(y=0;y<height;++y)
        {
            const UWORD *src=rgb565_buffer+(src_y+y)*SAL_SCREEN_WIDTH;
            UBYTE *dst=indexed_buffer+y*PSRGB_PHYSICAL_WIDTH;
            if(psrgb_output_mode==PSRGB_MODE_HAM6)
            {
                UWORD *prev=ham_prev_rgb565 ?
                    ham_prev_rgb565+y*SAL_SCREEN_WIDTH : NULL;

                if(ham_prev_src_y!=src_y || ham_prev_height!=height)
                {
                    ham_prev_valid=0;
                    ham_prev_src_y=src_y;
                    ham_prev_height=height;
                }

                if(prev && ham_prev_valid &&
                   memcmp(src,prev,SAL_SCREEN_WIDTH*2U)==0)
                {
                    ++ham_lines_reused;
                }
                else
                {
                    ham6_encode_line(src,dst,SAL_SCREEN_WIDTH);
                    if(prev) CopyMem((APTR)src,(APTR)prev,SAL_SCREEN_WIDTH*2U);
                    ++ham_lines_encoded;
                }
            }
            else
            {
                unsigned int x;
                for(x=0;x<SAL_SCREEN_WIDTH;x+=4)
                {
                    dst[x+0]=rgb565_to_pen[src[x+0]];
                    dst[x+1]=rgb565_to_pen[src[x+1]];
                    dst[x+2]=rgb565_to_pen[src[x+2]];
                    dst[x+3]=rgb565_to_pen[src[x+3]];
                }
            }
        }
        if(psrgb_output_mode==PSRGB_MODE_HAM6 && ham_prev_rgb565)
            ham_prev_valid=1;
#ifdef PSRGB_USE_MAME_C2P
        if(psrgb_output_mode==PSRGB_MODE_HAM6)
            psrgb_c2p6(SAL_SCREEN_WIDTH,height,
                        (PSRGB_PHYSICAL_WIDTH-SAL_SCREEN_WIDTH)>>1,dest_y,
                        PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
        else if(psrgb_output_mode==PSRGB_MODE_EHB64)
            psrgb_c2p6(PSRGB_PHYSICAL_WIDTH,height,0,dest_y,
                        PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
        else
            psrgb_c2p5(PSRGB_PHYSICAL_WIDTH,height,0,dest_y,
                        PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
#else
        if(psrgb_output_mode==PSRGB_MODE_HAM6)
            psrgb_c2p6_c(SAL_SCREEN_WIDTH,height,
                          (PSRGB_PHYSICAL_WIDTH-SAL_SCREEN_WIDTH)>>1,dest_y,
                          PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
        else if(psrgb_output_mode==PSRGB_MODE_EHB64)
            psrgb_c2p6_c(PSRGB_PHYSICAL_WIDTH,height,0,dest_y,
                          PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
        else
            psrgb_c2p5_c(PSRGB_PHYSICAL_WIDTH,height,0,dest_y,
                          PSRGB_PHYSICAL_WIDTH,indexed_buffer,bitmap);
#endif
        WaitBlit();
    }

    for(;;)
    {
        if(ChangeScreenBuffer(psrgb_screen,screen_buffers[back_index]))
        {
            int old_front=front_index;
            int new_front=back_index;
            buffer_safe[new_front]=0;
            buffer_displayed[new_front]=0;
            front_index=new_front;
            back_index=old_front;
            ++frame_submitted;
            break;
        }
        if(!psrgb_no_drop_present)
        {
            ++frame_dropped_busy;
            break;
        }
        WaitTOF();
        drain_buffer_messages();
    }
}

void sal_VideoPaletteSet(u32 index,u32 color){ (void)index; (void)color; }
void sal_VideoPaletteSync(void){ }

u32 psrgb_VideoFramesSubmitted(void){ return frame_submitted; }
u32 psrgb_VideoFramesDroppedBusy(void){ return frame_dropped_busy; }
