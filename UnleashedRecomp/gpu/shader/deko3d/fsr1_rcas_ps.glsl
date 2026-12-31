#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// AMD FidelityFX Super Resolution 1.0's second pass, RCAS (FsrRcasF of ffx_fsr1.h, Copyright (c) 2021 Advanced Micro Devices, Inc., MIT
// licence: thirdparty/fidelityfx), as the renut ultimate base has it (its fsr_rcas_ps.deko3d.glsl): a pixel that differs from its four
// neighbours by less than the flat threshold in green stays as it is. The alpha is the source's.
//   param0  the sharpness, 2 to the power of minus AMD's stops     param1  the flat threshold
//#include "smooth_common.glsli"
layout(location = 0) out vec4 out_var_SV_Target0;

void main()
{
    //    b
    //  d e f
    //    h
    ivec2 sp = ivec2(gl_FragCoord.xy);
    vec3 b = texelFetch(dk_src, ivec2(sp.x, sp.y - 1), 0).rgb;
    vec3 d = texelFetch(dk_src, ivec2(sp.x - 1, sp.y), 0).rgb;
    vec4 ee = texelFetch(dk_src, sp, 0);
    vec3 f = texelFetch(dk_src, ivec2(sp.x + 1, sp.y), 0).rgb;
    vec3 h = texelFetch(dk_src, ivec2(sp.x, sp.y + 1), 0).rgb;
    vec3 e = ee.rgb;
    float mnG = min(min(b.g, d.g), min(f.g, h.g));
    float mxG = max(max(b.g, d.g), max(f.g, h.g));
    vec4 colour = ee;
    if (!(max(mxG, e.g) - min(mnG, e.g) < g_Push.param1)) {
        vec3 mn4 = vec3(min(min(b.r, d.r), min(f.r, h.r)), mnG, min(min(b.b, d.b), min(f.b, h.b)));
        vec3 mx4 = vec3(max(max(b.r, d.r), max(f.r, h.r)), mxG, max(max(b.b, d.b), max(f.b, h.b)));
        // AMD's limiters (high precision reciprocals), lobe and resolve (the medium precision reciprocal).
        vec3 hitMin = min(mn4, e) * (1.0 / (4.0 * mx4));
        vec3 hitMax = (1.0 - max(mx4, e)) * (1.0 / (4.0 * mn4 - 4.0));
        vec3 lobe3 = max(-hitMin, hitMax);
        float lobe = max(-0.1875, min(max(max(lobe3.r, lobe3.g), lobe3.b), 0.0)) * g_Push.param0;  // FSR_RCAS_LIMIT
        float l4 = 4.0 * lobe + 1.0;
        float rcpL = uintBitsToFloat(0x7ef19fffu - floatBitsToUint(l4));  // AMD's APrxMedRcpF1
        rcpL = rcpL * (-rcpL * l4 + 2.0);
        colour = vec4((lobe * (b + d + h + f) + e) * rcpL, ee.a);
    }
    out_var_SV_Target0 = colour;
}
