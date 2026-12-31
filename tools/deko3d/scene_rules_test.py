#!/usr/bin/env python3
"""Holds the rules of UnleashedRecomp/gpu/scene_rules.h against a small model of the GPU: random lists of draws over a few samples,
drawn with and without the depth pre-pass (SwitchDepthPrepass). The rule is read out of the header, not written again here.

    python tools/deko3d/scene_rules_test.py [runs] [seed]
"""
import pathlib
import random
import re
import sys

HEADER = pathlib.Path(__file__).resolve().parents[2] / "UnleashedRecomp" / "gpu" / "scene_rules.h"


def function(text, name, parameter):
    """A constexpr function of the header, made of 'if (...) return X;' and a last 'return X;', as a Python function."""
    body = re.search(r"constexpr \w+ " + name + r"\([^)]*\)\s*\{(.*?)\n    \}", text, re.S).group(1)
    lines = [f"def {name}({parameter}):"]
    for condition, result in re.findall(r"(?:if \((.*?)\)\s*)?return ([^;]+);", body, re.S):
        def python(expression):
            expression = " ".join(expression.split()).replace("&&", " and ").replace("||", " or ")
            return re.sub(r"!(?!=)", " not ", expression).replace("PrepassRole::", "PrepassRole_")
        lines.append(f"    if {python(condition)}: return {python(result)}" if condition else f"    return {python(result)}")
    scope = {f"PrepassRole_{r}": r for r in ("Joins", "Stays", "Breaks")}
    exec("\n".join(lines), scope)
    return scope[name]


class Draw:
    pass


SAMPLES, DEPTHS = 6, 5


def random_draw(rng):
    d = Draw()
    pick = lambda p: rng.random() < p
    d.sameColor = pick(0.97)
    d.noDepthBuffer = pick(0.05)
    d.sameDepth = not d.noDepthBuffer and pick(0.98)
    d.writesDepth = not d.noDepthBuffer and pick(0.8)
    d.test = ">=" if pick(0.9) else rng.choice([">", "<", "<=", "==", "always"])
    d.groupTest = d.test == ">="
    d.blends = pick(0.15)
    d.mask = 3 if pick(0.93) else rng.choice([0, 1, 2])
    d.replacesColor = d.mask == 3 and not d.blends
    d.shaderDepth = pick(0.03)  # the pixel shader writes the depth
    d.killsItself = pick(0.03)  # or discards by a test of its own
    d.plainPixels = not (d.shaderDepth or d.killsItself)
    d.alphaTested = pick(0.25)
    d.readsInVertex = pick(0.05)
    d.fromBuffers = pick(0.9)
    # What it covers, at which depth; which of its samples its shader discards; its colour.
    d.depth = [rng.randrange(1, DEPTHS) if pick(0.6) else None for _ in range(SAMPLES)]
    d.pixelDepth = [rng.randrange(1, DEPTHS) for _ in range(SAMPLES)]
    d.dropped = [(d.alphaTested or d.killsItself) and pick(0.5) for _ in range(SAMPLES)]
    d.color = (rng.randrange(1, 1 << 30), rng.randrange(1, 1 << 30))
    return d


TESTS = {">=": lambda a, b: a >= b, ">": lambda a, b: a > b, "<": lambda a, b: a < b, "<=": lambda a, b: a <= b,
         "==": lambda a, b: a == b, "always": lambda a, b: True}


def draw(d, color, depth):
    """One draw into the group's images. Returns nothing; other targets are not modelled (such a draw closes the group)."""
    for s in range(SAMPLES):
        if d.depth[s] is None or d.dropped[s]:
            continue
        z = d.pixelDepth[s] if d.shaderDepth else d.depth[s]
        if not d.noDepthBuffer and not TESTS[d.test](z, depth[s]):
            continue
        if d.writesDepth:
            depth[s] = z
        old = color[s]
        new = tuple(hash((old[c], d.color[c])) if d.blends else d.color[c] for c in range(2))
        color[s] = tuple(new[c] if d.mask >> c & 1 else old[c] for c in range(2))


def run(role_of, rng, broken=None, begins=None):
    """begins: the header's PrepassMayBeginWith (SwitchDepthPrepassWholePass), or None. Some joining draws are left out at random, as
    SwitchDepthPrepassMaxIndices and ...PixelsPerIndex leave them out: only the pre-pass goes without them."""
    draws = [random_draw(rng) for _ in range(rng.randrange(1, 14))]
    joined, closed_at, opened, first = [], len(draws), False, None
    keep = rng.choice([1.0, 0.5])
    for i, d in enumerate(draws):
        role = role_of(d) if broken is None else broken(d, role_of(d))
        if first is None and (role == "Joins" or (begins is not None and begins(d, role))):
            first = i
            opened = True
        if role == "Joins":
            if rng.random() < keep:
                joined.append(i)
        elif role == "Breaks" and opened:
            closed_at = i
            break
    # Draws before the group and the ones after it closed are the same in both; a draw that is not of the group's targets
    # is only there to close it.
    first = first or 0
    group = [d for d in draws[first:closed_at] if d.sameColor and (d.sameDepth or d.noDepthBuffer)]
    start_color, start_depth = [(7, 7)] * SAMPLES, [rng.randrange(0, 3) for _ in range(SAMPLES)]

    plain_color, plain_depth = list(start_color), list(start_depth)
    for d in group:
        draw(d, plain_color, plain_depth)

    pre_color, pre_depth = list(start_color), list(start_depth)
    for i in joined:
        for s in range(SAMPLES):
            z = draws[i].depth[s]
            if z is not None and z >= pre_depth[s]:
                pre_depth[s] = z
    for d in group:
        draw(d, pre_color, pre_depth)
    return len(joined), (plain_color, plain_depth) == (pre_color, pre_depth)


def main():
    runs = int(sys.argv[1]) if len(sys.argv) > 1 else 200000
    rng = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
    role_of = function(HEADER.read_text(encoding="utf-8"), "PrepassRoleOf", "draw")
    begins = function(HEADER.read_text(encoding="utf-8"), "PrepassMayBeginWith", "draw, role")

    joined = 0
    for i in range(runs):
        count, same = run(role_of, rng, None, begins if i % 2 else None)
        joined += count
        if not same:
            sys.exit(f"run {i}: the pictures differ")
    print(f"pre-pass: {runs} random groups, {joined} draws in the pre-pass, the same picture every time")

    # The model has to be able to fail: each condition of the rule left out must show.
    mistakes = {
        "alpha-tested draws join": lambda d, r: "Joins" if r == "Stays" and d.writesDepth and d.alphaTested else r,
        "blended depth writers do not close it": lambda d, r: "Stays" if r == "Breaks" and d.blends and d.sameColor and d.sameDepth else r,
        "masked depth writers do not close it": lambda d, r: "Stays" if r == "Breaks" and d.mask != 3 and d.sameColor and d.sameDepth else r,
        "draws with other depth tests join": lambda d, r: "Joins" if r == "Stays" and d.writesDepth and not d.groupTest else r,
        "draws whose shader writes depth join": lambda d, r: "Joins" if r == "Stays" and d.writesDepth and d.shaderDepth else r,
    }
    for name, broken in mistakes.items():
        wrong = sum(not run(role_of, rng, broken, begins if i % 2 else None)[1] for i in range(60000))
        print(f"  with a mistake ({name}): {wrong} of 60000 differ")
        if wrong == 0:
            sys.exit("the model does not see this mistake")


if __name__ == "__main__":
    main()
