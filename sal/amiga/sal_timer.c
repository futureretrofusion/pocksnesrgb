/* FRF_PSRGB_V0112_TIMER_PACING */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <sal.h>

struct Device *TimerBase = NULL;
static struct MsgPort *timer_port;
static struct timerequest *timer_request;
static u32 frame_time_us = 16667U;

static s32 ensure_timer(void)
{
    if(timer_request && timer_request->tr_node.io_Device) return SAL_OK;
    timer_port=CreateMsgPort();
    if(!timer_port) return SAL_ERROR;
    timer_request=(struct timerequest*)CreateIORequest(timer_port,sizeof(*timer_request));
    if(!timer_request) return SAL_ERROR;
    if(OpenDevice(TIMERNAME,UNIT_MICROHZ,(struct IORequest*)timer_request,0)!=0) return SAL_ERROR;
    TimerBase=timer_request->tr_node.io_Device;
    return SAL_OK;
}

s32 sal_TimerInit(s32 frametime)
{
    if(frametime>0) frame_time_us=(u32)frametime;
    return ensure_timer();
}

unsigned long long psrgb_TimerReadUS(void)
{
    struct timeval now;
    if(ensure_timer()!=SAL_OK) return 0;
    GetSysTime(&now);
    return (unsigned long long)now.tv_secs*1000000ULL+(unsigned long long)now.tv_micro;
}

u32 sal_TimerRead(void)
{
    unsigned long long us=psrgb_TimerReadUS();
    return frame_time_us?(u32)(us/(unsigned long long)frame_time_us):0;
}

void psrgb_SleepUS(u32 usec)
{
    if(!usec || ensure_timer()!=SAL_OK) return;
    timer_request->tr_node.io_Command=TR_ADDREQUEST;
    timer_request->tr_time.tv_secs=usec/1000000U;
    timer_request->tr_time.tv_micro=usec%1000000U;
    DoIO((struct IORequest*)timer_request);
}

void sal_Sleep(u32 ms)
{
    unsigned long long us=(unsigned long long)ms*1000ULL;
    if(us>0xFFFFFFFFULL)us=0xFFFFFFFFULL;
    psrgb_SleepUS((u32)us);
}

void sal_TimerClose(void)
{
    if(timer_request)
    {
        if(timer_request->tr_node.io_Device) CloseDevice((struct IORequest*)timer_request);
        DeleteIORequest((struct IORequest*)timer_request);
        timer_request=NULL;
    }
    if(timer_port){ DeleteMsgPort(timer_port); timer_port=NULL; }
    TimerBase=NULL;
}
