#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <string.h>
#include <stdlib.h>

#include <sal.h>
#include "sal_amiga_internal.h"

/* FRF_POCKETSNESE_RGB_INTUITIONBASE_V0_1_3 */
struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;

volatile u32 psrgb_quit_requested = 0;

static u32 psrgb_input_first = 0;

s32 mCpuSpeedLookup[1] = { 0 };

s32 sal_Init(void)
{
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);

    if (!IntuitionBase || !GfxBase)
    {
        sal_LastErrorSet("PocketSNESRGB requires AmigaOS 3.x graphics/intuition");
        sal_Reset();
        return SAL_ERROR;
    }

    memset(mInputRepeatTimer, 0, sizeof(mInputRepeatTimer));
    mInputRepeat = 0;
    psrgb_input_first = 0;
    psrgb_quit_requested = 0;
    psrgb_input_reset();

    /* FRF_POCKETSNESE_RGB_KEYBOARD_MATRIX_V0_1_5 */
    if (psrgb_input_init() != SAL_OK)
    {
        sal_Reset();
        return SAL_ERROR;
    }

    if (sal_TimerInit(1000) != SAL_OK)
    {
        sal_LastErrorSet("timer.device initialization failed");
        sal_Reset();
        return SAL_ERROR;
    }

    return SAL_OK;
}

void sal_Reset(void)
{
    sal_AudioClose();
    psrgb_input_close();
    psrgb_video_shutdown();
    sal_TimerClose();
    if (GfxBase)
    {
        CloseLibrary((struct Library *)GfxBase);
        GfxBase = NULL;
    }
    if (IntuitionBase)
    {
        CloseLibrary((struct Library *)IntuitionBase);
        IntuitionBase = NULL;
    }
}

/* FRF_POCKETSNESE_RGB_HARD_QUIT_V0_1_6 */
static void psrgb_hard_quit_if_requested(void)
{
    if (psrgb_quit_requested)
    {
        sal_Reset();
        exit(0);
    }
}

/* FRF_POCKETSNESE_RGB_HARD_QUIT_V0_1_7 */
static void psrgb_hard_quit_v017(void)
{
    if (psrgb_quit_requested)
    {
        sal_Reset();
        exit(0);
    }
}

u32 sal_InputPoll(void)
{
    psrgb_input_pump();
    psrgb_hard_quit_v017();
    psrgb_hard_quit_if_requested();
    return psrgb_input_held();
}

u32 sal_InputPollRepeat(void)
{
    u32 held;
    u32 now;
    int i;

    psrgb_input_pump();
    psrgb_hard_quit_v017();
    psrgb_hard_quit_if_requested();
    held = psrgb_input_held();
    now = sal_TimerRead();
    mInputRepeat = 0;

    for (i = 0; i < 32; ++i)
    {
        const u32 bit = (1UL << i);
        if (held & bit)
        {
            if (!(psrgb_input_first & bit))
            {
                psrgb_input_first |= bit;
                mInputRepeat |= bit;
                mInputRepeatTimer[i] = now + 350;
            }
            else if ((s32)(now - mInputRepeatTimer[i]) >= 0)
            {
                mInputRepeat |= bit;
                mInputRepeatTimer[i] = now + 80;
            }
        }
        else
        {
            psrgb_input_first &= ~bit;
            mInputRepeatTimer[i] = now;
        }
    }

    return mInputRepeat;
}

u32 sal_InputWait(void)
{
    u32 value;
    do
    {
        value = sal_InputPoll();
        if (!value) sal_Sleep(5);
    }
    while (!value && !psrgb_quit_requested);
    return value;
}

const char *sal_DirectoryGetTemp(void)
{
    return "T:";
}

void sal_CpuSpeedSet(u32 mhz) { (void)mhz; }
u32 sal_CpuSpeedNext(u32 speed) { return speed < 500 ? speed + 1 : 500; }
u32 sal_CpuSpeedPrevious(u32 speed) { return speed ? speed - 1 : 0; }
u32 sal_CpuSpeedNextFast(u32 speed) { return speed < 490 ? speed + 10 : 500; }
u32 sal_CpuSpeedPreviousFast(u32 speed) { return speed > 10 ? speed - 10 : 0; }

int mainEntry(int argc, char **argv);
int main(int argc, char **argv)
{
    return mainEntry(argc, argv);
}
