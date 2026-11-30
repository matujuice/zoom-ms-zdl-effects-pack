/* TekKick leaves its slot's arena safe for a stock delay or reverb (MIDISTOMP #60) */
#include "stereo_entry.h"
unsigned char _Fx_DLY_TekKick_Pic[4096];     /* the cover data (the meter stays off: ZM_FW_OK 0) */
#define ZM_FW_OK() 0u
#define ZM_POST() ((void)0)
#include "../src/custom/tekkick/tekkick.c"
#include "arena_safe.h"
int main(void)
{
    se_init(sizeof(TkState) + 64);
    return as_run(Fx_DLY_TekKick, sizeof(TkState), 9, 120000, "tekkick");
}
