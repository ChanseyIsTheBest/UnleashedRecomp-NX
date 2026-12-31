#version 460
// banjo-dk ubo=0x6 ssbo=0x0 tex=1
// The game's motion blur (pixel shader 6B9732B4CD7E7740) as it is, but that a pixel that does not move, away from outlines,
// reads its depths with one gather: 10 reads in place of 17 (SwitchPostShaders). The same picture.
#define EVERY_PLACE
//#include "post_common.glsli"
//#include "post_motion_blur.glsli"
