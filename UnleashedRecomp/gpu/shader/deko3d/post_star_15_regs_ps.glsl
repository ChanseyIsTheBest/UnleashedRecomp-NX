#version 460
// banjo-dk ubo=0x6 ssbo=0x0 tex=1
// The game's glare, 15 places, with more registers claimed than it needs (SwitchPostRegisters): the same code, fewer warps at once.
#define DK_MIN_GPRS 96
#define PLACES 15
//#include "post_common.glsli"
//#include "post_star.glsli"
