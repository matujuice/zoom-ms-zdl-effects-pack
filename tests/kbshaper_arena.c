/* KBShaper leaves its slot's arena safe for a stock delay or reverb (MIDISTOMP #60) */
#include "stereo_entry.h"
unsigned char _Fx_DLY_KBShaper_Pic[4096];     /* the cover data (the meter stays off: ZM_FW_OK 0) */
#define ZM_FW_OK() 0u
#define ZM_POST() ((void)0)
#include "../src/custom/kbshaper/kbshaper.c"
#include "arena_safe.h"
int main(void)
{
    se_init(sizeof(KsState) + 64);
    return as_run(Fx_DLY_KBShaper, sizeof(KsState), 9, 120000, "kbshaper");
}
