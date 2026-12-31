"""Runs the port's GLSL (UnleashedRecomp/gpu/shader/deko3d) on a Windows PC's GPU (hidden window, GL 4.6), to compare what shaders draw. Needs
numpy and PyOpenGL. dk_h2op, a built-in of this tree's uam, is written out in halves; bindless handles go through a table."""
import ctypes as C, re, os
from ctypes import wintypes as W
import numpy as np
import OpenGL
OpenGL.ERROR_CHECKING = True
user, gdi, wgl, kernel = C.windll.user32, C.windll.gdi32, C.windll.opengl32, C.windll.kernel32
user.CreateWindowExW.restype = W.HWND; user.GetDC.restype = W.HDC; user.GetDC.argtypes = [W.HWND]
user.CreateWindowExW.argtypes = [W.DWORD, W.LPCWSTR, W.LPCWSTR, W.DWORD, C.c_int, C.c_int, C.c_int, C.c_int, W.HWND, W.HMENU, W.HINSTANCE, W.LPVOID]
wgl.wglCreateContext.restype = C.c_void_p; wgl.wglCreateContext.argtypes = [W.HDC]
wgl.wglMakeCurrent.argtypes = [W.HDC, C.c_void_p]; wgl.wglGetProcAddress.restype = C.c_void_p; wgl.wglGetProcAddress.argtypes = [C.c_char_p]
class PFD(C.Structure):
    _fields_ = [('nSize', W.WORD), ('nVersion', W.WORD), ('dwFlags', W.DWORD), ('iPixelType', C.c_byte), ('cColorBits', C.c_byte), ('rest', C.c_byte * 30)]
gdi.ChoosePixelFormat.argtypes = [W.HDC, C.POINTER(PFD)]; gdi.SetPixelFormat.argtypes = [W.HDC, C.c_int, C.POINTER(PFD)]
hwnd = user.CreateWindowExW(0, 'STATIC', 'glrun', 0, 0, 0, 16, 16, None, None, None, None)
dc = user.GetDC(hwnd)
p = PFD(); p.nSize = 40; p.nVersion = 1; p.dwFlags = 0x4 | 0x20 | 0x1; p.cColorBits = 32
gdi.SetPixelFormat(dc, gdi.ChoosePixelFormat(dc, C.byref(p)), C.byref(p))
rc = wgl.wglCreateContext(dc); wgl.wglMakeCurrent(dc, rc)
make = C.WINFUNCTYPE(C.c_void_p, W.HDC, C.c_void_p, C.POINTER(C.c_int))(wgl.wglGetProcAddress(b'wglCreateContextAttribsARB'))
rc2 = make(dc, None, (C.c_int * 7)(0x2091, 4, 0x2092, 6, 0x9126, 1, 0)); wgl.wglMakeCurrent(dc, rc2)
from OpenGL.GL import *
_h = lambda name, res, *a: C.WINFUNCTYPE(res, *a)(wgl.wglGetProcAddress(name))
getHandle = _h(b'glGetTextureSamplerHandleARB', C.c_uint64, C.c_uint, C.c_uint)
resident = _h(b'glMakeTextureHandleResidentARB', None, C.c_uint64)

FMT = {'rgba8': (GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, np.uint8, 4), 'rgba16f': (GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, np.float16, 4),
       'r32f': (GL_R32F, GL_RED, GL_FLOAT, np.float32, 1), 'rg16f': (GL_RG16F, GL_RG, GL_HALF_FLOAT, np.float16, 2),
       'rgba32f': (GL_RGBA32F, GL_RGBA, GL_FLOAT, np.float32, 4), 'r16f': (GL_R16F, GL_RED, GL_HALF_FLOAT, np.float16, 1),
       'r8': (GL_R8, GL_RED, GL_UNSIGNED_BYTE, np.uint8, 1), 'rgba16': (GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT, np.uint16, 4),
       'd32f': (GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, np.float32, 1), 'rg8': (GL_RG8, GL_RG, GL_UNSIGNED_BYTE, np.uint8, 2),
       'r11g11b10f': (GL_R11F_G11F_B10F, GL_RGB, GL_FLOAT, np.float32, 3)}

def texture(a, fmt):
    internal, form, typ, dt, n = FMT[fmt]
    a = np.ascontiguousarray(a, dtype=dt)
    t = glGenTextures(1); glBindTexture(GL_TEXTURE_2D, t)
    glTexStorage2D(GL_TEXTURE_2D, 1, internal, a.shape[1], a.shape[0])
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1)
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, a.shape[1], a.shape[0], form, typ, a)
    return int(t)

_samplers = {}
_resident = set()
def sampler(linear=True, wrap='clamp'):
    k = (linear, wrap)
    if k not in _samplers:
        s = glGenSamplers(1)
        f = GL_LINEAR if linear else GL_NEAREST
        glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, f); glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, f)
        w = {'clamp': GL_CLAMP_TO_EDGE, 'wrap': GL_REPEAT, 'border': GL_CLAMP_TO_BORDER}[wrap]
        glSamplerParameteri(s, GL_TEXTURE_WRAP_S, w); glSamplerParameteri(s, GL_TEXTURE_WRAP_T, w)
        _samplers[k] = int(s)
    return _samplers[k]

H2 = '''
vec2 dkp_v(uint x, uint sw) { if (sw == 1u) return vec2(uintBitsToFloat(x)); vec2 v = unpackHalf2x16(x); return sw == 0u ? v : sw == 2u ? v.xx : v.yy; }
uint dk_h2op(uint ctl, uint a, uint b, uint c) { // uam patch 15: HADD2, HMUL2, HFMA2
  if (ctl == 32768u) return packHalf2x16(vec2(uintBitsToFloat(a), uintBitsToFloat(b)));
  uint kind = ctl & 3u;
  vec2 x = dkp_v(a, (ctl >> 2) & 3u), y = dkp_v(b, (ctl >> 4) & 3u), z = dkp_v(c, (ctl >> 10) & 3u);
  if (kind != 2u) { if ((ctl & 256u) != 0u) x = abs(x); if ((ctl & 512u) != 0u) y = abs(y); }
  vec2 r;
  if (kind == 0u) r = ((ctl & 64u) != 0u ? -x : x) + ((ctl & 128u) != 0u ? -y : y);
  else { if (((ctl >> 6) & 1u) != ((ctl >> 7) & 1u)) x = -x; r = kind == 1u ? x * y : fma(x, y, (ctl & 4096u) != 0u ? -z : z); }
  if ((ctl & 65536u) != 0u) r = clamp(r, 0.0, 1.0);
  if ((ctl & 16384u) != 0u) return floatBitsToUint(unpackHalf2x16(packHalf2x16(r)).x);
  return packHalf2x16(r); }
'''
VS = '''#version 460
out gl_PerVertex { vec4 gl_Position; };
layout(location = 0) out vec4 o0; layout(location = 1) out vec4 o1;
void main() { vec2 t = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); o0 = vec4(t%s); o1 = vec4(t, 0, 1); gl_Position = vec4(t * 2.0 - 1.0, 0.0, 1.0); }'''

def text_of(path, defs=(), h2=False):
    t = open(path, encoding='utf-8').read().replace('\r', '')
    t = re.sub(r'^//#include "([\w.]+)"$', lambda m: open(os.path.join(os.path.dirname(path), m.group(1)), encoding='utf-8').read(), t, flags=re.M)
    head, rest = t.split('\n', 1)
    ext = '#extension GL_ARB_bindless_texture : require\n' if 'bindless' in t else ''
    rest = rest.replace('#extension GL_ARB_bindless_texture : require', '')
    return head + '\n' + ext + ''.join(f'#define {a} {b}\n' for a, b in defs) + (H2 if 'dk_h2op' in t else '') + rest

def shader(stage, src):
    s = glCreateShader(stage); glShaderSource(s, src); glCompileShader(s)
    if not glGetShaderiv(s, GL_COMPILE_STATUS):
        raise RuntimeError(glGetShaderInfoLog(s).decode()[:3000])
    return s

def program(frag, coords=2, vs=None):
    """frag: GLSL text. Handles written dkh(t, s) mean texture t, sampler s: replaced by a table of real handles."""
    frag = re.sub(r'^#define dkh\(t, s\).*$', 'layout(std140, binding = 9) uniform DkhTable { uvec4 dkh_table[32]; };\n#define dkh(t, s) dkh_table[uint(t) & 31u].xy', frag, flags=re.M)
    frag = re.sub(r'textureSize\(sampler2D\(uvec2\(uint\((\w+)\), 0u\)\), 0\)', r'textureSize(sampler2D(dkh_table[uint(\1) & 31u].xy), 0)', frag)
    q = glCreateProgram()
    glAttachShader(q, shader(GL_VERTEX_SHADER, vs or VS % (', 0.0, 1.0' if coords == 2 else '')))
    glAttachShader(q, shader(GL_FRAGMENT_SHADER, frag)); glLinkProgram(q)
    if not glGetProgramiv(q, GL_LINK_STATUS):
        raise RuntimeError(glGetProgramInfoLog(q).decode()[:3000])
    return q

def draw(prog, size, outs, textures=(), table=(), ubos=None, blend=None, into=None, mask=None):
    """outs: formats. textures: [(tex, sampler)] on units 0..; table: [(tex, sampler)] for bindless handles; ubos {binding: float32/bytes}."""
    w, h = size
    fbo = glGenFramebuffers(1); glBindFramebuffer(GL_FRAMEBUFFER, fbo)
    ts = into or [texture(np.zeros((h, w, FMT[f][4]), FMT[f][3]), f) for f in outs]
    bufs = []
    for i, t in enumerate(ts):
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, t, 0); bufs.append(GL_COLOR_ATTACHMENT0 + i)
    glDrawBuffers(len(bufs), bufs)
    assert glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE
    vao = glGenVertexArrays(1); glBindVertexArray(vao); glViewport(0, 0, w, h); glUseProgram(prog)
    for i, (t, s) in enumerate(textures):
        glBindTextureUnit(i, t); glBindSampler(i, s)
    made = []
    ubos = dict(ubos or {})
    if table:
        a = np.zeros((32, 4), np.uint32)
        for i, (t, s) in enumerate(table):
            hd = getHandle(t, s)
            if hd not in _resident:
                _resident.add(hd); resident(hd)
            a[i, 0], a[i, 1] = hd & 0xFFFFFFFF, hd >> 32
        ubos[9] = a
    for b, data in ubos.items():
        d = np.ascontiguousarray(data); u = glGenBuffers(1); made.append(u)
        glBindBuffer(GL_UNIFORM_BUFFER, u); glBufferData(GL_UNIFORM_BUFFER, d.nbytes, d, GL_STATIC_DRAW); glBindBufferBase(GL_UNIFORM_BUFFER, b, u)
    if blend:
        glEnable(GL_BLEND); glBlendFunc(*blend)
    else:
        glDisable(GL_BLEND)
    glColorMask(*(mask or (True,) * 4))
    glDrawArrays(GL_TRIANGLES, 0, 3)
    glColorMask(True, True, True, True); glDisable(GL_BLEND)
    out = []
    for i, f in enumerate(outs):
        internal, form, typ, dt, n = FMT[f]
        glReadBuffer(GL_COLOR_ATTACHMENT0 + i); glPixelStorei(GL_PACK_ALIGNMENT, 1)
        raw = glReadPixels(0, 0, w, h, form, typ)
        out.append(np.frombuffer(raw, dt).reshape(h, w, -1).copy() if isinstance(raw, bytes) else np.array(raw, dt).reshape(h, w, -1))
    glDeleteFramebuffers(1, [fbo]); glDeleteBuffers(len(made), made) if made else None
    return out, ts

if __name__ == '__main__':
    print(glGetString(GL_RENDERER).decode(), glGetString(GL_VERSION).decode())
