#include "watchdog.h"
#include "config.h"
#include "main.h"

bool watchdog_caused_reset(void)
{
    bool result = (RCC->CSR & RCC_CSR_IWDGRSTF) != 0U;
    RCC->CSR |= RCC_CSR_RMVF;
    return result;
}

void watchdog_start(void)
{
    IWDG->KR = 0xCCCCU;
    IWDG->KR = 0x5555U;
    IWDG->PR = 2U;
    IWDG->RLR = IWDG_RELOAD;
    while (IWDG->SR != 0U) {
    }
    IWDG->KR = 0xAAAAU;
}

void watchdog_refresh(void)
{
    IWDG->KR = 0xAAAAU;
}
