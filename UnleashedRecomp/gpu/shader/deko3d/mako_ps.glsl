#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// MAKO Scaler, github.com/eugeniosegala/MAKO (engine/mako-render/src/shaders/spatial_scaling.comp), GPL-3.0-or-later, in the
// renut ultimate base's form in half precision for the Tegra X1: the eight samples are summed in packed halves (each
// textureLod's PACKs make it a TEXS.F16, one HMUL2 / HFMA2 per pair and tap), and the sum goes back to f32 for the clamps
// and the middle tap. Halves carry 11 bits of mantissa: an 8-bit source's taps exactly, their weighted sum to about 1/2048
// of its size. The flat areas' shortcut is an if / else and no return: Ryujinx ignores a return in a main program.
//   scale      1 / the source's size        param0  the sharpness, 0 to 1 (SwitchMakoSharpness)
//   translate  the source's size            param1  the flat threshold

//#include "mako.glsli"
