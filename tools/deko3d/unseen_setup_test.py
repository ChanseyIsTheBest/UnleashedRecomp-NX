#!/usr/bin/env python3
"""Random test of the rule in gpu/unseen_setup.inl: what the materials of bundles that are left out leave behind.

A walk is a list of shaders' groups of bundles. A bundle's set-up writes the registers of its material that its shader has, one "state" that every
set-up writes, and each draw writes one "draw state". A bundle is drawn, left out in part, left out as a whole, or drawn without draws of its
own. The game as it is runs all; with the rule, the set-up of a bundle left out as a whole is not run. Each drawn bundle has to find the same in
all registers that it reads, and what follows a walk the same in everything. (And how many runs go wrong if the set-ups are just left out.)

    unseen_setup_test.py [walks]
"""
import random
import sys

REGISTERS = 12


class Bundle:
    def __init__(self, group, shader):
        self.group, self.shader = group, shader
        self.values = {r: object() for r in range(REGISTERS) if random.random() < 0.3}
        self.known = random.random() < 0.9
        self.draws = [random.random() < 0.4 for _ in range(random.choice((0, 1, 1, 2, 3)))]  # True: in the view
        self.reads = {r for r in range(REGISTERS) if random.random() < 0.5}


def run(walks, rule, after=True):
    device = {r: None for r in range(REGISTERS)}
    device["state"] = device["draw"] = device["shader"] = None
    seen = []

    def setup(bundle, registers=None):
        for r, value in bundle.values.items():
            if registers is None or r in registers:
                device[r] = value
        if registers is None:
            device["state"] = bundle

    for groups in walks:
        steps, pending, newest, last = [], set(), None, None

        def put(which):
            nonlocal pending
            which = which & pending if after else set()
            pending = pending - which
            for step in reversed(steps):
                mine = which & step.values.keys()
                setup(step, mine)
                which = which - mine
            assert not which

        for group in groups:
            device["shader"] = group.shader  # (Also with no bundle that is shown.)
            for bundle in group.bundles:
                visible = any(bundle.draws)
                leave = rule and not visible and bundle.known
                if bundle.draws:
                    last = (bundle, len(bundle.draws) - 1) if not bundle.draws[-1] else None
                newest = (bundle, leave)
                if leave:
                    steps.append(bundle)
                    pending |= bundle.values.keys()
                    continue
                if rule:
                    if bundle.known:
                        put((pending & bundle.reads) - bundle.values.keys())
                        pending -= bundle.values.keys()
                    else:
                        put(set(pending))
                setup(bundle)
                for i, drawn in enumerate(bundle.draws):
                    if drawn or not rule:
                        device["draw"] = (bundle, i)
                    if drawn:
                        seen.append((bundle, i, {r: device[r] for r in bundle.reads}, device["state"], device["shader"]))
        if rule:
            put(pending - newest[0].values.keys() if newest and newest[1] else set(pending))
            if after and newest and newest[1]:
                setup(newest[0])
            if after and last:
                device["draw"] = last
        seen.append(dict(device))
    return seen


class Group:
    def __init__(self, index):
        self.shader = object()
        self.bundles = [Bundle(index, self.shader) for _ in range(random.choice((0, 1, 2, 5)))]


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 20000
    draws = wrong = 0
    for seed in range(count):
        random.seed(seed)
        walks = [[Group(i) for i in range(random.randint(1, 5))] for _ in range(random.randint(1, 3))]
        want, have = run(walks, False), run(walks, True)
        if want != have:
            print(f"walks {seed}: not the same")
            return 1
        draws += len(want)
        wrong += want != run(walks, True, after=False)
    print(f"{count} random runs, {draws} draws and ends of walks: the same; without the rule {wrong} runs are not")
    return 0


if __name__ == "__main__":
    sys.exit(main())
