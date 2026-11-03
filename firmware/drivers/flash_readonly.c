#include "board_config.h"
#if APP_PROFILE == 2 || APP_PROFILE == 3
#include "CH57x_common.h"
#include <stddef.h>

/* P2 has no configuration persistence or ROM-option operation. Excluding the
 * vendor writer object saves its grouped .highcode RAM. The system driver's
 * reset routine still references this API, so provide an explicit denial. */
#if APP_PROFILE == 2
volatile uint16_t FlashLockFlag;
void FlashLock(void) { FlashLockFlag = 0U; }

uint32_t FLASH_EEPROM_CMD(uint8_t cmd, uint32_t address, void *buffer, uint32_t length)
{
    (void)cmd; (void)address; (void)buffer; (void)length;
    return UINT32_MAX;
}
#endif

/* CH57x_sys.c already provides the RAM-resident __wrap_memcpy. */
__HIGH_CODE void *__wrap_memset(void *destination, int value, size_t length)
{
    uint8_t *to = destination;
    while(length-- != 0U) { *to++ = (uint8_t)value; }
    return destination;
}
#endif
