/* Test build only (CMake CTR64_SIM_O3DS): runs as an Old 3DS on a New 3DS. Every model check says
 * "Old 3DS", so no thread goes to core 2 and every Old 3DS code path is taken, and the
 * New 3DS speed-up (804 MHz + L2 cache) is kept off, i.e. 268 MHz without L2 cache, the mode a
 * New 3DS runs Old 3DS games in. Memory comes from the rsf (legacy layout, 80 or 96 MB). */
#include <3ds.h>

Result __real_APT_CheckNew3DS(bool *out);
void __real_osSetSpeedupEnable(bool enable);

Result __wrap_APT_CheckNew3DS(bool *out)
{
    if (out)
        *out = false;
    return 0;
}

void __wrap_osSetSpeedupEnable(bool enable)
{
    (void)enable;
    __real_osSetSpeedupEnable(false);
}
