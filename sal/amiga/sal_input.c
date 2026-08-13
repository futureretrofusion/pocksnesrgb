/* FRF_PSRGB_V0123_DIRECT_GAMEPORT_JOYSTICK */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <devices/keyboard.h>
#include <devices/gameport.h>
#include <devices/inputevent.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <string.h>

#include <sal.h>
#include "sal_amiga_internal.h"

/* FRF_PSRGB_V0131_CTRL_F7_FRAMESKIP */
extern s32 psrgb_toggle_frameskip_auto_fixed(void);


/* FRF_PSRGB_V0130_CTRL_F8_F9_DEPTH_HOTKEYS */
extern s32 psrgb_video_toggle_rtg_window(void);
extern s32 psrgb_video_cycle_colour_mode(s32 direction);


/* FRF_PSRGB_V0128A_F9_LOCAL_LATCH */
extern s32 psrgb_video_toggle_rtg_window(void);

#define PSRGB_KEY_MATRIX_BYTES 13
#define PSRAW_CURSOR_UP     0x4c
#define PSRAW_CURSOR_DOWN   0x4d
#define PSRAW_CURSOR_RIGHT  0x4e
#define PSRAW_CURSOR_LEFT   0x4f
#define PSRAW_RETURN        0x44
#define PSRAW_ESCAPE        0x45
#define PSRAW_SPACE         0x40
#define PSRAW_BACKSPACE     0x41
#define PSRAW_TAB           0x42
#define PSRAW_Q             0x10
#define PSRAW_W             0x11
#define PSRAW_E             0x12
#define PSRAW_A             0x20
#define PSRAW_S             0x21
#define PSRAW_Z             0x31
#define PSRAW_X             0x32
#define PSRAW_F7            0x56
#define PSRAW_F8            0x57
#define PSRAW_F9            0x58
#define PSRAW_F10           0x59
#define PSRAW_LSHIFT        0x60
#define PSRAW_RSHIFT        0x61
#define PSRAW_CONTROL       0x63
#define PSRAW_LALT          0x64
#define PSRAW_RALT          0x65

static struct MsgPort *kbd_port=NULL;
static struct IOStdReq *kbd_io=NULL;
static int kbd_open=0;
static UBYTE key_matrix[PSRGB_KEY_MATRIX_BYTES];

static struct MsgPort *joy_port=NULL;
static struct IOStdReq *joy_io=NULL;
static int joy_open=0;
static int joy_claimed=0;
static int joy_read_pending=0;
static struct InputEvent joy_event;

static u32 keyboard_held=0;
static u32 joystick_axis_held=0;
static u32 joystick_button_held=0;
static u32 input_poll_count=0;

static int key_down(unsigned int raw)
{
    unsigned int byte_index=raw>>3;
    unsigned int bit_index=raw&7U;
    if(byte_index>=PSRGB_KEY_MATRIX_BYTES) return 0;
    return (key_matrix[byte_index]&(1U<<bit_index))!=0;
}

static void drain_window_messages(void)
{
    struct IntuiMessage *msg;
    if(!psrgb_window || !psrgb_window->UserPort) return;
    while((msg=(struct IntuiMessage *)GetMsg(psrgb_window->UserPort))!=NULL)
    {
        if(msg->Class==IDCMP_CLOSEWINDOW) psrgb_quit_requested=1;
        ReplyMsg((struct Message *)msg);
    }
}

static s32 keyboard_init(void)
{
    kbd_port=CreateMsgPort();
    if(!kbd_port) return SAL_ERROR;
    kbd_io=(struct IOStdReq *)CreateIORequest(kbd_port,sizeof(struct IOStdReq));
    if(!kbd_io) return SAL_ERROR;
    if(OpenDevice("keyboard.device",0,(struct IORequest *)kbd_io,0)!=0)
        return SAL_ERROR;
    kbd_open=1;
    memset(key_matrix,0,sizeof(key_matrix));
    return SAL_OK;
}

static void keyboard_close(void)
{
    if(kbd_open && kbd_io)
    {
        CloseDevice((struct IORequest *)kbd_io);
        kbd_open=0;
    }
    if(kbd_io){ DeleteIORequest((struct IORequest *)kbd_io); kbd_io=NULL; }
    if(kbd_port){ DeleteMsgPort(kbd_port); kbd_port=NULL; }
    keyboard_held=0;
}

static void poll_keyboard(void)
{
    static int psrgb_v31_f7_latch = 0;
    static int psrgb_v30_f8_latch = 0;
    static int psrgb_v30_f9_latch = 0;
    static int psrgb_f9_display_latch = 0;
    u32 held=0;
    if(!kbd_open || !kbd_io){ keyboard_held=0; return; }

    memset(key_matrix,0,sizeof(key_matrix));
    kbd_io->io_Command=KBD_READMATRIX;
    kbd_io->io_Flags=IOF_QUICK;
    kbd_io->io_Data=(APTR)key_matrix;
    kbd_io->io_Length=PSRGB_KEY_MATRIX_BYTES;

    if(DoIO((struct IORequest *)kbd_io)!=0 || kbd_io->io_Error!=0)
    {
        keyboard_held=0;
        return;
    }

    /* F9: native HAM6/RGB32/EHB64 <-> RTG16 Workbench window. */
    

    /*
     * MAME106RGB-style colour/screenmode stepping:
     *   Ctrl+F8 = previous/lower mode
     *   Ctrl+F9 = next/higher mode
     * Plain F9 retains native <-> RTG16 Workbench-window toggle.
     */
    {
        int ctrl_now=key_down(PSRAW_CONTROL) ? 1 : 0;
        int f8_now=key_down(PSRAW_F8) ? 1 : 0;
        int f9_now=key_down(PSRAW_F9) ? 1 : 0;

        if(ctrl_now)
        {
            if(f8_now && !psrgb_v30_f8_latch)
                (void)psrgb_video_cycle_colour_mode(-1);

            if(f9_now && !psrgb_v30_f9_latch)
                (void)psrgb_video_cycle_colour_mode(1);
        }
        else
        {
            if(f9_now && !psrgb_v30_f9_latch)
                (void)psrgb_video_toggle_rtg_window();
        }

        psrgb_v30_f8_latch=f8_now;
        psrgb_v30_f9_latch=f9_now;
    }

    /* Ctrl+F7: fixed frameskip 1 <-> AUTO. */
    {
        int ctrl_now=key_down(PSRAW_CONTROL) ? 1 : 0;
        int f7_now=key_down(PSRAW_F7) ? 1 : 0;

        if(ctrl_now && f7_now && !psrgb_v31_f7_latch)
            (void)psrgb_toggle_frameskip_auto_fixed();

        psrgb_v31_f7_latch=f7_now;
    }

    if(key_down(PSRAW_CURSOR_UP)) held|=SAL_INPUT_UP;
    if(key_down(PSRAW_CURSOR_DOWN)) held|=SAL_INPUT_DOWN;
    if(key_down(PSRAW_CURSOR_LEFT)) held|=SAL_INPUT_LEFT;
    if(key_down(PSRAW_CURSOR_RIGHT)) held|=SAL_INPUT_RIGHT;
    if(key_down(PSRAW_RETURN)) held|=SAL_INPUT_START;
    if(key_down(PSRAW_ESCAPE)) held|=SAL_INPUT_MENU;
    if(key_down(PSRAW_Z) || key_down(PSRAW_LALT)) held|=SAL_INPUT_B;
    if(key_down(PSRAW_X) || key_down(PSRAW_RALT)) held|=SAL_INPUT_A;
    if(key_down(PSRAW_A)) held|=SAL_INPUT_Y;
    if(key_down(PSRAW_S) || key_down(PSRAW_SPACE)) held|=SAL_INPUT_X;
    if(key_down(PSRAW_Q) || key_down(PSRAW_TAB)) held|=SAL_INPUT_L;
    if(key_down(PSRAW_W) || key_down(PSRAW_BACKSPACE)) held|=SAL_INPUT_R;
    if(key_down(PSRAW_E) || key_down(PSRAW_LSHIFT) || key_down(PSRAW_RSHIFT))
        held|=SAL_INPUT_SELECT;

    if(key_down(PSRAW_F10) ||
       (key_down(PSRAW_CONTROL) && key_down(PSRAW_ESCAPE)))
        psrgb_quit_requested=1;

    keyboard_held=held;
}

static void joystick_send_read(void)
{
    if(!joy_open || !joy_claimed || !joy_io || joy_read_pending) return;
    memset(&joy_event,0,sizeof(joy_event));
    joy_io->io_Command=GPD_READEVENT;
    joy_io->io_Flags=0;
    joy_io->io_Data=(APTR)&joy_event;
    joy_io->io_Length=sizeof(struct InputEvent);
    SendIO((struct IORequest *)joy_io);
    joy_read_pending=1;
}

static s32 joystick_init(void)
{
    BYTE controller_type=GPCT_NOCONTROLLER;
    struct GamePortTrigger trigger;

    joy_port=CreateMsgPort();
    if(!joy_port) return SAL_ERROR;
    joy_io=(struct IOStdReq *)CreateIORequest(joy_port,sizeof(struct IOStdReq));
    if(!joy_io) return SAL_ERROR;

    joy_io->io_Message.mn_Node.ln_Type=NT_UNKNOWN;

    /* gameport.device unit 1 = physical Amiga controller PORT 2 */
    if(OpenDevice("gameport.device",1,(struct IORequest *)joy_io,0)!=0)
        return SAL_ERROR;
    joy_open=1;

    Forbid();
    joy_io->io_Command=GPD_ASKCTYPE;
    joy_io->io_Flags=IOF_QUICK;
    joy_io->io_Data=(APTR)&controller_type;
    joy_io->io_Length=1;
    DoIO((struct IORequest *)joy_io);

    if(controller_type==GPCT_NOCONTROLLER)
    {
        controller_type=GPCT_ABSJOYSTICK;
        joy_io->io_Command=GPD_SETCTYPE;
        joy_io->io_Flags=IOF_QUICK;
        joy_io->io_Data=(APTR)&controller_type;
        joy_io->io_Length=1;
        DoIO((struct IORequest *)joy_io);
        if(joy_io->io_Error==0) joy_claimed=1;
    }
    Permit();

    if(!joy_claimed) return SAL_ERROR;

    memset(&trigger,0,sizeof(trigger));
    trigger.gpt_Keys=GPTF_UPKEYS|GPTF_DOWNKEYS;
    trigger.gpt_XDelta=1;
    trigger.gpt_YDelta=1;
    trigger.gpt_Timeout=0;
    joy_io->io_Command=GPD_SETTRIGGER;
    joy_io->io_Flags=IOF_QUICK;
    joy_io->io_Data=(APTR)&trigger;
    joy_io->io_Length=sizeof(trigger);
    if(DoIO((struct IORequest *)joy_io)!=0 || joy_io->io_Error!=0)
        return SAL_ERROR;

    joy_io->io_Command=CMD_CLEAR;
    joy_io->io_Flags=IOF_QUICK;
    joy_io->io_Data=NULL;
    joy_io->io_Length=0;
    DoIO((struct IORequest *)joy_io);

    joystick_axis_held=0;
    joystick_button_held=0;
    joystick_send_read();
    return SAL_OK;
}

static void process_joystick_event(const struct InputEvent *ie)
{
    switch(ie->ie_Code)
    {
        case IECODE_NOBUTTON:
        {
            u32 axis=0;
            if(ie->ie_X<0) axis|=SAL_INPUT_LEFT;
            if(ie->ie_X>0) axis|=SAL_INPUT_RIGHT;
            if(ie->ie_Y<0) axis|=SAL_INPUT_UP;
            if(ie->ie_Y>0) axis|=SAL_INPUT_DOWN;
            joystick_axis_held=axis;
            break;
        }
        case IECODE_LBUTTON:
            joystick_button_held|=SAL_INPUT_B;
            break;
        case (IECODE_LBUTTON|IECODE_UP_PREFIX):
            joystick_button_held&=~SAL_INPUT_B;
            break;
        case IECODE_RBUTTON:
            joystick_button_held|=SAL_INPUT_A;
            break;
        case (IECODE_RBUTTON|IECODE_UP_PREFIX):
            joystick_button_held&=~SAL_INPUT_A;
            break;
#ifdef IECODE_MBUTTON
        case IECODE_MBUTTON:
            joystick_button_held|=SAL_INPUT_START;
            break;
        case (IECODE_MBUTTON|IECODE_UP_PREFIX):
            joystick_button_held&=~SAL_INPUT_START;
            break;
#endif
        default:
            break;
    }
}

static void poll_joystick(void)
{
    if(!joy_open || !joy_claimed || !joy_io) return;
    if(joy_read_pending && CheckIO((struct IORequest *)joy_io))
    {
        WaitIO((struct IORequest *)joy_io);
        joy_read_pending=0;
        if(joy_io->io_Error==0) process_joystick_event(&joy_event);
        joystick_send_read();
    }
}

static void joystick_close(void)
{
    BYTE controller_type=GPCT_NOCONTROLLER;

    if(joy_io && joy_read_pending)
    {
        if(!CheckIO((struct IORequest *)joy_io))
            AbortIO((struct IORequest *)joy_io);
        WaitIO((struct IORequest *)joy_io);
        joy_read_pending=0;
    }

    if(joy_open && joy_io && joy_claimed)
    {
        joy_io->io_Command=GPD_SETCTYPE;
        joy_io->io_Flags=IOF_QUICK;
        joy_io->io_Data=(APTR)&controller_type;
        joy_io->io_Length=1;
        DoIO((struct IORequest *)joy_io);
        joy_claimed=0;
    }

    if(joy_open && joy_io)
    {
        CloseDevice((struct IORequest *)joy_io);
        joy_open=0;
    }
    if(joy_io){ DeleteIORequest((struct IORequest *)joy_io); joy_io=NULL; }
    if(joy_port){ DeleteMsgPort(joy_port); joy_port=NULL; }

    joystick_axis_held=0;
    joystick_button_held=0;
}

s32 psrgb_input_init(void)
{
    keyboard_held=0;
    joystick_axis_held=0;
    joystick_button_held=0;
    input_poll_count=0;

    if(keyboard_init()!=SAL_OK)
    {
        keyboard_close();
        return SAL_ERROR;
    }

    /* Joystick is optional. */
    if(joystick_init()!=SAL_OK)
        joystick_close();

    return SAL_OK;
}

void psrgb_input_close(void)
{
    joystick_close();
    keyboard_close();
}

void psrgb_input_reset(void)
{
    keyboard_held=0;
    joystick_axis_held=0;
    joystick_button_held=0;
}

void psrgb_input_pump(void)
{
    ++input_poll_count;
    drain_window_messages();
    poll_keyboard();
    poll_joystick();
}

u32 psrgb_input_held(void)
{
    u32 held=keyboard_held|joystick_axis_held|joystick_button_held;
    if((joystick_button_held&(SAL_INPUT_A|SAL_INPUT_B))==
       (SAL_INPUT_A|SAL_INPUT_B))
        held|=SAL_INPUT_START;
    return held;
}

u32 psrgb_input_poll_count(void)
{
    return input_poll_count;
}
