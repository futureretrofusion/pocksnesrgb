
#include <sal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unzip.h"
#include "zip.h"
#include "menu.h"
#include "snes9x.h"
#include "memmap.h"
#include "apu.h"
#include "gfx.h"
#include "soundux.h"
extern "C" s32 psrgb_video_set_mode_name(const char *name);
extern "C" void psrgb_video_set_windowed(s32 windowed);
extern "C" void psrgb_video_set_no_drop(s32 enabled);
extern "C" const char *psrgb_video_mode_name(void);
#include "snapshot.h"
#include "scaler.h"

/* FRF_PSRGB_V0131_MAIN_RUNTIME_LOG_SWITCH */
#ifndef PSRGB_RUNTIME_LOGGING
#define PSRGB_RUNTIME_LOGGING 0
#endif
#if PSRGB_RUNTIME_LOGGING
#define PSRGB_MAIN_LOG(...) fprintf(stderr,__VA_ARGS__)
#else
#define PSRGB_MAIN_LOG(...) do { } while(0)
#endif


#define SNES_SCREEN_WIDTH  256
#define SNES_SCREEN_HEIGHT 192

#define FIXED_POINT 0x10000UL
#define FIXED_POINT_REMAINDER 0xffffUL
#define FIXED_POINT_SHIFT 16

static struct MENU_OPTIONS mMenuOptions;
static int mEmuScreenHeight;
static int mEmuScreenWidth;
static char mRomName[SAL_MAX_PATH]={""};
static u32 mLastRate=0;

static s8 mFpsDisplay[16]={""};
static s8 mVolumeDisplay[16]={""};
static s8 mQuickStateDisplay[16]={""};
static u32 mFps=0;
static u32 mLastTimer=0;
static u32 mEnterMenu=0;
static u32 mLoadRequested=0;
static u32 mSaveRequested=0;
static u32 mQuickStateTimer=0;
static u32 mVolumeTimer=0;
static u32 mVolumeDisplayTimer=0;
static u32 mFramesCleared=0;
static u32 mInMenu=0;

static int S9xCompareSDD1IndexEntries (const void *p1, const void *p2)
{
    return (*(uint32 *) p1 - *(uint32 *) p2);
}

bool JustifierOffscreen (void)
{
	return true;
}

void JustifierButtons (uint32&)
{
}

void S9xProcessSound (unsigned int)
{
}

extern "C"
{

void S9xExit ()
{
}

u32 SamplesDoneThisFrame = 0;

void S9xGenerateSound (void)
{
	so.err_counter += so.err_rate;
	if ((Settings.SoundSync >= 2 && so.err_counter >= FIXED_POINT)
	 || (Settings.SoundSync == 1 && so.err_counter >= FIXED_POINT * 128))
	{
		u32 SamplesThisRun = so.err_counter >> FIXED_POINT_SHIFT;
		so.err_counter &= FIXED_POINT_REMAINDER;
		sal_AudioGenerate(SamplesThisRun);
		SamplesDoneThisFrame += SamplesThisRun;
	}
}

void S9xSetPalette ()
{

}

void S9xExtraUsage ()
{
}
	
void S9xParseArg (char **argv, int &index, int argc)
{	
}

bool8 S9xOpenSnapshotFile (const char *fname, bool8 read_only, STREAM *file)
{
	if (read_only)
	{
		if ((*file = OPEN_STREAM(fname,"rb")))
			return(TRUE);
	}
	else
	{
		if ((*file = OPEN_STREAM(fname,"w+b")))
			return(TRUE);
	}

	return (FALSE);	
}

const char* S9xGetSnapshotDirectory (void)
{
	return sal_DirectoryGetHome();
}
	
void S9xCloseSnapshotFile (STREAM file)
{
	CLOSE_STREAM(file);
}

void S9xMessage (int /* type */, int /* number */, const char *message)
{
	//MenuMessageBox("PocketSnes has encountered an error",(s8*)message,"",MENU_MESSAGE_BOX_MODE_PAUSE);
}

void erk (void)
{
      S9xMessage (0,0, "Erk!");
}

const char *osd_GetPackDir(void)
{
      S9xMessage (0,0,"get pack dir");
      return ".";
}

void S9xLoadSDD1Data (void)
{

}

u16 IntermediateScreen[SNES_WIDTH * SNES_HEIGHT_EXTENDED];
bool LastPAL; /* Whether the last frame's height was 239 (true) or 224. */

bool8_32 S9xInitUpdate ()
{
	if (mInMenu) return TRUE;

	GFX.Screen = (u8*) IntermediateScreen; /* replacement needed after loading the saved states menu */
	return TRUE;
}

bool8_32 S9xDeinitUpdate (int Width, int Height, bool8_32)
{
	if(mInMenu) return TRUE;

	// After returning from the menu, clear the background of 3 frames.
	// This prevents remnants of the menu from appearing.
	if (mFramesCleared < 3)
	{
		sal_VideoClear(0);
		mFramesCleared++;
	}

	// If the height changed from 224 to 239, or from 239 to 224,
	// possibly change the resolution.
	bool PAL = !!(Memory.FillRAM[0x2133] & 4);
	if (PAL != LastPAL)
	{
		sal_VideoSetPAL(mMenuOptions.fullScreen, PAL);
		LastPAL = PAL;
	}

	switch (mMenuOptions.fullScreen)
	{
		case 0: /* No scaling */
		case 3: /* Hardware scaling */
		{
			u32 h = PAL ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
			u32 y, pitch = sal_VideoGetPitch();
			u8 *src = (u8*) IntermediateScreen, *dst = (u8*) sal_VideoGetBuffer()
				+ ((sal_VideoGetWidth() - SNES_WIDTH) / 2) * sizeof(u16)
				+ ((sal_VideoGetHeight() - h) / 2) * pitch;
			for (y = 0; y < h; y++)
			{
				memcpy(dst, src, SNES_WIDTH * sizeof(u16));
				src += SNES_WIDTH * sizeof(u16);
				dst += pitch;
			}
			break;
		}

		case 1: /* Fast software scaling */
			if (PAL) {
				upscale_256x240_to_320x240((uint32_t*) sal_VideoGetBuffer(), (uint32_t*) IntermediateScreen, SNES_WIDTH);
			} else {
				upscale_p((uint32_t*) sal_VideoGetBuffer(), (uint32_t*) IntermediateScreen, SNES_WIDTH);
			}
			break;

		case 2: /* Smooth software scaling */
			if (PAL) {
				upscale_256x240_to_320x240_bilinearish((uint32_t*) sal_VideoGetBuffer() + 160, (uint32_t*) IntermediateScreen, SNES_WIDTH);
			} else {
				upscale_256x224_to_320x240_bilinearish((uint32_t*) sal_VideoGetBuffer() + 160, (uint32_t*) IntermediateScreen, SNES_WIDTH);
			}
			break;
	}

	u32 newTimer;
	if (mMenuOptions.showFps) 
	{
		mFps++;
		newTimer=sal_TimerRead();
		if(newTimer-mLastTimer>Memory.ROMFramesPerSecond)
		{
			mLastTimer=newTimer;
			sprintf(mFpsDisplay,"%2d/%2d", mFps, Memory.ROMFramesPerSecond);
			mFps=0;
		}
		
		sal_VideoDrawRect(0,0,5*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(0,0,mFpsDisplay,SAL_RGB(31,31,31));
	}

	if(mVolumeDisplayTimer>0)
	{
		sal_VideoDrawRect(100,0,8*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(100,0,mVolumeDisplay,SAL_RGB(31,31,31));
	}

	if(mQuickStateTimer>0)
	{
		sal_VideoDrawRect(200,0,8*8,8,SAL_RGB(0,0,0));
		sal_VideoPrint(200,0,mQuickStateDisplay,SAL_RGB(31,31,31));
	}

	sal_VideoFlip(0);
}

const char *S9xGetFilename (const char *ex)
{
	static char dir [SAL_MAX_PATH];
	char fname [SAL_MAX_PATH];
	char ext [SAL_MAX_PATH];

	sal_DirectorySplitFilename(Memory.ROMFilename, dir, fname, ext);
	strcpy(dir, sal_DirectoryGetHome());
	sal_DirectoryCombine(dir,fname);
	strcat (dir, ex);

	return (dir);
}

uint32 S9xReadJoypad (int which1)
{
	uint32 val=0x80000000;
	if (mInMenu) return val;
	if (which1 != 0) return val;

	u32 joy = sal_InputPoll();
	
	if (((joy & SAL_INPUT_SELECT) && (joy & SAL_INPUT_START))
	 || (joy & SAL_INPUT_MENU))
	{
		mEnterMenu = 1;		
		return val;
	}

#if 0
	if ((joy & SAL_INPUT_L)&&(joy & SAL_INPUT_R)&&(joy & SAL_INPUT_UP))
	{
		if(mVolumeTimer==0)
		{
			mMenuOptions.volume++;
			if(mMenuOptions.volume>31) mMenuOptions.volume=31;
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			mVolumeTimer=5;
			mVolumeDisplayTimer=60;
			sprintf(mVolumeDisplay,"Vol: %d",mMenuOptions.volume);
		}
		return val;
	}

	if ((joy & SAL_INPUT_L)&&(joy & SAL_INPUT_R)&&(joy & SAL_INPUT_DOWN))
	{
		if(mVolumeTimer==0)
		{
			mMenuOptions.volume--;
			if(mMenuOptions.volume>31) mMenuOptions.volume=0;
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			mVolumeTimer=5;
			mVolumeDisplayTimer=60;
			sprintf(mVolumeDisplay,"Vol: %d",mMenuOptions.volume);
		}
		return val;
	}
#endif

	if (joy & SAL_INPUT_Y) val |= SNES_Y_MASK;
	if (joy & SAL_INPUT_A) val |= SNES_A_MASK;
	if (joy & SAL_INPUT_B) val |= SNES_B_MASK;
	if (joy & SAL_INPUT_X) val |= SNES_X_MASK;
		
	if (joy & SAL_INPUT_UP) 	val |= SNES_UP_MASK;
	if (joy & SAL_INPUT_DOWN) 	val |= SNES_DOWN_MASK;
	if (joy & SAL_INPUT_LEFT) 	val |= SNES_LEFT_MASK;
	if (joy & SAL_INPUT_RIGHT)	val |= SNES_RIGHT_MASK;
	if (joy & SAL_INPUT_START) 	val |= SNES_START_MASK;
	if (joy & SAL_INPUT_SELECT) 	val |= SNES_SELECT_MASK;
	if (joy & SAL_INPUT_L) 		val |= SNES_TL_MASK;
	if (joy & SAL_INPUT_R) 		val |= SNES_TR_MASK;

	return val;
}

bool8 S9xReadMousePosition (int /* which1 */, int &/* x */, int & /* y */,
		    uint32 & /* buttons */)
{
	S9xMessage (0,0,"read mouse");
	return (FALSE);
}

bool8 S9xReadSuperScopePosition (int & /* x */, int & /* y */,
				 uint32 & /* buttons */)
{
      S9xMessage (0,0,"read scope");
      return (FALSE);
}

const char *S9xGetFilenameInc (const char *e)
{
     S9xMessage (0,0,"get filename inc");
     return e;
}

#define MAX_AUDIO_FRAMESKIP 5

/* FRF_PSRGB_V0116_MAME106RGB_TIMER_API */
extern "C" unsigned long long psrgb_TimerReadUS(void);

/* FRF_PSRGB_V0116_MAME106RGB_FRAMESKIP
 *
 * Port the observed MAME106RGB/FRF contract, rather than PocketSNES' old
 * audio-buffer-driven AUTO frameskip:
 *
 *   - SNES core, input and audio execute on EVERY emulated frame.
 *   - IPPU.RenderThisFrame alone decides whether expensive graphics work runs.
 *   - fixed fs=1 is exactly R,S,R,S... (our MAME106RGB logs show core=60,
 *     draw=30, skip=30); fs=2 is R,S,S..., etc.
 *   - AUTO changes the fixed level only once per 12-frame performance window.
 *     It never makes one-frame decisions from AHI buffer fullness.
 *   - speed is throttled from the same monotonic microsecond clock at the ROM's
 *     native frame period.  Audio queue depth is NOT the master clock.
 */
static int frf_psrgb_fs_phase = 0;
static int frf_psrgb_fs_last_level = -1;
static int frf_psrgb_fs_auto_level = 0;
static unsigned int frf_psrgb_fs_window_frames = 0;
static unsigned int frf_psrgb_fs_good_windows = 0;
static unsigned long long frf_psrgb_fs_window_start = 0;
static unsigned long long frf_psrgb_fs_deadline = 0;
static unsigned int frf_psrgb_fs_last_frame_us = 0;

/* FRF_PSRGB_V0131_FRAMESKIP_AUTO_FIXED_API
 * Returns 0 for AUTO, 1 for fixed frameskip 1.
 */
s32 psrgb_toggle_frameskip_auto_fixed(void)
{
    if(Settings.SkipFrames==AUTO_FRAMERATE)
        Settings.SkipFrames=1;
    else
        Settings.SkipFrames=AUTO_FRAMERATE;

    /* Rebase all scheduler state so a hotkey change has no stale phase/deadline. */
    frf_psrgb_fs_phase=0;
    frf_psrgb_fs_last_level=-1;
    frf_psrgb_fs_auto_level=0;
    frf_psrgb_fs_window_frames=0;
    frf_psrgb_fs_good_windows=0;
    frf_psrgb_fs_window_start=0;
    frf_psrgb_fs_deadline=0;
    frf_psrgb_fs_last_frame_us=0;

    return Settings.SkipFrames==AUTO_FRAMERATE ? 0 : 1;
}


static int frf_psrgb_mame106_render_for_level(int level)
{
    int render;
    if(level <= 0)
    {
        frf_psrgb_fs_phase = 0;
        frf_psrgb_fs_last_level = 0;
        return 1;
    }
    if(level > 5) level = 5;
    if(frf_psrgb_fs_last_level != level)
    {
        frf_psrgb_fs_phase = 0;
        frf_psrgb_fs_last_level = level;
    }

    /* Uniformly spaced output, not a burst of consecutive draw frames.
     * level 1: R S R S ...   (50% display, verified in MAME106RGB logs)
     * level 2: R S S ...     (33% display)
     * level 3: R S S S ...   (25% display)
     */
    render = (frf_psrgb_fs_phase == 0);
    frf_psrgb_fs_phase++;
    if(frf_psrgb_fs_phase > level) frf_psrgb_fs_phase = 0;
    return render;
}

void S9xSyncSpeed(void)
{
    unsigned long long now;
    unsigned long long elapsed;
    unsigned long long expected;
    unsigned long speed_x1000;
    unsigned int frame_us;
    int level;
    int render;

    if(IsPreviewingState()) return;

    frame_us = (Settings.FrameTime > 0) ? (unsigned int)Settings.FrameTime : 16667U;
    now = psrgb_TimerReadUS();

    /* MAME-style real-time throttle. Rebase after a pause/menu/debug break so
     * the emulator never tries to 'catch up' by running a huge burst. */
    if(!frf_psrgb_fs_deadline || frf_psrgb_fs_last_frame_us != frame_us ||
       now > frf_psrgb_fs_deadline + (unsigned long long)frame_us * 8ULL)
    {
        frf_psrgb_fs_deadline = now;
        frf_psrgb_fs_window_start = now;
        frf_psrgb_fs_window_frames = 0;
        frf_psrgb_fs_good_windows = 0;
    }
    frf_psrgb_fs_last_frame_us = frame_us;
    frf_psrgb_fs_deadline += (unsigned long long)frame_us;

    /* Sleep most of the spare time, then use only a very short fine wait.
     * No WaitTOF and no graphics wait is introduced here. */
    now = psrgb_TimerReadUS();
    while(now + 1800ULL < frf_psrgb_fs_deadline)
    {
        sal_Sleep(1);
        now = psrgb_TimerReadUS();
    }
    while(now < frf_psrgb_fs_deadline)
        now = psrgb_TimerReadUS();

    /* PocketSNES menu semantics are retained:
     * frameSkip=0 -> AUTO, otherwise Settings.SkipFrames is displayed fs value.
     */
    if(Settings.SkipFrames != AUTO_FRAMERATE)
    {
        level = (int)Settings.SkipFrames;
        if(level < 0) level = 0;
        if(level > 5) level = 5;
        frf_psrgb_fs_auto_level = 0;
        frf_psrgb_fs_good_windows = 0;
    }
    else
    {
        /* MAME-like AUTO: assess sustained speed over a window instead of
         * reacting to one low AHI buffer reading.  Increase quickly when truly
         * slow; decrease only after two healthy windows to prevent oscillation. */
        frf_psrgb_fs_window_frames++;
        if(frf_psrgb_fs_window_start == 0)
            frf_psrgb_fs_window_start = now;

        if(frf_psrgb_fs_window_frames >= 12U)
        {
            elapsed = now - frf_psrgb_fs_window_start;
            expected = (unsigned long long)frame_us * (unsigned long long)frf_psrgb_fs_window_frames;
            if(elapsed == 0) elapsed = 1;
            speed_x1000 = (unsigned long)((expected * 1000ULL) / elapsed);

            if(speed_x1000 < 970UL)
            {
                if(frf_psrgb_fs_auto_level < 5) frf_psrgb_fs_auto_level++;
                frf_psrgb_fs_good_windows = 0;
                PSRGB_MAIN_LOG("[PSRGB FS] AUTO -> %d  host=%lu.%lu%%\n",
                        frf_psrgb_fs_auto_level,
                        speed_x1000/10UL,speed_x1000%10UL);
            }
            else if(speed_x1000 >= 995UL && frf_psrgb_fs_auto_level > 0)
            {
                frf_psrgb_fs_good_windows++;
                if(frf_psrgb_fs_good_windows >= 2U)
                {
                    frf_psrgb_fs_auto_level--;
                    frf_psrgb_fs_good_windows = 0;
                    PSRGB_MAIN_LOG("[PSRGB FS] AUTO -> %d  host=%lu.%lu%%\n",
                            frf_psrgb_fs_auto_level,
                            speed_x1000/10UL,speed_x1000%10UL);
                }
            }
            else
            {
                frf_psrgb_fs_good_windows = 0;
            }

            frf_psrgb_fs_window_start = now;
            frf_psrgb_fs_window_frames = 0;
        }
        level = frf_psrgb_fs_auto_level;
    }

    /* V0.1.21B: GUI fixed Frameskip 0 means absolutely no hidden
     * ScreenBuffer drops. AUTO and 1..5 retain nonblocking presentation. */
    psrgb_video_set_no_drop((Settings.SkipFrames != AUTO_FRAMERATE) && (level == 0));
    render = frf_psrgb_mame106_render_for_level(level);
    IPPU.RenderThisFrame = render ? TRUE : FALSE;
    if(render)
        IPPU.SkippedFrames = 0;
    else
        IPPU.SkippedFrames++;

    /* Deliberately NO sal_AudioGetFramesBuffered() skip decision and NO
     * while(audio >= max) throttle here. Core speed and display skip are now
     * independent of AHI occupancy, matching the MAME106RGB pipeline model. */
}


const char *S9xBasename (const char *f)
{
      const char *p;

      S9xMessage (0,0,"s9x base name");

      if ((p = strrchr (f, '/')) != NULL || (p = strrchr (f, '\\')) != NULL)
         return (p + 1);

      return (f);
}

void PSNESForceSaveSRAM (void)
{
	if(mRomName[0] != 0)
	{
		Memory.SaveSRAM ((s8*)S9xGetFilename (".srm"));
	}
}

void S9xSaveSRAM (int showWarning)
{
	if (CPU.SRAMModified)
	{
		if(!Memory.SaveSRAM ((s8*)S9xGetFilename (".srm")))
		{
			MenuMessageBox("Saving SRAM","Failed!","",MENU_MESSAGE_BOX_MODE_PAUSE);
		}
	}
	else if(showWarning)
	{
		MenuMessageBox("SRAM saving ignored","No changes have been made to SRAM","",MENU_MESSAGE_BOX_MODE_MSG);
	}
}



}

bool8_32 S9xOpenSoundDevice(int mode, unsigned char stereo, int buffer_size)
{
    (void)stereo;
    (void)mode;
    /* FRF_PSRGB_V0122D_COMPILETIME_S16
     * This fork has no SoundStatus::sixteen_bit member.
     * FOREVER_16_BIT_SOUND selects signed-16 S9xMixSamples at compile time. */
    so.buffer_size = buffer_size;
    so.encoded = FALSE;
    return TRUE;
}

void S9xAutoSaveSRAM (void)
{
	if (mMenuOptions.autoSaveSram)
	{
		Memory.SaveSRAM (S9xGetFilename (".srm"));
		// sync(); // Only sync at exit or with a ROM change
	}
}

void S9xLoadSRAM (void)
{
	Memory.LoadSRAM ((s8*)S9xGetFilename (".srm"));
}

static u32 LastAudioRate = 0;
static u32 LastStereo = 0;
static u32 LastHz = 0;

static
int Run(int sound)
{
    bool PAL = !!(Memory.FillRAM[0x2133] & 4);
    u32 audio_rate = 44100U;
    u32 fps = (Memory.ROMFramesPerSecond > 0) ? (u32)Memory.ROMFramesPerSecond : 60U;
    int audio_ok = 0;

    /* FRF_PSRGB_V0122_RELEASE_EXACT_SOUND_SETUP
     * The shipped Amiga PocketSNES options are 44100 Hz / stereo / SoundSync 1.
     * Keep the normal BRR decoder and the full 16-bit Snes9x mixer. */
    mMenuOptions.soundRate = 44100U;
    mMenuOptions.stereo = 1;
    mMenuOptions.soundSync = 1;
    Settings.SoundSync = 1;
    Settings.SoundPlaybackRate = 44100U;
    Settings.EightBitConsoleSound = FALSE;
    Settings.AltSampleDecode = 0;
    Settings.InterpolatedSound = TRUE;
    Settings.DisableSoundEcho = FALSE;
    Settings.FixFrequency = TRUE;

    Settings.SkipFrames = mMenuOptions.frameSkip == 0 ? AUTO_FRAMERATE : mMenuOptions.frameSkip - 1;
    sal_TimerInit(Settings.FrameTime);

    if(sound)
    {
        fprintf(stderr,
            "[PSRGB] release audio: 44100 Hz stereo signed-16, SoundSync=1, full BRR\n");

        if(LastAudioRate != audio_rate || LastStereo != 1U || LastHz != fps)
        {
            if(LastAudioRate != 0) sal_AudioClose();

            if(sal_AudioInit(44100,16,1,fps) == SAL_OK)
            {
                /* This deliberately matches the released PocketSNES call shape:
                 * rate is passed as S9xInitSound's first argument. */
                if(S9xInitSound(1,1,0))
                {
            /* FRF_PSRGB_V0122D_RUNTIME_STEREO_LOCK: sample width is compile-time FOREVER_16_BIT_SOUND. */
            so.encoded = FALSE;
            S9xSetPlaybackRate(44100);
                    S9xSetSoundMute(FALSE);
                    LastAudioRate=44100U;
                    LastStereo=1U;
                    LastHz=fps;
                    audio_ok=1;
                }
                else
                {
                    fprintf(stderr,"[PSRGB] S9xInitSound failed; continuing silent\n");
                    sal_AudioClose();
                    LastAudioRate=0;
                }
            }
        }
        else
        {
            audio_ok=1;
            /* FRF_PSRGB_V0122D_RUNTIME_STEREO_LOCK: sample width is compile-time FOREVER_16_BIT_SOUND. */
            so.encoded = FALSE;
            S9xSetPlaybackRate(44100);
            S9xSetSoundMute(FALSE);
        }
    }


    /* FRF_PSRGB_V0122D_AUDIO_STATE_REPORT */
    if(audio_ok)
        fprintf(stderr,
            "[PSRGB AUDIO STATE] stereo=%d encoded=%d rate=44100 s16=compile-time\n",
            (int)TRUE,(int)so.encoded);

    if(!audio_ok)
    {
        S9xSetSoundMute(TRUE);
        sal_AudioSetMuted(1);
    }

    sal_VideoEnterGame(mMenuOptions.fullScreen,PAL,Memory.ROMFramesPerSecond);
    LastPAL=PAL;

    if(audio_ok)
    {
        sal_AudioSetMuted(0);
        sal_AudioResume();
    }

    while(!mEnterMenu)
    {
        /* This is the release producer model. S9xGenerateSound may generate
         * partial audio during the frame; top up to exactly one fragment here. */
        S9xMainLoop();

        if(audio_ok && SamplesDoneThisFrame < sal_AudioGetSamplesPerFrame())
            sal_AudioGenerate(sal_AudioGetSamplesPerFrame()-SamplesDoneThisFrame);

        SamplesDoneThisFrame=0;
        so.err_counter=0;
    }

    if(audio_ok) sal_AudioPause();
    sal_VideoExitGame();
    mEnterMenu=0;
    return mEnterMenu;
}

static inline int RunSound(void)
{
	return Run(1);
}

static inline int RunNoSound(void)
{
	return Run(0);
}

static 
int SnesRomLoad()
{
	char filename[SAL_MAX_PATH+1];
	int check;
	char text[256];
	FILE *stream=NULL;
  
    	MenuMessageBox("Loading ROM...",mRomName,"",MENU_MESSAGE_BOX_MODE_MSG);

	if (!Memory.LoadROM (mRomName))
	{
		MenuMessageBox("Loading ROM",mRomName,"Failed!",MENU_MESSAGE_BOX_MODE_PAUSE);
		return SAL_ERROR;
	}
	
	MenuMessageBox("Done loading the ROM",mRomName,"",MENU_MESSAGE_BOX_MODE_MSG);

	S9xReset();
	S9xResetSound(1);
	S9xLoadSRAM();
	return SAL_OK;
}

int SnesInit()
{
	ZeroMemory (&Settings, sizeof (Settings));

	Settings.JoystickEnabled = FALSE;
	Settings.SoundPlaybackRate = 44100;
	Settings.SoundBufferSize = 0;
	Settings.CyclesPercentage = 100;
	Settings.DisableSoundEcho = FALSE;
	Settings.APUEnabled = Settings.NextAPUEnabled = TRUE;
	Settings.H_Max = SNES_CYCLES_PER_SCANLINE;
	Settings.SkipFrames = AUTO_FRAMERATE;
	Settings.Shutdown = Settings.ShutdownMaster = TRUE;
	Settings.FrameTimePAL = 20000;
	Settings.FrameTimeNTSC = 16667;
	Settings.FrameTime = Settings.FrameTimeNTSC;
	// Settings.DisableSampleCaching = FALSE;
	Settings.DisableMasterVolume = TRUE;
	Settings.Mouse = FALSE;
	Settings.SuperScope = FALSE;
	Settings.MultiPlayer5 = FALSE;
	//	Settings.ControllerOption = SNES_MULTIPLAYER5;
	Settings.ControllerOption = 0;

	Settings.InterpolatedSound = TRUE;
	Settings.StarfoxHack = TRUE;
	
	Settings.ForceTransparency = FALSE;
	Settings.Transparency = TRUE;
#ifndef FOREVER_16_BIT
#endif
	
	Settings.SupportHiRes = FALSE;
	Settings.NetPlay = FALSE;
	Settings.ServerName [0] = 0;
	Settings.AutoSaveDelay = 1;
	Settings.ApplyCheats = TRUE;
	Settings.TurboMode = FALSE;
	Settings.TurboSkipFrames = 15;
	Settings.ThreadSound = FALSE;
	Settings.SoundSync = 1;
	Settings.FixFrequency = TRUE;
	//Settings.NoPatch = true;		

	Settings.SuperFX = TRUE;
	Settings.DSP1Master = TRUE;
	Settings.SA1 = TRUE;
	Settings.C4 = TRUE;
	Settings.SDD1 = TRUE;

	GFX.Screen = (uint8*) IntermediateScreen;
	GFX.RealPitch = GFX.Pitch = 256 * sizeof(u16);
	
	GFX.SubScreen = (uint8 *)malloc(GFX.RealPitch * 480 * 2); 
	GFX.ZBuffer =  (uint8 *)malloc(GFX.RealPitch * 480 * 2); 
	GFX.SubZBuffer = (uint8 *)malloc(GFX.RealPitch * 480 * 2);
	GFX.Delta = (GFX.SubScreen - GFX.Screen) >> 1;
	GFX.PPL = GFX.Pitch >> 1;
	GFX.PPLx2 = GFX.Pitch;
	GFX.ZPitch = GFX.Pitch >> 1;
	
	if (Settings.ForceNoTransparency)
         Settings.Transparency = FALSE;

#ifndef FOREVER_16_BIT
	if (Settings.Transparency)
#endif

	Settings.HBlankStart = (256 * Settings.H_Max) / SNES_HCOUNTER_MAX;

	if (!Memory.Init () || !S9xInitAPU())
	{
		S9xMessage (0,0,"Failed to init memory");
		return SAL_ERROR;
	}

	//S9xInitSound ();
	
	//S9xSetRenderPixelFormat (RGB565);
	S9xSetSoundMute (TRUE);

	if (!S9xGraphicsInit ())
	{
         	S9xMessage (0,0,"Failed to init graphics");
		return SAL_ERROR;
	}

	return SAL_OK;
}

void _makepath (char *path, const char *, const char *dir,
	const char *fname, const char *ext)
{
	if (dir && *dir)
	{
		strcpy (path, dir);
		strcat (path, "/");
	}
	else
	*path = 0;
	strcat (path, fname);
	if (ext && *ext)
	{
		strcat (path, ".");
		strcat (path, ext);
	}
}

void _splitpath (const char *path, char *drive, char *dir, char *fname,
	char *ext)
{
	*drive = 0;

	char *slash = strrchr ((char*)path, '/');
	if (!slash)
		slash = strrchr ((char*)path, '\\');

	char *dot = strrchr ((char*)path, '.');

	if (dot && slash && dot < slash)
		dot = NULL;

	if (!slash)
	{
		strcpy (dir, "");
		strcpy (fname, path);
		if (dot)
		{
			*(fname + (dot - path)) = 0;
			strcpy (ext, dot + 1);
		}
		else
			strcpy (ext, "");
	}
	else
	{
		strcpy (dir, path);
		*(dir + (slash - path)) = 0;
		strcpy (fname, slash + 1);
		if (dot)
		{
			*(fname + (dot - slash) - 1) = 0;
			strcpy (ext, dot + 1);
		}
		else
			strcpy (ext, "");
	}
} 

extern "C"
{

int mainEntry(int argc, char* argv[])
{
	int ref = 0;

	s32 event=EVENT_NONE;

    /* FRF_PSRGB_V0117C_CLI_HAM6 */
    const char *psrgb_rom_arg = NULL;
    int psrgb_argi;
    for(psrgb_argi=1; psrgb_argi<argc; ++psrgb_argi)
    {
        const char *arg=argv[psrgb_argi];
        const char *mode=NULL;

        if(!strncmp(arg,"--screenmode=",13))
            mode=arg+13;
        else if(!strcmp(arg,"--ham6"))
            mode="ham6";
        else if(!strcmp(arg,"--ehb64") || !strcmp(arg,"--ehb"))
            mode="ehb64";
        else if(!strcmp(arg,"--rgb32"))
            mode="rgb32";
        else if(!strcmp(arg,"--rtg") || !strcmp(arg,"--rtg16"))
            mode="rtg16";
        else if(!strcmp(arg,"--rtg24"))
            mode="rtg24";
        else if(!strcmp(arg,"--rtg-window"))
        {
            psrgb_video_set_windowed(1);
            mode="rtg16";
        }
        else if(!strcmp(arg,"--rtg-fullscreen"))
        {
            psrgb_video_set_windowed(0);
            mode="rtg16";
        }
        else if(!strcmp(arg,"--screenmode"))
        {
            if(++psrgb_argi>=argc)
            {
                fprintf(stderr,"--screenmode requires rgb32, ehb64, ham6, rtg16 or rtg24\n");
                return 20;
            }
            mode=argv[psrgb_argi];
        }
        else if(!strcmp(arg,"--window") || !strcmp(arg,"--windowed"))
        {
            psrgb_video_set_windowed(1);
            continue;
        }
        else if(!strcmp(arg,"--fullscreen") || !strcmp(arg,"--full"))
        {
            psrgb_video_set_windowed(0);
            continue;
        }
        else if(!strcmp(arg,"--help") || !strcmp(arg,"-h"))
        {
            printf("PocketSNESRGB screen options:\n");
            printf("  --screenmode=rgb32|ehb64|ham6|rtg16|rtg24\n");
            printf("  --window          RTG window on public/Workbench screen\n");
            printf("  --fullscreen      RTG custom fullscreen screen\n");
            printf("  --rtg-window      shortcut for rtg16 + window\n");
            printf("  --rtg-fullscreen  shortcut for rtg16 + fullscreen\n");
            printf("  [ROM]\n");
            return 0;
        }
        else if(arg[0]=='-')
        {
            fprintf(stderr,"unknown option: %s\n",arg);
            return 20;
        }
        else if(!psrgb_rom_arg)
        {
            psrgb_rom_arg=arg;
            continue;
        }
        else
        {
            fprintf(stderr,"unexpected argument: %s\n",arg);
            return 20;
        }

        if(mode && psrgb_video_set_mode_name(mode)!=SAL_OK)
        {
            fprintf(stderr,"unknown screen mode '%s' (rgb32, ehb64, ham6, rtg16 or rtg24)\n",mode);
            return 20;
        }
    }

	if (sal_Init() != SAL_OK)
	{
		fprintf(stderr, "PocketSNESRGB: sal_Init failed: %s\n", sal_LastErrorGet());
		return 20;
	}
	if (sal_VideoInit(16) != SAL_OK)
	{
		fprintf(stderr, "PocketSNESRGB: sal_VideoInit failed: %s\n", sal_LastErrorGet());
		sal_Reset();
		return 20;
	}

	mRomName[0]=0;
	if(psrgb_rom_arg) strcpy(mRomName,psrgb_rom_arg);

	MenuInit(sal_DirectoryGetHome(), &mMenuOptions);


	if(SnesInit() == SAL_ERROR)
	{
		sal_Reset();
		return 0;
	}

	while(1)
	{
		mInMenu=1;
		event=MenuRun(mRomName);
		mInMenu=0;

		if(event==EVENT_LOAD_ROM)
		{
			if (mRomName[0] != 0)
			{
				MenuMessageBox("Saving SRAM...","","",MENU_MESSAGE_BOX_MODE_MSG);
				PSNESForceSaveSRAM();
			}
			if(SnesRomLoad() == SAL_ERROR) 
			{
				mRomName[0] = 0;
				MenuMessageBox("Failed to load ROM",mRomName,"Press any button to continue", MENU_MESSAGE_BOX_MODE_PAUSE);
				sal_Reset();
		    		return 0;
			}
			else
			{
				event=EVENT_RUN_ROM;
		  	}
		}

		if(event==EVENT_RESET_ROM)
		{
			S9xReset();
			event=EVENT_RUN_ROM;
		}

		if(event==EVENT_RUN_ROM)
		{
			sal_AudioSetVolume(mMenuOptions.volume,mMenuOptions.volume);
			sal_CpuSpeedSet(mMenuOptions.cpuSpeed);	
			mFramesCleared = 0;
			if(mMenuOptions.soundEnabled) 	
				RunSound();
			else	RunNoSound();

			event=EVENT_NONE;
		}

		if(event==EVENT_EXIT_APP) break;	
	}

	MenuMessageBox("Saving SRAM...","","",MENU_MESSAGE_BOX_MODE_MSG);
	PSNESForceSaveSRAM();
	
	S9xGraphicsDeinit();
	S9xDeinitAPU();
	Memory.Deinit();

	free(GFX.SubZBuffer);
	free(GFX.ZBuffer);
	free(GFX.SubScreen);
	GFX.SubZBuffer=NULL;
	GFX.ZBuffer=NULL;
	GFX.SubScreen=NULL;

	sal_Reset();
  	return 0;
}

}







/* FRF_PSRGB_V0124A_FOREVER_STEREO_MAIN_RESUME: residual runtime stereo-field references replaced by TRUE. */

/* FRF_PSRGB_V0124B_SETTINGS_STEREO_REMOVED: FOREVER_STEREO supplies stereo at compile time. */

/* FRF_PSRGB_V0125_FOREVER_16BIT_MAIN: legacy runtime graphics-depth state removed. */
