#include "CH57x_common.h"
#include "timebase.h"

static volatile uint32_t milliseconds;

void timebase_init(uint32_t system_hz)
{
    PFIC_DisableIRQ(TMR_IRQn);
    milliseconds = 0U;
    TMR_TimerInit(system_hz / 1000U);
    TMR_ClearITFlag(TMR_IT_CYC_END);
    TMR_ITCfg(ENABLE, TMR_IT_CYC_END);
    PFIC_ClearPendingIRQ(TMR_IRQn);
    PFIC_SetPriority(TMR_IRQn, 0x80);
    PFIC_EnableIRQ(TMR_IRQn);
}

__HIGH_CODE uint32_t timebase_now_ms(void)
{
    return milliseconds;
}

__INTERRUPT __HIGH_CODE void TMR_IRQHandler(void)
{
    if(TMR_GetITFlag(TMR_IT_CYC_END))
    {
        TMR_ClearITFlag(TMR_IT_CYC_END);
        ++milliseconds;
    }
}
