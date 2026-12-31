"""SwitchFsr3's passes (UnleashedRecomp/gpu/shader/deko3d/fsr3_*) on a PC's GPU (gl_run.py), on a made-up scene whose true picture
is known: ground, posts, beams and a ball, drawn small and shifted as the game's scene is, with the velocity map in the form of
the game's. The constants are the renderer's own, from fsr3_rules_test.cpp.

    python fsr3_check.py <fsr3_rules_test.exe> <scene> <frames> <w> <h> <out w> <out h> [folder for pictures]

scene: 0 all stands, 1 the camera runs and turns, 2 the ball moves by itself, 3 both. The environment's OPT leaves something out, which
has to come out worse: novel (no velocity map), nojit (no shift), badjit (the shift's other sign)."""
import sys, os, subprocess, tempfile, struct
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gl_run as G
from gl_run import *
G.FMT.update({'rgb10a2': (GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, np.uint32, 1), 'r16': (GL_R16, GL_RED, GL_UNSIGNED_SHORT, np.uint16, 1)})
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp', 'gpu', 'shader', 'deko3d', '')
exe, scene, frames, w, h, ow, oh = sys.argv[1], *map(int, sys.argv[2:8])
png = sys.argv[8] if len(sys.argv) > 8 else None
opt = os.environ.get('OPT', '')

data = os.path.join(tempfile.mkdtemp(), 'f.bin')
subprocess.run([exe, data, str(scene), str(frames), str(w), str(h), str(ow), str(oh)], check=True)
raw = np.fromfile(data, np.float32).reshape(frames, 32 + 2 + 52)

SCENE = '''#version 460
layout(std140, binding = 0) uniform U { mat4 inv; mat4 vp; mat4 vpb; vec4 eye; vec4 size; vec4 jit; vec4 ball; vec4 ballb; };
layout(location = 0) out vec4 o_c; layout(location = 1) out float o_d; layout(location = 2) out vec4 o_v;
float h2(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
vec2 place(mat4 m, vec3 p) { vec4 c = m * vec4(p, 1.0); return vec2(0.5 + 0.5 * c.x / c.w, 0.5 - 0.5 * c.y / c.w); }
void main() {
    vec2 uv = (gl_FragCoord.xy - jit.xy) / size.xy;
    vec2 n = vec2(2.0 * (uv.x - 0.5 * size.z) - 1.0, 1.0 - 2.0 * (uv.y - 0.5 * size.w));
    vec4 f = inv * vec4(n, 0.5, 1.0); vec3 dir = normalize(f.xyz / f.w - eye.xyz);
    float t = 1e9; vec3 c = mix(vec3(0.55, 0.7, 0.95), vec3(0.2, 0.4, 0.8), clamp(dir.y * 2.0, 0.0, 1.0)); int what = 0;
    float g = -eye.y / dir.y; // the ground
    if (g > 0.0 && g < 1500.0) { t = g; what = 1; vec2 p = eye.xz + dir.xz * g; vec2 q = floor(p);
        float line = max(step(0.93, fract(p.x)), step(0.93, fract(p.y)));
        c = mix(vec3(0.25, 0.45, 0.2), vec3(0.75, 0.7, 0.5), h2(q)) * (1.0 - 0.6 * line); }
    // posts, each a thin box a few metres apart, and beams between them
    for (int i = 0; i < 40; i++) for (int s = -1; s <= 1; s += 2) {
        vec3 a = vec3(float(s) * 6.0 + eye.x * 0.0, 2.0, -4.0 - 4.0 * float(i)), e = vec3(0.06, 2.0, 0.06);
        for (int k = 0; k < 2; k++) {
            if (k == 1) { a.y = 3.9; a.z -= 2.0; e = vec3(0.04, 0.04, 2.0); }
            vec3 lo = (a - e - eye.xyz) / dir, hi = (a + e - eye.xyz) / dir; vec3 mn = min(lo, hi), mx = max(lo, hi);
            float x = max(mn.x, max(mn.y, mn.z)), y = min(mx.x, min(mx.y, mx.z));
            if (x > 0.0 && x < y && x < t) { t = x; what = 1; c = k == 0 ? vec3(0.9, 0.85, 0.8) * (0.6 + 0.4 * float(x == mn.x)) : vec3(0.75, 0.15, 0.1); } } }
    vec3 o = eye.xyz - ball.xyz; float b = dot(o, dir), q = b * b - dot(o, o) + ball.w * ball.w;
    vec3 p = eye.xyz + dir * t;
    if (q > 0.0 && -b - sqrt(q) > 0.0 && -b - sqrt(q) < t) { t = -b - sqrt(q); what = 2; p = eye.xyz + dir * t; vec3 nn = (p - ball.xyz) / ball.w;
        c = mix(vec3(0.1, 0.2, 0.9), vec3(1.0, 0.9, 0.2), step(0.5, fract(nn.x * 4.0))) * (0.5 + 0.5 * nn.y); }
    if (what == 0) p = eye.xyz + dir * 5000.0;
    o_c = vec4(c, 1.0);
    vec4 clip = vp * vec4(p, 1.0); o_d = what == 0 ? 0.0 : 1.0 - clip.z / clip.w;
    vec2 before = place(vpb, what == 2 ? p - ball.xyz + ballb.xyz : p) + 0.5 * size.zw;
    vec2 v = clamp(uv - before, -1.0, 1.0) * 0.5 + 0.5; vec2 k = v * 255.0; // ps_7C6A695E's form
    o_v = vec4(trunc(k.x) / 255.0, fract(k.x), trunc(k.y) / 255.0, fract(k.y));
}'''
MVS = '#version 460\nout gl_PerVertex { vec4 gl_Position; };\nvoid main() { vec2 t = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(t * 2.0 - 1.0, 0.0, 1.0); }'
scene_prog = program(SCENE, vs=MVS)
progs = {n: program(text_of(D + 'fsr3_%s_ps.glsl' % n), vs=MVS) for n in ('prepare', 'change', 'mip', 'change2', 'state', 'instability', 'accumulate', 'sharpen')}
mako = program(text_of(D + 'mako_gather_ps.glsl'))
def compute(n):
    q = glCreateProgram(); glAttachShader(q, shader(GL_COMPUTE_SHADER, text_of(D + n))); glLinkProgram(q)
    assert glGetProgramiv(q, GL_LINK_STATUS), glGetProgramInfoLog(q); return q
moved_prog = compute('fsr3_moved_cs.glsl')

def matrices(i):
    m = raw[i, :32].reshape(2, 4, 4).astype(np.float64); p, v = m[0].T, m[1].T
    eye = -v[:3, :3].T @ v[:3, 3]
    return p @ v, eye
def ball(i):
    x = -2.0 + (0.22 * i if scene & 2 else 0.0)
    c = matrices(i)[1] if scene & 1 else np.zeros(3)
    return np.array([x + c[0], 1.2, -9.0 + c[2], 1.0])
def scene_ubo(i, W, H, jit):
    vp, eye = matrices(i); vpb = matrices(max(i - 1, 0))[0]
    f = [np.linalg.inv(vp).T.ravel(), vp.T.ravel(), vpb.T.ravel(), np.append(eye, 1.0), [W, H, 1.0 / w, 1.0 / h], [jit[0], jit[1], 0, 0], ball(i), ball(max(i - 1, 0))]
    return np.concatenate([np.asarray(x, np.float64).ravel() for x in f]).astype(np.float32)

P, L, B = sampler(False), sampler(True), sampler(True, 'border')
def tex(W, H, f): return texture(np.zeros((H, W, FMT[f][4]), FMT[f][3]), f)
half = lambda n: (n + 1) // 2
w2, h2_, w4, h4 = half(w), half(h), half(half(w)), half(half(h)); w8, h8 = half(w4), half(h4)
pair = lambda W, H, f: [tex(W, H, f), tex(W, H, f)]
luma, tone, acc, kept = pair(w, h, 'r16f'), pair(w, h, 'r16f'), pair(w, h, 'r8'), pair(w, h, 'rgba8')
hist, held = pair(ow, oh, 'rgb10a2'), pair(ow, oh, 'r16')
mvz, ycc, state, lock, lo, hi, inst = tex(w, h, 'rgba16f'), tex(w, h, 'rgb10a2'), tex(w, h, 'rgba8'), tex(w, h, 'r8'), tex(w, h, 'rgb10a2'), tex(w, h, 'rgb10a2'), tex(w, h, 'r8')
gap, change, gap4, gap8 = tex(w2, h2_, 'rg16f'), tex(w2, h2_, 'rg16f'), tex(w4, h4, 'rg16f'), tex(w8, h8, 'rg16f')
col, dep, junk = tex(w, h, 'rgba8'), tex(w, h, 'r32f'), tex(w, h, 'rgba8')
vw, vh = 640, 360
vcol, vdep, vel = tex(vw, vh, 'rgba8'), tex(vw, vh, 'r32f'), tex(vw, vh, 'rgba8')
out = tex(ow, oh, 'rgba8'); mk = tex(ow, oh, 'rgba8')
ssbo = int(glGenBuffers(1)); glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo); glBufferData(GL_SHADER_STORAGE_BUFFER, w * h * 4, np.full(w * h, 0xFFFFFFFF, np.uint32), GL_DYNAMIC_DRAW)
SS = 4
big = tex(ow * SS, oh * SS, 'rgba8'); bigd, bigv = tex(ow * SS, oh * SS, 'r32f'), tex(ow * SS, oh * SS, 'rgba8')

fbos = {}
vao = glGenVertexArrays(1); glBindVertexArray(vao)
def ubo(binding, d, cache={}):
    if binding not in cache: cache[binding] = int(glGenBuffers(1))
    d = np.ascontiguousarray(d); glBindBuffer(GL_UNIFORM_BUFFER, cache[binding]); glBufferData(GL_UNIFORM_BUFFER, d.nbytes, d, GL_DYNAMIC_DRAW); glBindBufferBase(GL_UNIFORM_BUFFER, binding, cache[binding])
def go(prog, W, H, targets, textures=()):
    k = tuple(targets)
    if k not in fbos:
        fbos[k] = int(glGenFramebuffers(1)); glBindFramebuffer(GL_FRAMEBUFFER, fbos[k])
        for i, t in enumerate(k): glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, t, 0)
        glDrawBuffers(len(k), [GL_COLOR_ATTACHMENT0 + i for i in range(len(k))])
    glBindFramebuffer(GL_FRAMEBUFFER, fbos[k]); glViewport(0, 0, W, H); glUseProgram(prog); glDisable(GL_BLEND)
    for i, (t, s) in enumerate(textures): glBindTextureUnit(i, t); glBindSampler(i, s)
    glDrawArrays(GL_TRIANGLES, 0, 3)
def get(t, W, H, f='rgba8'):
    internal, form, typ, dt, n = FMT[f]
    glPixelStorei(GL_PACK_ALIGNMENT, 1); a = np.empty((H, W, n), dt); glBindTexture(GL_TEXTURE_2D, t); glGetTexImage(GL_TEXTURE_2D, 0, form, typ, a); return a
def psnr(a, b, m=None):
    d = (a.astype(np.float64) - b) ** 2
    d = d[m] if m is not None else d
    return 10 * np.log10(255 ** 2 / max(d.mean(), 1e-9))

results = []; side = 0; previous = None; shake = []
for i in range(frames):
    jit = raw[i, 32:34]; k = raw[i, 34:]
    if 'nojit' in opt: jit = jit * 0; k = k.copy(); k[8:12] = 0; k[40:42] = -0.5; k[44:46] = 0
    if 'badjit' in opt: jit = -jit
    if 'novel' in opt: k = k.copy(); k[15] = 0
    ubo(0, scene_ubo(i, w, h, jit)); go(scene_prog, w, h, [col, dep, junk])
    ubo(0, scene_ubo(i, vw, vh, [0, 0])); go(scene_prog, vw, vh, [vcol, vdep, vel])
    n, b = 1 - side, side
    ubo(5, k)
    go(progs['prepare'], w, h, [mvz, ycc, luma[n], tone[n]], [(dep, P), (col, P), (vel, P)])
    ubo(0, np.array([w, h, int(k[19]), 0, 0, 0, 0, 0], np.uint32)); glUseProgram(moved_prog); glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo)
    glBindTextureUnit(0, mvz); glBindSampler(0, P); glDispatchCompute((w + 7) // 8, (h + 7) // 8, 1); glMemoryBarrier(GL_ALL_BARRIER_BITS)
    ubo(5, k)
    go(progs['change'], w2, h2_, [gap], [(tone[n], L), (tone[b], L), (mvz, P)])
    go(progs['mip'], w4, h4, [gap4], [(gap, L)]); go(progs['mip'], w8, h8, [gap8], [(gap4, L)])
    go(progs['change2'], w2, h2_, [change], [(gap, L), (gap4, L), (gap8, L), (mvz, P)])
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 12, ssbo)
    go(progs['state'], w, h, [state, acc[n], lock, lo, hi], [(mvz, P), (luma[n], L), (change, L), (acc[b], L), (ycc, L)])
    go(progs['instability'], w, h, [inst, kept[n]], [(mvz, P), (state, L), (luma[n], L), (kept[b], L)])
    go(progs['accumulate'], ow, oh, [hist[n], held[n]], [(ycc, L), (hist[b], L), (mvz, P), (state, L), (inst, L), (lock, P), (held[b], L), (change, L), (lo, P), (hi, P)])
    go(progs['sharpen'], ow, oh, [out], [(hist[n], B)])
    side = n
    if i < frames - 6: continue
    ubo(0, scene_ubo(i, ow * SS, oh * SS, [0, 0])); go(scene_prog, ow * SS, oh * SS, [big, bigd, bigv])
    truth = get(big, ow * SS, oh * SS)[..., :3].reshape(oh, SS, ow, SS, 3).astype(np.float32).mean((1, 3))
    ours = get(out, ow, oh)[..., :3]
    ubo(5, np.frombuffer(struct.pack('<4f2I2f', 1 / w, 1 / h, w, h, 0, 0, 0.8, 1 / 32), np.uint32))
    ubo(0, scene_ubo(i, w, h, [0, 0])); go(scene_prog, w, h, [col, dep, junk]); go(mako, ow, oh, [mk], [(col, L)])
    m = get(mk, ow, oh)[..., :3]
    # the ball's place
    ubo(0, scene_ubo(i, ow, oh, [0, 0]))
    vp, eye = matrices(i); q = vp @ np.append(ball(i)[:3], 1); cx, cy = (0.5 + 0.5 * q[0] / q[3]) * ow, (0.5 - 0.5 * q[1] / q[3]) * oh
    r = ow * 1.6 / (16 / 9) / 2 / q[3] * 1.15; yy, xx = np.mgrid[0:oh, 0:ow]; mask = (xx - cx) ** 2 + (yy - cy) ** 2 < r * r
    results.append((psnr(ours, truth), psnr(m, truth), psnr(ours, truth, mask), psnr(m, truth, mask)))
    if previous is not None: shake.append((np.abs(ours.astype(int) - previous[0]).max(-1) > 3).mean() * 100); 
    previous = (ours.astype(int),)
    if png and i == frames - 1:
        from PIL import Image
        for nme, a in (('ours', ours), ('mako', m), ('truth', truth)): Image.fromarray(np.clip(a + 0.5 if a.dtype != np.uint8 else a, 0, 255).astype(np.uint8)).save(os.path.join(png, f'fsr3_{scene}{opt}_{nme}.png'))
r = np.array(results).mean(0)
print(f'scene {scene} {w}x{h} to {ow}x{oh} {opt}: PSNR to the truth: FSR 3.1 {r[0]:.2f}, MAKO of one frame {r[1]:.2f}; around the ball {r[2]:.2f}, {r[3]:.2f}; pixels that change by more than 3 a frame {np.mean(shake):.2f} %')
