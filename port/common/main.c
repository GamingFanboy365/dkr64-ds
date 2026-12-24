/* Entry point on every target: brings up the platform, then hands over to the game's own boot code. */
#include "port.h"

void mainproc(void);
void os_run(void);

int main(void) {
    plat_init();
    gfx_init();
    mainproc();
    os_run();
    return 0;
}
