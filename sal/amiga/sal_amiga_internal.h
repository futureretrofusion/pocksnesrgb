#ifndef PSRGB_SAL_AMIGA_INTERNAL_H
#define PSRGB_SAL_AMIGA_INTERNAL_H

#include <exec/types.h>
#include <exec/libraries.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <graphics/gfx.h>
#include <devices/timer.h>
#include <sal.h>

#define PSRGB_PHYSICAL_WIDTH   320
#define PSRGB_PHYSICAL_HEIGHT  256
#define PSRGB_DEPTH              5
#define PSRGB_SOURCE_PITCH     (SAL_SCREEN_WIDTH * 2)

/* FRF_POCKETSNESE_RGB_INTUITIONBASE_V0_1_3
 * NDK proto/intuition.h declares the base as struct IntuitionBase *.
 */
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;

extern struct Screen *psrgb_screen;
extern struct Window *psrgb_window;
extern volatile u32 psrgb_quit_requested;

void psrgb_video_shutdown(void);
/* FRF_POCKETSNESE_RGB_KEYBOARD_MATRIX_V0_1_5 */
s32  psrgb_input_init(void);
void psrgb_input_close(void);
void psrgb_input_reset(void);
void psrgb_input_pump(void);
u32  psrgb_input_held(void);
u32  psrgb_input_poll_count(void);


s32 psrgb_video_set_mode_name(const char *name);
const char *psrgb_video_mode_name(void);

void psrgb_video_set_no_drop(s32 enabled);

void psrgb_video_set_windowed(s32 windowed);
#endif
