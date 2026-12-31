#version 460
// banjo-dk ubo=0x6 ssbo=0x0 tex=1
// post_motion_blur_every_ps, but that a pixel in the middle of others that stand still is written as 0, colour too: 5 reads in place
// of 10. The picture it is laid over comes out the same; this pass's own does not.
#define EVERY_PLACE
#define UNSEEN
#define WHOLE_HANDLES
//#include "post_common.glsli"
//#include "post_motion_blur.glsli"
