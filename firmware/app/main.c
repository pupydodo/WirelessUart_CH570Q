#include "board.h"
#include "board_config.h"
#include "p3_app.h"
#include "timebase.h"
#include "uart_port.h"

#if APP_PROFILE != 3
#error This project builds the R10 UART firmware with APP_PROFILE=3
#endif

int main(void)
{
    board_init();
    if(board_p3_debug_boot())
    {
        timebase_init(board_clock_hz());
        for(;;) { board_led_set((timebase_now_ms() % 100U) < 50U); }
    }
    uart_port_init();
    timebase_init(board_clock_hz());
    p3_app_run();
}
