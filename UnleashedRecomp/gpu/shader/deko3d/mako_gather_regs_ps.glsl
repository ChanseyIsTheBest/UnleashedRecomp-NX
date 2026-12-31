#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// mako_gather_ps with more registers claimed than it needs (SwitchPostRegisters; the renut ultimate base's port 1206, from
// fh1-nx): the same code, fewer warps at once, which push each other's lines out of the texture cache less often.
#define DK_MIN_GPRS 96
#define MAKO_GATHER 1
//#include "mako.glsli"
