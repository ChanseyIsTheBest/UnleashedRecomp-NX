#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// mako_ps with its four texels from three gathers in place of four fetches (SwitchMakoGather): 11 reads for 12, 3 for 4 where
// the picture is flat, the same colours.
#define MAKO_GATHER 1
//#include "mako.glsli"
