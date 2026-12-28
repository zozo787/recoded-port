/* The converted game without a window: scripted input and screenshots, as the
   Linux build (KH_INPUT, KH_SHOT_EVERY...). For tests. KH_WINDOW=1: the
   game composes every picture and its sound, as for a window. */
#include "runtime_native.h"

#include <stdlib.h>
#include <string.h>

void khn_finish(int code)
{
    (void)code;
}

int main(int argc, char **argv)
{
    if (getenv("KH_WINDOW"))
        front_start();
    const char *chip = getenv("KH_GPU"); /* else every computer gives the same picture */
    raster_use(!chip ? DRAW_PROCESSOR : !strcmp(chip, "vulkan") ? DRAW_VULKAN : DRAW_SYSTEM);
    return khn_run(argc, argv);
}
