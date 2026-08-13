/*
 * FRF_PSRGB_V0122_RELEASE_EXACT_NUSDL_AUDIO
 *
 * Audio architecture reconstructed from the released PocketSNES/NuSDL path:
 *
 *   Snes9x 1.43 mixer
 *       -> native signed 16-bit stereo @ 44100 Hz
 *       -> single-producer / single-consumer SAL ring (3840 stereo frames,
 *          exactly 15360 bytes -- same size as the released binary)
 *       -> separate Amiga DOS Process owns ahi.device
 *       -> two frame-sized AHI buffers, linked exactly like SDL AHI
 *       -> AHIST_S16S @ 44100 Hz
 *
 * There is deliberately NO 8-bit conversion, resampler, dither, XOR, or
 * main-thread AHI pump in this backend.
 */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sal.h>

extern void S9xMixSamples(unsigned char *buffer, int sample_count);

#define PSRGB_RELEASE_RATE          44100U
#define PSRGB_RELEASE_CHANNELS      2U
#define PSRGB_RELEASE_BYTES_VALUE   2U
#define PSRGB_RELEASE_BYTES_FRAME   4U
#define PSRGB_RELEASE_BUFFER_FRAMES 3840U
#define PSRGB_RELEASE_BUFFER_BYTES  15360U
#define PSRGB_RELEASE_MAX_FRAGMENT  882U

/* Same fixed software-ring size present in the released executable.  Keep it
 * aligned because S9xMixSamples() writes signed 16-bit values into it. */
static UBYTE psg_audio_ring[PSRGB_RELEASE_BUFFER_BYTES] __attribute__((aligned(4)));

/* Main emulation Process writes WritePos. Audio Process writes ReadPos. */
static volatile ULONG psg_read_pos=0;
static volatile ULONG psg_write_pos=0;
static volatile UBYTE psg_paused=1;
static volatile UBYTE psg_muted=0;
static volatile UBYTE psg_worker_ready=0;
static volatile UBYTE psg_worker_failed=0;
static volatile UBYTE psg_worker_stop=0;
static volatile UBYTE psg_worker_alive=0;
static volatile UBYTE psg_worker_idle=1;

static struct Process *psg_worker_process=NULL;
static ULONG psg_samples_per_frame=735U;
static ULONG psg_emu_hz=60U;
/* FRF_PSRGB_V0122E_AUDIO_WIRE_PROBE
 *
 * AHI AHIST_S16S requires signed 16-bit stereo words in big-endian/network
 * byte order.  V0.1.22 bypassed the released SDL_AudioCVT path, so test the
 * exact byte boundary instead of changing DSP/filter settings again.
 *
 * 0 = native/current bytes
 * 1 = swap each 16-bit word before AHI
 * 2 = known explicit big-endian 440-Hz square tone
 */
static volatile UBYTE psg_wire_mode=0;
static FILE *psg_core_dump=NULL;
static ULONG psg_core_dump_bytes_left=0;
static ULONG psg_tone_phase=0;

static int psg_streq(const char *a,const char *b)
{
    if(!a || !b) return 0;
    return strcmp(a,b)==0;
}

static void psg_swap16_in_place(UBYTE *p,ULONG bytes)
{
    ULONG i;
    for(i=0;i+1U<bytes;i+=2U)
    {
        UBYTE t=p[i];
        p[i]=p[i+1U];
        p[i+1U]=t;
    }
}

static void psg_fill_test_tone_s16be(UBYTE *p,ULONG frames)
{
    ULONG f;
    for(f=0;f<frames;f++)
    {
        WORD v;
        UWORD u;

        /* 440-Hz square wave at 44100 Hz.  Deliberately write bytes explicitly
         * in network/MSB-first order so CPU endianness cannot affect this test. */
        psg_tone_phase+=440U;
        while(psg_tone_phase>=44100U) psg_tone_phase-=44100U;
        v=(psg_tone_phase<22050U)?(WORD)8192:(WORD)-8192;
        u=(UWORD)v;

        p[f*4U+0U]=(UBYTE)((u>>8)&0xffU);
        p[f*4U+1U]=(UBYTE)(u&0xffU);
        p[f*4U+2U]=(UBYTE)((u>>8)&0xffU);
        p[f*4U+3U]=(UBYTE)(u&0xffU);
    }
}


/* sal_AudioInit may retire a prior worker before the definition below. */
void sal_AudioClose(void);

static ULONG psg_ring_buffered(void)
{
    ULONG r=psg_read_pos;
    ULONG w=psg_write_pos;
    if(r<=w) return w-r;
    return PSRGB_RELEASE_BUFFER_FRAMES-(r-w);
}

static ULONG psg_ring_free(void)
{
    /* Leave one frame empty so equal indexes always mean EMPTY. */
    return (PSRGB_RELEASE_BUFFER_FRAMES-1U)-psg_ring_buffered();
}

static void psg_ring_reset(void)
{
    psg_read_pos=0;
    psg_write_pos=0;
}

static void psg_ring_advance_read(ULONG frames)
{
    ULONG r=psg_read_pos+frames;
    while(r>=PSRGB_RELEASE_BUFFER_FRAMES) r-=PSRGB_RELEASE_BUFFER_FRAMES;
    psg_read_pos=r;
}

static int psg_ring_copy_fragment(UBYTE *dst,ULONG frames)
{
    ULONG buffered=psg_ring_buffered();
    ULONG r,first;

    if(buffered<frames) return 0;

    r=psg_read_pos;
    first=PSRGB_RELEASE_BUFFER_FRAMES-r;
    if(first>frames) first=frames;

    if(!psg_muted)
    {
        CopyMem(psg_audio_ring+r*PSRGB_RELEASE_BYTES_FRAME,
                dst,first*PSRGB_RELEASE_BYTES_FRAME);
        if(first<frames)
            CopyMem(psg_audio_ring,
                    dst+first*PSRGB_RELEASE_BYTES_FRAME,
                    (frames-first)*PSRGB_RELEASE_BYTES_FRAME);
    }
    /* Released SDL consumes queued samples even while muted. */
    psg_ring_advance_read(frames);
    return 1;
}

static void psg_worker_finish_request(struct AHIRequest *req,UBYTE *busy)
{
    if(!req || !*busy) return;
    if(!CheckIO((struct IORequest *)req))
        WaitIO((struct IORequest *)req);
    else
        WaitIO((struct IORequest *)req);
    *busy=0;
}

static void psg_worker_abort_request(struct AHIRequest *req,UBYTE *busy)
{
    if(!req || !*busy) return;
    if(!CheckIO((struct IORequest *)req))
        AbortIO((struct IORequest *)req);
    WaitIO((struct IORequest *)req);
    *busy=0;
}

/* Like NuSDL, ahi.device is opened by the Process that services it.  This is
 * intentionally NOT opened on the main emulation Process. */
static LONG psg_audio_process_entry(void)
{
    struct MsgPort *port=NULL;
    struct AHIRequest *req[2]={NULL,NULL};
    UBYTE *mixbuf[2]={NULL,NULL};
    UBYTE busy[2]={0,0};
    ULONG fragment_frames=psg_samples_per_frame;
    ULONG fragment_bytes=fragment_frames*PSRGB_RELEASE_BYTES_FRAME;
    ULONG current=0;
    ULONG submissions=0;
    UBYTE device_open=0;

    psg_worker_alive=1;
    psg_worker_idle=1;
    psg_worker_ready=0;
    psg_worker_failed=0;

    if(fragment_frames<1U || fragment_frames>PSRGB_RELEASE_MAX_FRAGMENT)
        goto fail;

    port=CreateMsgPort();
    if(!port) goto fail;

    req[0]=(struct AHIRequest *)CreateIORequest(port,sizeof(struct AHIRequest));
    if(!req[0]) goto fail;
    req[0]->ahir_Version=4;

    if(OpenDevice(AHINAME,0,(struct IORequest *)req[0],0)!=0)
        goto fail;
    device_open=1;

    req[1]=(struct AHIRequest *)AllocVec(sizeof(struct AHIRequest),MEMF_PUBLIC|MEMF_CLEAR);
    if(!req[1]) goto fail;
    CopyMem(req[0],req[1],sizeof(struct AHIRequest));

    mixbuf[0]=(UBYTE *)AllocVec(fragment_bytes,MEMF_PUBLIC|MEMF_CLEAR);
    mixbuf[1]=(UBYTE *)AllocVec(fragment_bytes,MEMF_PUBLIC|MEMF_CLEAR);
    if(!mixbuf[0] || !mixbuf[1]) goto fail;

    psg_worker_ready=1;

    while(!psg_worker_stop)
    {
        ULONG other;
        int have_audio;

        if(psg_paused)
        {
            psg_worker_finish_request(req[0],&busy[0]);
            psg_worker_finish_request(req[1],&busy[1]);
            submissions=0;
            current=0;
            psg_worker_idle=1;
            Delay(1);
            continue;
        }

        psg_worker_idle=0;

        /* The current MAME-clocked core cannot run ahead to fill three frames.
         * Prime exactly two release-sized fragments before the first SendIO;
         * after that AHI itself owns the cadence. */
        if(submissions==0 && psg_ring_buffered()<fragment_frames*2U)
        {
            Delay(1);
            continue;
        }

        /* NuSDL waits before reusing the current double buffer. */
        psg_worker_finish_request(req[current],&busy[current]);

        /* SDL clears every outgoing fragment first. On underrun the fragment
         * therefore remains clean digital silence rather than stale PCM. */
        memset(mixbuf[current],0,fragment_bytes);
        have_audio=psg_ring_copy_fragment(mixbuf[current],fragment_frames);
        (void)have_audio;

        /* V0.1.22E: isolate mixer-byte format from AHI transport. */
        if(psg_wire_mode==2U)
            psg_fill_test_tone_s16be(mixbuf[current],fragment_frames);
        else if(psg_wire_mode==1U)
            psg_swap16_in_place(mixbuf[current],fragment_bytes);

        req[current]->ahir_Std.io_Message.mn_Node.ln_Pri=60;
        req[current]->ahir_Std.io_Command=CMD_WRITE;
        req[current]->ahir_Std.io_Flags=0;
        req[current]->ahir_Std.io_Data=mixbuf[current];
        req[current]->ahir_Std.io_Length=fragment_bytes;
        req[current]->ahir_Std.io_Offset=0;
        req[current]->ahir_Frequency=PSRGB_RELEASE_RATE;
        req[current]->ahir_Volume=0x10000;
        req[current]->ahir_Type=AHIST_S16S;
        req[current]->ahir_Position=0x8000;

        other=current^1U;
        req[current]->ahir_Link=(submissions>0 && busy[other]) ? req[other] : NULL;

        SendIO((struct IORequest *)req[current]);
        busy[current]=1;
        submissions++;
        current=other;
    }

    psg_worker_abort_request(req[1],&busy[1]);
    psg_worker_abort_request(req[0],&busy[0]);
    goto out;

fail:
    psg_worker_failed=1;
    psg_worker_ready=0;
    psg_worker_abort_request(req[1],&busy[1]);
    psg_worker_abort_request(req[0],&busy[0]);

out:
    if(device_open && req[0]) CloseDevice((struct IORequest *)req[0]);
    if(mixbuf[1]) FreeVec(mixbuf[1]);
    if(mixbuf[0]) FreeVec(mixbuf[0]);
    if(req[1]) FreeVec(req[1]);
    if(req[0]) DeleteIORequest((struct IORequest *)req[0]);
    if(port) DeleteMsgPort(port);

    psg_worker_ready=0;
    psg_worker_idle=1;
    psg_worker_alive=0;
    return 0;
}

s32 sal_AudioInit(s32 rate,s32 bits,s32 stereo,s32 Hz)
{
    ULONG wait_ticks=0;

    if(psg_worker_alive)
        sal_AudioClose();

    /* V0.1.22 is deliberately a single known reference format. */
    if(rate!=44100 || bits!=16 || !stereo)
    {
        fprintf(stderr,
            "[PSRGB RELEASE AUDIO] requires exactly 44100 Hz / 16-bit / stereo\n");
        return SAL_ERROR;
    }

    psg_emu_hz=(Hz>0)?(ULONG)Hz:60U;
    psg_samples_per_frame=PSRGB_RELEASE_RATE/psg_emu_hz;

    {
        const char *wire=getenv("PSRGB_AUDIO_WIRE");
        const char *dump=getenv("PSRGB_AUDIO_DUMP");

        /* V0.1.22F: swap16 was experimentally disproven; native is default. */
        psg_wire_mode=0U;
        if(wire && *wire)
        {
            if(psg_streq(wire,"native") || psg_streq(wire,"0"))
                psg_wire_mode=0U;
            else if(psg_streq(wire,"swap16") || psg_streq(wire,"swap") || psg_streq(wire,"1"))
                psg_wire_mode=1U;
            else if(psg_streq(wire,"tone") || psg_streq(wire,"2"))
                psg_wire_mode=2U;
        }

        if(psg_core_dump)
        {
            fclose(psg_core_dump);
            psg_core_dump=NULL;
        }
        psg_core_dump_bytes_left=0;

        if(dump && *dump && strcmp(dump,"0")!=0)
        {
            psg_core_dump=fopen("PROGDIR:psrgb_core_s16.raw","wb");
            if(psg_core_dump)
            {
                psg_core_dump_bytes_left=
                    PSRGB_RELEASE_RATE*PSRGB_RELEASE_BYTES_FRAME*3UL;
                fprintf(stderr,
                    "[PSRGB AUDIO DUMP] 3 sec raw S9xMixSamples bytes -> PROGDIR:psrgb_core_s16.raw\n");
            }
            else
                fprintf(stderr,
                    "[PSRGB AUDIO DUMP] could not open PROGDIR:psrgb_core_s16.raw\n");
        }

        fprintf(stderr,
            "[PSRGB AUDIO WIRE] mode=%s (AHI requires S16BE stereo)\n",
            psg_wire_mode==2U?"tone-s16be":
            (psg_wire_mode==1U?"swap16":"native"));
    }
    if(psg_samples_per_frame<1U || psg_samples_per_frame>PSRGB_RELEASE_MAX_FRAGMENT)
        return SAL_ERROR;

    /* 44100/50=882 and 44100/60=735 exactly. */
    if(psg_samples_per_frame*psg_emu_hz!=PSRGB_RELEASE_RATE)
    {
        fprintf(stderr,
            "[PSRGB RELEASE AUDIO] unsupported frame rate %lu for exact 44100-Hz frame fragments\n",
            (unsigned long)psg_emu_hz);
        return SAL_ERROR;
    }

    psg_ring_reset();
    psg_paused=1;
    psg_muted=0;
    psg_worker_stop=0;
    psg_worker_ready=0;
    psg_worker_failed=0;
    psg_worker_alive=0;
    psg_worker_idle=1;

    psg_worker_process=(struct Process *)CreateNewProcTags(
        NP_Name,(ULONG)"PocketSNESRGB audio",
        NP_StackSize,100000UL,
        NP_Priority,11,
        NP_Entry,(ULONG)psg_audio_process_entry,
        TAG_DONE);

    if(!psg_worker_process)
    {
        fprintf(stderr,"[PSRGB RELEASE AUDIO] CreateNewProcTags failed\n");
        return SAL_ERROR;
    }

    while(!psg_worker_ready && !psg_worker_failed && wait_ticks<100U)
    {
        Delay(1);
        ++wait_ticks;
    }

    if(!psg_worker_ready)
    {
        fprintf(stderr,
            "[PSRGB RELEASE AUDIO] audio Process/AHI startup failed or timed out\n");
        psg_worker_stop=1;
        return SAL_ERROR;
    }

    fprintf(stderr,
        "[PSRGB RELEASE AUDIO] READY: 44100 Hz stereo signed-16, %lu frames/fragment, 15360-byte SAL ring, AHI Process\n",
        (unsigned long)psg_samples_per_frame);
    return SAL_OK;
}

void sal_AudioPause(void)
{
    ULONG ticks=0;
    if(!psg_worker_alive) return;
    psg_paused=1;
    while(!psg_worker_idle && psg_worker_alive && ticks<20U)
    {
        Delay(1);
        ++ticks;
    }
}

void sal_AudioResume(void)
{
    ULONG ticks=0;
    if(!psg_worker_alive || !psg_worker_ready) return;

    /* Do not let a prior ROM/menu fragment become the new game's first audio. */
    psg_paused=1;
    while(!psg_worker_idle && psg_worker_alive && ticks<20U)
    {
        Delay(1);
        ++ticks;
    }
    psg_ring_reset();
    psg_paused=0;
}

void sal_AudioClose(void)
{
    ULONG ticks=0;

    if(psg_core_dump)
    {
        fclose(psg_core_dump);
        psg_core_dump=NULL;
        psg_core_dump_bytes_left=0;
    }
    if(!psg_worker_alive)
    {
        psg_worker_process=NULL;
        psg_ring_reset();
        return;
    }

    psg_paused=1;
    psg_worker_stop=1;
    while(psg_worker_alive && ticks<150U)
    {
        Delay(1);
        ++ticks;
    }

    if(psg_worker_alive)
        fprintf(stderr,"[PSRGB RELEASE AUDIO] WARNING: audio Process did not exit within 3 seconds\n");

    psg_worker_process=NULL;
    psg_ring_reset();
}

void sal_AudioGenerate(u32 frames)
{
    while(frames && psg_worker_alive && psg_worker_ready && !psg_paused)
    {
        ULONG free_frames=psg_ring_free();
        ULONG w,contiguous,take;

        if(free_frames==0)
            return;

        take=frames;
        if(take>free_frames) take=free_frames;

        w=psg_write_pos;
        contiguous=PSRGB_RELEASE_BUFFER_FRAMES-w;
        if(take>contiguous) take=contiguous;

        /* Direct release path: Snes9x writes native signed 16-bit stereo PCM
         * straight into the SAL ring. No intermediate sample conversion. */
        S9xMixSamples(psg_audio_ring+w*PSRGB_RELEASE_BYTES_FRAME,
                      (int)(take*PSRGB_RELEASE_CHANNELS));

        /* Exact producer bytes before AHI, byte swap, or test-tone replacement. */
        if(psg_core_dump && psg_core_dump_bytes_left)
        {
            ULONG bytes=take*PSRGB_RELEASE_BYTES_FRAME;
            if(bytes>psg_core_dump_bytes_left)
                bytes=psg_core_dump_bytes_left;
            if(bytes)
            {
                fwrite(psg_audio_ring+w*PSRGB_RELEASE_BYTES_FRAME,
                       1,(size_t)bytes,psg_core_dump);
                psg_core_dump_bytes_left-=bytes;
            }
            if(psg_core_dump_bytes_left==0)
            {
                fclose(psg_core_dump);
                psg_core_dump=NULL;
                fprintf(stderr,"[PSRGB AUDIO DUMP] capture complete\n");
            }
        }

        w+=take;
        if(w>=PSRGB_RELEASE_BUFFER_FRAMES) w=0;
        psg_write_pos=w;
        frames-=take;
    }
}

u32 sal_AudioGetFramesBuffered(void)
{
    if(!psg_samples_per_frame) return 0;
    return (u32)(psg_ring_buffered()/psg_samples_per_frame);
}

u32 sal_AudioGetMinFrames(void) { return 2U; }
u32 sal_AudioGetMaxFrames(void) { return 3U; }
u32 sal_AudioGetSamplesPerFrame(void) { return (u32)psg_samples_per_frame; }
u32 sal_AudioGetBytesPerSample(void) { return PSRGB_RELEASE_BYTES_FRAME; }

/* Released SAL does not software-scale volume; AHI runs at full volume. */
void sal_AudioSetVolume(s32 l,s32 r) { (void)l; (void)r; }
void sal_AudioSetMuted(u32 muted) { psg_muted=muted?1:0; }
