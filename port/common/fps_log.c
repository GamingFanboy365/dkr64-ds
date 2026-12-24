/* With -DDKR_FPS_LOG, logs about once a second: vertical blanks since the start, pictures drawn since the last line, and
 * the vertical blanks they took. */
#ifdef DKR_FPS_LOG
#include "port.h"
void fps_log(void);
void fps_log(void) {
    static unsigned frames, last;
    unsigned now = plat_vblank_count();
    frames++;
    if (now - last >= 60) {
        plat_log("FPS %u %u %u", now, frames, now - last);
        frames = 0;
        last = now;
    }
}
#endif
