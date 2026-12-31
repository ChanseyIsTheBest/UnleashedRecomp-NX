#version 460
// banjo-dk ubo=0x6 ssbo=0x0 tex=1
// The game's motion blur (pixel shader 6B9732B4CD7E7740: eight places along the pixel's movement, those behind it left out)
// with a way out for pixels that do not move: 2 reads there in place of 17 (SwitchPostMotionBlur).
// Everything else is worked out as the game's shader does.
//#include "post_common.glsli"
//#include "post_motion_blur.glsli"
