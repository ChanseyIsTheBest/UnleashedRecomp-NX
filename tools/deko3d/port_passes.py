#!/usr/bin/env python3
"""GLSL passes for this port's shaders, beside the base's (deko3d_glsl_opt.py, which stays the base's file).

pack_shaders.py --passes takes the names of both; these run after the base's. Each takes a shader's GLSL as SPIRV-Cross wrote it from
XenosRecomp's SPIR-V and gives it back unchanged where it does not find exactly the form it knows. STAGE_OF: 'vert', 'frag' or None for both.
"""
import re

import deko3d_glsl_opt as base

# ---------------------------------------------------------------------------------------------------------------------
# pass: vsdrop - vertex shader outputs that nothing reads are not written

OUT = re.compile(r'^layout\(location = (\d+)\) out vec4 (\w+);$', re.M)
UNUSED_CONSTANTS = (1, 2, 3)  # shader_common.h, SPEC_CONSTANT_UNUSED_OUTPUT_COMPONENT_COUNT: 4 bits a location, 8 locations each


def constant_name(text, number):
    """(text, the name the text gives specialization constant `number`); declared if it was not."""
    m = re.search(r'^const uint (\w+) = SPIRV_CROSS_CONSTANT_ID_%d;$' % number, text, re.M)
    if m:
        return text, m.group(1)
    name = f'dk_constant{number}'
    return base.insert_before_main(text, f'#ifndef SPIRV_CROSS_CONSTANT_ID_{number}\n#define SPIRV_CROSS_CONSTANT_ID_{number} 0u\n#endif\n'
                                         f'const uint {name} = SPIRV_CROSS_CONSTANT_ID_{number};\n'), name


def pass_vsdrop(text):
    """The base's vsout (banjo-nx, its constant 905) with this port's own constants 1-3, which name the output components that the
    pipeline's pixel shader does not read (all of them without one): the translated shader writes 0 there, which leaves the exports
    themselves, 19 of 4 words a vertex. With this they go too: each component's write stands under its bit. No other constant and no
    other variants are needed, so the pass vsout is not used beside it. Exact: what is no longer written is what nothing reads."""
    span = base.main_span(text)
    outs = [(int(m.group(1)), m.group(2)) for m in OUT.finditer(text) if int(m.group(1)) < 8 * len(UNUSED_CONSTANTS)]
    if not span or not outs or re.search(r'(?<![\w.])return\b', text[span[0]:span[1]]):
        return text
    body = text[span[0]:span[1]]
    names = {}
    for location, name in outs:
        writes = list(re.finditer(r'^    ' + name + r' = (\w+|vec4\([-+.\de, ]*\));$', body, re.M))
        if len(writes) != 1 or len(re.findall(r'(?<![\w.])' + name + r'\b', body)) != 1:
            continue  # read back, or written in another form: all of it stays
        if location // 8 not in names:
            text, names[location // 8] = constant_name(text, UNUSED_CONSTANTS[location // 8])
        value = writes[0].group(1)
        body = body.replace(writes[0].group(0), '\n'.join(
            f'    if (({names[location // 8]} & {1 << (location % 8 * 4 + i)}u) == 0u) {{ {name}.{c} = {value}.{c}; }}' for i, c in enumerate('xyzw')))
    span = base.main_span(text)
    return text[:span[0]] + body + text[span[1]:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: twice - the loop around every vertex shader, written out

LOOP = re.compile(r'^    SPIRV_CROSS_UNROLL\n    for \(int (\w+) = 0; \1 < 2; ((?:\w+ = \w+, )*)\1\+\+\)\n    \{\n', re.M)


def leaves_loop(body):
    """True if a jump in a loop's body can belong to that loop (or leaves the function): jumps in loops inside it do not count."""
    while True:
        m = re.search(r'^( *)(?:do|(?:for|while) \(.*\))\n\1\{\n', body, re.M)
        if not m:
            return re.search(r'\b(?:continue|break)\b', body) is not None
        end = base.matching(body, m.end() - 2, '{', '}')
        if end < 0 or re.search(r'\b(?:return|discard)\b', body[m.start():end]):
            return True
        body = body[:m.start()] + re.sub(r'^ while\(false\);', '', body[end + 1:])


NAME = re.compile(r'(?<![\w.])[A-Za-z_]\w*')


def statements(body):
    """The statements of a block whose own lines are indented by 8, as text: a line, or the lines up to the end of a block
    (`else` and `while(false);` with it). None if a line does not fit."""
    out, depth, current = [], 0, ''
    lines = body.split('\n')[:-1]
    for i, line in enumerate(lines):
        current += line + '\n'
        if not line.startswith('        '):
            return None
        depth += line.count('{') - line.count('}')
        following = lines[i + 1].strip() if i + 1 < len(lines) else ''
        if depth == 0 and (line.endswith(';') or (line == '        }' and following != 'else')):
            out.append(current)
            current = ''
    return out if not current and depth == 0 else None


def assigned(statement):
    """Every name a statement declares or writes to (whole, a component, an element), loop headers too."""
    return (set(re.findall(r'(?<![\w.])(\w+)(?:\[[^\[\]=;]*\]|\.\w+)*(?: (?:[-+*/%&|^]|<<|>>)?=(?!=)|\+\+|--)', statement)) |
            set(re.findall(r'(?:\+\+|--)(\w+)', statement)) | set(re.findall(r'^ *(?:const )?\w+ (\w+)(?:\[[^=;]*\])?;', statement, re.M)))


def split_by_pass(parts, varying):
    """(the statements that are the same in both passes of the loop, those that are not), or None. `varying`: the names that differ."""
    writes, reads = [assigned(s) for s in parts], [set(NAME.findall(s)) for s in parts]
    varying, different = set(varying), set()
    while True:
        more = {i for i in range(len(parts)) if i not in different and (reads[i] & varying or writes[i] & varying)}
        if not more:
            break
        different |= more
        for i in more:
            varying |= writes[i]
    for i in different:  # what it reads from the others has to be finished by then
        if any(writes[k] & reads[i] for k in range(i + 1, len(parts)) if k not in different):
            return None
    return [s for i, s in enumerate(parts) if i not in different], [s for i, s in enumerate(parts) if i in different]


def pass_twice(text):
    """XenosRecomp puts a mesh's vertex shader into `for (i = 0; i < 2; i++)`: with the reversed depth of the scene's pass (constant 0,
    bit 4) the first pass gives the position with the reversed projection and the second everything else with the game's own; without
    it (shadow maps) the first is skipped. The HLSL asks for unrolling ([unroll]); uam does not do it: it ran the whole shader twice, with
    every output held in registers around the loop (81 to 111 of them). Here the statements that do not depend on i stand once and the
    others twice, with i written in. The same operations on the same values; uam may now fuse a product and a sum that it kept apart
    across the loop (check_passes.py: the last bits of one shader's position)."""
    m = LOOP.search(text)
    if not m or LOOP.search(text, m.end()):
        return text
    end = base.matching(text, m.end() - 2, '{', '}')
    if end < 0 or text[end - 5:end] != '\n    ':
        return text
    body = text[m.end():end - 4]
    index, carried = m.group(1), [x for x in m.group(2).split(', ') if x]
    skip = re.search(r'^        if \((\w+)\)\n        \{\n((?:            \w+ = \w+;\n)*)            continue;\n        \}\n', body, re.M)
    if not skip or re.search(r'\b(?:return|discard)\b', body) or leaves_loop(body.replace(skip.group(0), '')):
        return text
    if re.search(r'\b' + index + r'\b(?! == 0;)', body):
        return text  # the index is used for more than the test for the first pass
    writing = {f for f, args in re.findall(r'^\w+ (\w+)\((.*)\)$', text, re.M) if re.search(r'\b(?:out|inout) ', args)}
    if (writing | {'modf', 'frexp', 'imageStore'}) & set(NAME.findall(body)):
        return text  # a call that writes to its arguments: assigned() does not see it
    before, after = statements(body[:skip.start()]), statements(body[skip.end():])
    parts = before is not None and after is not None and split_by_pass(
        after, {index} | {x.split(' = ')[0] for x in carried} | assigned(skip.group(2)).union(*(assigned(s) for s in before)))
    if not parts:
        return text
    out = '    {\n' + ''.join(parts[0])
    for i in range(2):
        copy = lambda s: re.sub(r'\b' + index + r'\b', str(i), s)
        out += ('        {\n' + copy(''.join(before)) + f'        if ({skip.group(1)})\n        {{\n{skip.group(2)}        }}\n        else\n        {{\n' +
                copy(''.join(parts[1])) + '        }\n' + ''.join(f'        {x};\n' for x in carried) + '        }\n')
    return text[:m.start()] + out + '    }\n' + text[end + 2:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: zeroopaque - for check_passes.py only: the other side of the comparison for the base's pass negabs

def pass_zeroopaque(text):
    """The base's negabs writes `-abs(r) > 0`, which the Xbox 360's shader compiler makes a zero with, as false. That is what it means,
    for a NaN too, but not what came out before for one: the GLSL compiler makes `not (-abs(r) > 0)` into `-abs(r) <= 0`, false for a
    NaN. Here it is `floatBitsToInt(abs(r)) < 0`: the same meaning, which nothing folds and nothing negates wrongly.
    check_passes.py --base-passes ...,zeroopaque --passes ...,negabs finds no difference, with NaNs among the inputs."""
    span = base.main_span(text)
    if not span:
        return text
    body = text[span[0]:span[1]]
    is_abs = {name for name in re.findall(r'^ *float (\w+) = abs\(', body, re.M)
              if len(re.findall(r'(?<![\w.])' + name + r' (?:[-+*/]?)=(?!=)', body)) == 1}
    out, at = '', 0
    for m in re.finditer(r'\(-(abs\(|\w+\))', body):
        if m.start() < at or (m.group(1) != 'abs(' and m.group(1)[:-1] not in is_abs):
            continue
        end = base.matching(body, m.end() - 1, '(', ')') + 1 if m.group(1) == 'abs(' else m.end() - 1
        if end > 0 and re.compile(r'\) > 0\.0(?![\d.e])').match(body, end):
            out += body[at:m.start()] + f'(floatBitsToInt({body[m.start(1):end]}) < 0)'
            at = end + len(') > 0.0')
    return text[:span[0]] + out + body[at:] + text[span[1]:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: swapsel - texture coordinates with swapped halves without a branch

SWAPPED = re.compile(r'^( *)(vec4 (\w+);)\n\1if \((\((?:\w+|floatBitsToUint\(\w+\._m0\[\d+\]\.\w\)) & \d+u\) != 0u)\)\n\1\{\n\1    \3 = (\w+)\.yxwz;\n\1\}\n\1else\n\1\{\n\1    \3 = \5;\n\1\}$', re.M)


def pass_swapsel(text):
    """A vertex declaration's 16-bit texture coordinates have x and y (z and w) the other way round, which the shared constant
    g_SwappedTexcoords says, one bit an input. The translator tests it with a branch for every coordinate, both sides of which fetch the
    same words. A select instead: one fetch and no branch. Exact."""
    return SWAPPED.sub(lambda m: f'{m.group(1)}vec4 {m.group(3)} = mix({m.group(5)}, {m.group(5)}.yxwz, bvec4({m.group(4)}));', text)


# ---------------------------------------------------------------------------------------------------------------------
# pass: revz - the reversed depth's matrix written out

REVERSED = re.compile(r'mat4\(vec4\(1\.0, 0\.0, 0\.0, 0\.0\), vec4\(0\.0, 1\.0, 0\.0, 0\.0\), vec4\(0\.0, 0\.0, -1\.0, 0\.0\), vec4\(0\.0, 0\.0, 1\.0, 1\.0\)\)'
                      r' \* mat4\((\w+\._m0\[\d+\])\.xyzw, (\w+\._m0\[\d+\])\.xyzw, (\w+\._m0\[\d+\])\.xyzw, (\w+\._m0\[\d+\])\.xyzw\)')


def pass_revz(text):
    """The projection times the matrix that reverses depth: x, y and w stay and z becomes w - z in each of the four constants. The
    compiler finds that out after it has given the constants registers, and leaves a move for every component. Exact."""
    return REVERSED.sub(lambda m: 'mat4(' + ', '.join(f'vec4({c}.xy, {c}.w - {c}.z, {c}.w)' for c in m.groups()) + ')', text)


# ---------------------------------------------------------------------------------------------------------------------
# pass: bones - a bone's index and range test once, not once for each of its three rows

BONE_ROWS, BONE_AT = 228, 28  # The palette: constants 28 to 255, three rows a bone.
_INDEX = re.compile(r'^( *)int (\w+) = int\(clamp\(floor\((.+) \+ 0\.5\), -256\.0, 255\.0\)\);$', re.M)


def _bone_number(text, single, expression, depth=0):
    """The unsigned integer whose value the float expression has exactly, as GLSL; None if it is anything else."""
    e = expression.strip()
    while e.startswith('(') and base.matching(e, 0, '(', ')') == len(e) - 1:
        e = e[1:-1].strip()
    if depth > 8:
        return None
    m = re.fullmatch(r'(\w+)(?:\.([xyzw]))?', e)
    if m:
        value = single(m.group(1))
        if value is None:
            return None
        if m.group(2) is None:
            return _bone_number(text, single, value, depth + 1)
        whole = re.fullmatch(r'vec4\((\w+)(?:\.([xyzw]{4}))?\)', value)
        if whole and re.search(r'^layout\(location = \d+\) in uvec4 ' + whole.group(1) + ';$', text, re.M):
            return f'{whole.group(1)}.{(whole.group(2) or "xyzw")["xyzw".index(m.group(2))]}'
        return None
    if e.startswith('trunc(') and base.matching(e, 5, '(', ')') == len(e) - 1:
        return _bone_number(text, single, e[6:-1], depth + 1)
    if e.startswith('dk_sel(') and base.matching(e, 6, '(', ')') == len(e) - 1:
        parts = base._split_args(e[7:-1])
        if len(parts) == 3:
            a, b = (_bone_number(text, single, x, depth + 1) for x in parts[1:])
            if a and b:
                return f'mix({b}, {a}, {parts[0].strip()})'
    return None


def pass_bones(text):
    """`int i = int(clamp(floor(b * 3.0 + 0.5), -256.0, 255.0))` with b a vertex's bone number, an unsigned integer: that is 3 * min(b, 85),
    and as it is a multiple of 3 and the palette has 3 * 76 rows, the rows i, i + 1 and i + 2 are all inside it or all outside. Each row
    has its own test and its own clamp of the index; with one of each the compiler shares the address. A row outside is multiplied
    by 0 as before (its words, which nothing reads then, are others). Only where a row is read through its own test. Exact."""
    span = base.main_span(text)
    if not span:
        return text
    body = text[span[0]:span[1]]

    def single(name):
        found = re.findall(r'^ *(?:\w+ )?' + name + r'(?:\.\w+)? (?:[-+*/|&^]|<<|>>)?= .*$', body, re.M)
        m = len(found) == 1 and re.fullmatch(r' *\w+ ' + name + r' = (.*);', found[0])
        return m.group(1) if m else None

    for line in list(_INDEX.finditer(body)):
        indent, index, value = line.groups()
        if re.fullmatch(r'\w+', value):
            value = single(value) or value
        while value.startswith('(') and base.matching(value, 0, '(', ')') == len(value) - 1:
            value = value[1:-1]
        m = re.fullmatch(r'(.+) \* 3\.0', value) or re.fullmatch(r'3\.0 \* (.+)', value)
        number = m and _bone_number(text, single, m.group(1))
        if not number or single(index) is None:
            continue
        rows, changes, right = {index: 0}, [], True
        for k in re.finditer(r'^ *int (\w+) = ([12]) \+ ' + index + ';$', body, re.M):
            rows[k.group(1)] = int(k.group(2))
        for name, k in rows.items():
            used = len(re.findall(r'(?<![\w.])' + name + r'\b', body)) - 1 - (len(rows) - 1 if name == index else 0)
            read = re.findall(r'^( *)(\w+) = (\w+\._m0\[)' + f'{BONE_AT} \\+ min\\({name}, {BONE_ROWS - 1}\\)\\];$', body, re.M)
            if len(read) != 1:
                right = False
                break
            _, row, block = read[0]
            test = f'mix(vec4(0.0), {row}, bvec4({name} < {BONE_ROWS}))'
            others = len(re.findall(r'(?<![\w.])' + row + r'\b', body)) - body.count(test)
            zero = len(re.findall(r'^ *' + row + r' = vec4\(0\.0\);$', body, re.M))
            # The row: its declaration, this read, a zero for the memory path, and otherwise only the tests.
            if used != 1 + body.count(test) or not body.count(test) or others != 2 + zero:
                right = False
                break
            changes += [(f'{row} = {block}{BONE_AT} + min({name}, {BONE_ROWS - 1})];', f'{row} = {block}{BONE_AT + k} + dkRow{index}];'),
                        (test, f'mix(vec4(0.0), {row}, bvec4({index} < {BONE_ROWS}))')]
        if not right:
            continue
        for old, new in changes:
            body = body.replace(old, new)
        body = body.replace(line.group(0), f'{indent}int {index} = int(min({number}, 85u)) * 3;\n{indent}int dkRow{index} = min({index}, {BONE_ROWS - 3});')
    return text[:span[0]] + body + text[span[1]:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: texelpart - the part of a texel that a filter's weights come from, 0 for a NaN, without a test

_TEXEL_PART = 'vec2 dk_texel_part(vec2 x) { return clamp(x + (-floor(x)), 0.0, 1.0); }\n'


def pass_texelpart(text):
    """`mix(fract(uv * size + k), vec2(0.0), isnan(uv))`, the translator's weights of a bilinear or shadow filter: two compares, and one AND a
    component. A fraction is in 0 to 1, so clamping it there changes nothing; a NaN (all that a NaN coordinate can give) clamps to 0; and
    the clamp is a bit of the subtraction. The same for every coordinate but an infinite one, whose fraction is a NaN too: that
    was a NaN weight, and is 0 now."""
    span = base.main_span(text)
    if not span:
        return text
    body = text[span[0]:span[1]]
    tests = {}
    for m in re.finditer(r'\bbvec2 (\w+) = isnan\((\w+)\);', body):
        tests[m.group(1)] = m.group(2) if len(re.findall(r'(?<![\w.])' + m.group(1) + r' = ', body)) == 1 else None
    out, at = '', 0
    for m in re.finditer(r'\bmix\(fract\(', body):
        if m.start() < at:
            continue
        inner = m.end() - 1
        close = base.matching(body, inner, '(', ')')
        rest = close > 0 and re.compile(r', vec2\(0\.0\), (?:(\w+)|isnan\((\w+)\))\)').match(body, close + 1)
        if not rest:
            continue
        position, coordinate = body[inner + 1:close], rest.group(2) or tests.get(rest.group(1))
        # uv * size, with or without a constant beside it, and nothing else: a NaN there is one in the result
        if not coordinate or not re.fullmatch(r'\(?' + coordinate + r' \* \w+\)?(?: [-+] vec2\([-\d., ]+\))?', position):
            continue
        out += body[at:m.start()] + f'dk_texel_part({position})'
        at = rest.end()
    if not at:
        return text
    return base.insert_before_main(text[:span[0]] + out + body[at:] + text[span[1]:], _TEXEL_PART)


# ---------------------------------------------------------------------------------------------------------------------
# pass: onepart - one fraction for the shadow filter's four taps (off: not bit for bit the same)

def pass_onepart(text):
    """The shadow filter takes the weights of four bilinear taps a whole texel apart, `fract(uv * size + (-1, 0))`, `(0, -1)`, `(-1, -1)` and
    `fract(uv * size)`. A whole texel does not change the fraction, so it is one number, and the nine weights made of the four fall
    together. In floats the four sums round differently: a weight changes by up to half a step of uv * size (0.00006 for a map of 1,024
    texels). Whether the Xbox 360, whose texture unit has fixed point fractions, gives the four taps one fraction is not verified here. After
    texelpart; not exact, so it stays out of pack_shaders.py's PASSES."""
    return re.sub(r'dk_texel_part\(\((\w+ \* \w+)\) \+ vec2\((?:0\.0|-?1\.0)(?:, (?:0\.0|-?1\.0))?\)\)', r'dk_texel_part(\1)', text)


# ---------------------------------------------------------------------------------------------------------------------
# pass: halftexel - the shadow map's half texel from the renderer

SHADOW_SLOT = 13  # The texture unit of the scene's shadow map: the one the hub's scene shaders gather from.


def pass_halftexel(text):
    """The shadow filter's four gathers stand half a texel off: `uv + (vec2(-0.5, 0.5) / size)`, two reciprocals for every pixel of a number that
    changes with the shadow map. The renderer keeps 0.5 / size of that unit in the shared block's last free words (video.cpp, HalfTexel;
    float4 17, z and w). Only where the size comes from the shared block too (SPEC_CONSTANT_TEXTURE_SIZE). Exact: a shadow map's sizes are
    powers of two, and so is the half of their reciprocal."""
    m = re.search(r'floatBitsToUint\((\w+)\._m0\[', text)
    if not m:
        return text
    block = m.group(1)
    size = f'vec2({block}._m0[{18 + SHADOW_SLOT // 2}].{"xz"[SHADOW_SLOT % 2]}, {block}._m0[{18 + SHADOW_SLOT // 2}].{"yw"[SHADOW_SLOT % 2]})'

    def shorter(m):
        uv, offset, divisor = m.groups()
        # if (known) { divisor = held; } else { divisor = vec2(uvec2(textureSize(...))); }, with held this unit's size
        choice = re.findall(r'if \((\w+)\)\s*\{\s*' + divisor + r' = (\w+);\s*\}\s*else\s*\{\s*' + divisor + r' = vec2\(uvec2\(textureSize\(', text)
        if len(choice) != 1 or text.count(f'vec2 {choice[0][1]} = {size};') != 1:
            return m.group(0)
        signs = ['-' if x.strip().startswith('-') else '' for x in offset.split(',')]
        x, y = signs[0], signs[-1]
        return f'({choice[0][0]} ? ({uv} + vec2({x}{block}._m0[17].z, {y}{block}._m0[17].w)) : {m.group(0)})'
    return re.sub(r'(\w+) \+ \(vec2\((-?0\.5(?:, -?0\.5)?)\) / (\w+)\)', shorter, text)


# ---------------------------------------------------------------------------------------------------------------------
# pass: oneway - the way to the eye and the way from it are one vector

_FROM = re.compile(r'^( *)float (\w+) = \(-(\w+(?:\.[xyzw])?)\) \+ (\w+\._m0\[\d+\]\.[xyzw]);', re.M)


def pass_oneway(text):
    """`(-p) + e` with e a constant, where the shader has `p + (-e)` as well: the light's half vector wants the way to the eye, the fresnel
    term the way from it, and each was normalized by itself. Written as the negated `p + (-e)`, and its square as that one's, the
    compiler sees the same sum, the same length and the same reciprocal root. The same but for the sign of a zero."""
    span = base.main_span(text)
    if not span:
        return text
    body, turned = text[span[0]:span[1]], set()
    constants = set(re.findall(r' \+ \(-(\w+\._m0\[\d+\]\.[xyzw])\);', body))

    def turn(m):
        indent, name, value, constant = m.groups()
        if constant not in constants:
            return m.group(0)
        turned.add(name)
        return f'{indent}float {name}_from = {value} + (-{constant});\n{indent}float {name} = -{name}_from;'
    body = _FROM.sub(turn, body)
    if not turned:
        return text
    vectors = {}
    for m in re.finditer(r'^ *vec3 (\w+) = vec3\((\w+), (\w+), (\w+)\);', body, re.M):
        if set(m.groups()[1:]) <= turned and len(re.findall(r'(?<![\w.])' + m.group(1) + r'(?:\.\w+)? [-+*/]?= ', body)) == 1:
            vectors[m.group(1)] = 'vec3(' + ', '.join(f'{x}_from' for x in m.groups()[1:]) + ')'
    body = re.sub(r'\bdot\((\w+), (\w+)\)', lambda m: f'dot({vectors[m.group(1)]}, {vectors[m.group(1)]})'
                  if m.group(1) == m.group(2) and m.group(1) in vectors else m.group(0), body)
    return text[:span[0]] + body + text[span[1]:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: logtop - the logarithm of a number from 0 to 1 has no upper clamp

_BIG = '3.4028234663852885981170418348452e+38'


def pass_logtop(text):
    """`clamp(log2(clamp(x, 0.0, 1.0)), -big, big)`, the Xbox 360's clamped logarithm of a cosine: it is never above 0 (and clamp(x, 0, 1) is
    no NaN), so only the lower end does anything. Exact."""
    out, at = '', 0
    for m in re.finditer(r'\bclamp\(log2\(clamp\(', text):
        inner = base.matching(text, m.end() - 1, '(', ')')
        if m.start() < at or inner < 0 or not text[m.end():inner].endswith(', 0.0, 1.0') or not text.startswith(f'), -{_BIG}, {_BIG})', inner + 1):
            continue
        out += text[at:m.start()] + 'max(log2(clamp(' + text[m.end():inner + 1] + f'), -{_BIG})'
        at = inner + 1 + len(f'), -{_BIG}, {_BIG})')
    return out + text[at:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: rsqtop - a reciprocal root has no lower clamp (off: a NaN gives the other end)

def pass_rsqtop(text):
    """`clamp(inversesqrt(abs(x)), -big, big)`: the root is not below 0, so only a NaN reaches the lower end: -big then, and big with this pass.
    What the Xbox 360 gives is a NaN: neither is right, so it is not exact and stays out of pack_shaders.py's PASSES."""
    out, at = '', 0
    for m in re.finditer(r'\bclamp\(inversesqrt\(abs\(', text):
        inner = base.matching(text, m.end() - 1, '(', ')')
        if m.start() < at or inner < 0 or not text.startswith(f'), -{_BIG}, {_BIG})', inner + 1):
            continue
        out += text[at:m.start()] + 'min(inversesqrt(abs(' + text[m.end():inner + 1] + f'), {_BIG})'
        at = inner + 1 + len(f'), -{_BIG}, {_BIG})')
    return out + text[at:]


# ---------------------------------------------------------------------------------------------------------------------
# pass: handle - a texture's handle from one word

HANDLE = '#define dkh(t, s) uvec2((uint(t) & 0xFFFFFu) | (uint(s) & 0xFFF00000u), 0u)\n'


def pass_handle(text):
    """A bindless handle is the texture's index (20 bits) and the sampler's (12 bits), from two words of the shared constants: for every
    texture two loads of masks, two ANDs and an OR at every pixel. The renderer writes the sampler's bits into the texture's words too
    (video.cpp, SwitchDeko3DWholeHandles), so the first word is the handle. Only where every pair is one slot's: texture word i, 16 + i
    (3D) or 32 + i (cube) with sampler word 48 + i. Exact, but only with a renderer that does so."""
    if HANDLE not in text:
        return text
    words = {}
    for name, value in re.findall(r'^ *(?:const )?uint (\w+) = (.*);$', text, re.M):
        words[name] = None if name in words else value

    def word(x):
        for _ in range(4):
            x = words.get(x) or x
        m = re.fullmatch(r'floatBitsToUint\((\w+)\._m0\[(\d+)u?\]\.([xyzw])\)', x)
        return (m.group(1), int(m.group(2)) * 4 + 'xyzw'.index(m.group(3))) if m else None

    uses = re.findall(r'(?<!define )\bdkh\(([\w.]+|floatBitsToUint\([^()]*\)), ([\w.]+|floatBitsToUint\([^()]*\))\)', text)
    if len(uses) != text.count('dkh(') - 1:
        return text
    for t, s in uses:
        t, s = word(t), word(s)
        if not t or not s or t[0] != s[0] or s[1] - 48 != t[1] % 16 or t[1] >= 48:
            return text
    return text.replace(HANDLE, '#define dkh(t, s) uvec2(uint(t), 0u)\n')


# ---------------------------------------------------------------------------------------------------------------------
# pass: dark - variants for lights that are black for the whole draw

# Bits of constant 0 (4 in the packed text), set by the renderer for one draw (video.cpp, DarkLightBits): the eye light's colours are
# black; and how many of the local lights are, counted from the last one (0 to 4).
EYE_DARK, LOCAL_DARK_SHIFT = 1 << 26, 27
DARK_BITS = EYE_DARK | 7 << LOCAL_DARK_SHIFT
EYE_COLOURS, LOCAL_COLOURS = (58, 59), (39, 43, 47, 51)  # mrgEyeLight_Diffuse, _Specular; mrgLocalLight0-3_Color, in every shader


def pass_dark(text):
    """The game's lighting shaders always add an eye light and four local lights, whatever the scene has: there is a permutation without
    lights and none by their number. A black light's work is only ever multiplied by its colour, and 0 wins a product on the Xbox 360,
    a NaN's and an infinity's too. In a variant with these bits the colours' x, y and z are written as 0 and the compiler removes what
    led to them. Exact but for the sign of a zero. Without the bits the code is what it was."""
    block = re.search(r'layout\(binding = 1[^)]*\) uniform \w+\s*\{[^}]*\}\s*(\w+);', text)
    state = re.search(r'^const uint (\w+) = SPIRV_CROSS_CONSTANT_ID_0;$', text, re.M)
    span = base.main_span(text)
    if not block or not state or not span:
        return text
    use = re.compile(r'(?<![\w.])' + re.escape(block.group(1)) + r'\._m0\[(\d+)u?\](?:\.([xyzw]+)(?!\w))?')
    made = set()

    def rep(m):
        register, parts = int(m.group(1)), m.group(2) or 'xyzw'
        if register not in EYE_COLOURS + LOCAL_COLOURS or not set(parts) & set('xyz'):
            return m.group(0)
        name = 'dkEyeDark' if register in EYE_COLOURS else f'dkDark{LOCAL_COLOURS.index(register)}'
        made.add(name)
        zero = ', '.join(f'{m.group(0)[:m.group(0).index("]") + 1]}.w' if c == 'w' else '0.0' for c in parts)
        return f'({name} ? {f"vec{len(parts)}({zero})" if len(parts) > 1 else zero} : {m.group(0)})'

    body = use.sub(rep, text[span[0]:span[1]])
    if not made:
        return text
    lines = []
    if 'dkEyeDark' in made:
        lines.append(f'const bool dkEyeDark = ({state.group(1)} & {EYE_DARK}u) != 0u;')
    for k in range(4):
        if f'dkDark{k}' in made:
            lines.append(f'const bool dkDark{k} = ({state.group(1)} & {7 << LOCAL_DARK_SHIFT}u) >= {4 - k << LOCAL_DARK_SHIFT}u;')
    return text[:state.end()] + '\n' + '\n'.join(lines) + text[state.end():span[0]] + body + text[span[1]:]


PASSES = [('twice', pass_twice), ('vsdrop', pass_vsdrop), ('swapsel', pass_swapsel), ('revz', pass_revz), ('bones', pass_bones),
          ('texelpart', pass_texelpart), ('onepart', pass_onepart), ('halftexel', pass_halftexel), ('oneway', pass_oneway), ('logtop', pass_logtop),
          ('rsqtop', pass_rsqtop), ('handle', pass_handle), ('dark', pass_dark), ('zeroopaque', pass_zeroopaque)]
STAGE_OF = {'twice': 'vert', 'vsdrop': 'vert', 'swapsel': 'vert', 'revz': 'vert', 'bones': 'vert', 'texelpart': 'frag', 'onepart': 'frag',
            'halftexel': 'frag',
            'oneway': 'frag', 'logtop': None, 'rsqtop': None, 'handle': 'frag', 'dark': 'frag', 'zeroopaque': None}


def optimise(text, passes, stage, name=None):
    """The base's passes of the list, then this file's."""
    names = [p for p in passes.split(',') if p]
    own = {n for n, _ in PASSES}
    text = base.optimise(text, [p for p in names if p not in own], stage, name)
    for pname, fn in PASSES:
        if pname in names and STAGE_OF[pname] in (None, stage):
            text = fn(text)
    return text
