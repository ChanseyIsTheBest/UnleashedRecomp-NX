"""The local lights and the light map of the game's walk, with and without the draws that SwitchSkipUnseenInWalk leaves out (gpu/unseen_walk.inl, "Lights"
and "The light map").

What a draw is lit by is what the draws before it left in the constants. This plays random passes twice, once with every draw and once by the
rules of unseen_walk.inl, and compares what each draw that is made in both, and whatever comes after a walk, finds in the four lights. In rounds with
models alone that is the position of the lights that are off, too (terrain that is left out may leave another there; they are black).
  python unseen_lights_test.py [rounds]      also says how many rounds go wrong without the rule for the terrain's last entry (many)"""
import random, sys

UNKNOWN, SEEN, UNSEEN, HIDDEN = range(4)


class Lights:
    def __init__(self, left):
        self.off, self.colour, self.place = [1] * 4, list(left), list(left)
        self.places = False

    def put(self, own, slots):
        """A draw with the lights `own` that says something about the first `slots`: 82E198A0 for its own, 82E17DE0 for the others."""
        for i, colour in enumerate(own):
            self.colour[i], self.place[i], self.off[i] = colour, colour, 0
        for i in range(len(own), slots):
            if not self.off[i]:
                self.colour[i], self.off[i] = 0, 1

    def found(self):
        return tuple(self.colour + self.place) if self.places else tuple(self.colour)

    def black(self):
        return all(not self.off[i] or self.colour[i] == 0 for i in range(4))


def terrain(lights, walk, none_in_scene, leaves_out, read, last_rule):
    """82E294A8 over 82E29020; an entry: verdict, whether its instance's layer is shown, lights, whether it has light groups but none in them."""
    slots, last = 3 if none_in_scene else 4, None
    for bundle in walk:
        verdicts = [entry[0] for entry in bundle]
        if leaves_out:
            visible = [entry for entry in bundle if entry[0] != HIDDEN]
            dark = none_in_scene and all(lights.off[:3]) and not any(entry[2] for entry in visible)
            some = UNSEEN in verdicts
            if (last is not None or not dark) if some else (last is not None and visible):
                if some and not lights.black():
                    verdicts = [UNKNOWN if v == UNSEEN else v for v in verdicts]
                for v, entry in zip(verdicts, bundle):
                    if v != HIDDEN and entry[1] and not entry[3]:
                        last = entry if v == UNSEEN else None
        for v, entry in zip(verdicts, bundle):
            if v == HIDDEN or not entry[1] or entry[3] or (leaves_out and v == UNSEEN):
                continue
            lights.put(entry[2], slots)
            if entry[0] != UNSEEN:
                read.append(lights.found())
    if last is not None and last_rule:
        lights.put(last[2], slots)


def models(lights, walk, leaves_out, read):
    """82E2C698 over 82E2C1B8; an instance: verdict, lights. One without any is lit by what is there."""
    for bundle in walk:
        pending, setters = None, [None] * 4  # the last instance with lights that was left out; who set each light last among those

        def repeat(own):
            for i in range(own, 4):
                if setters[i] is not None:
                    lights.colour[i], lights.place[i], lights.off[i] = setters[i], setters[i], 0
            setters[:] = [None] * 4

        for verdict, own in bundle:
            if leaves_out and verdict == UNSEEN:
                if own:
                    pending = own
                    setters[:len(own)] = own
                continue
            if pending is not None:
                repeat(len(own or pending))
                if not own:
                    lights.put(pending, 4)
                pending = None
            if own:
                lights.put(own, 4)
            if verdict != UNSEEN:
                read.append(lights.found())
        if pending is not None:
            repeat(len(pending))
            lights.put(pending, 4)


def light_maps(walk, leaves_out):
    """Texture 10 in 82E294A8; an entry: verdict, whether its instance's layer is shown, its texture or 0. What each entry that is drawn in both finds."""
    note = left = 0  # the one that is set, and the one that would be, if it is another
    read = []
    for bundle in walk:
        verdicts = [entry[0] for entry in bundle]
        if leaves_out and (UNSEEN in verdicts or left):
            if any(v in (SEEN, UNKNOWN) and not entry[2] for v, entry in zip(verdicts, bundle)):
                note, left = left or note, 0
                verdicts = [UNKNOWN if v == UNSEEN else v for v in verdicts]
            else:
                current = note
                for v, (_, shown, texture) in zip(verdicts, bundle):
                    if v == HIDDEN or not texture or (texture == (left or current) and (v == UNSEEN or not left)) or not shown:
                        continue
                    if v != UNSEEN:
                        current = texture
                    left = texture if texture != current else 0
        for v, entry in zip(verdicts, bundle):
            if v == HIDDEN or not entry[1] or (leaves_out and v == UNSEEN):
                continue
            note = entry[2] or note
            if entry[0] != UNSEEN:
                read.append(note)
    return read + [left or note]


def play_light_maps(seed):
    r = random.Random(seed)
    outside, bare = r.choice([0.2, 0.5, 0.9]), r.choice([0, 0.05, 0.4])
    verdict = lambda: r.choices([UNSEEN, SEEN, UNKNOWN, HIDDEN], [outside, (1 - outside) * 0.7, (1 - outside) * 0.1, 0.1])[0]
    walk = [[(verdict(), r.random() < 0.9, 0 if r.random() < bare else r.randint(1, 3)) for _ in range(r.randint(1, 5))] for _ in range(r.randint(1, 8))]
    return light_maps(walk, False) == light_maps(walk, True)


def play(seed, last_rule=True):
    """Whether all is the same, and how many readings were compared."""
    r = random.Random(seed)
    some = lambda most: [r.randint(1, 1 << 20) for _ in range(r.randint(0, most))]
    left = [r.choice([0, 0, 7]) for _ in range(4)]
    every, fewer, readings = Lights(left), Lights(left), 0
    every.places = fewer.places = r.random() < 0.5
    for _ in range(r.randint(1, 5)):
        if r.random() < 0.6:  # the renderer is bound anew: all off, whatever the constants hold
            every.off, fewer.off = [1] * 4, [1] * 4
        none_in_scene = r.random() < 0.5
        groups = r.random() < (0.3 if none_in_scene else 0.8)
        outside = r.choice([0.2, 0.5, 0.9])
        verdict = lambda: r.choices([UNSEEN, SEEN, UNKNOWN, HIDDEN], [outside, (1 - outside) * 0.7, (1 - outside) * 0.1, 0.1])[0]
        entry = lambda: (verdict(), r.random() < 0.9, (some(3) if groups else []) if none_in_scene else some(4), r.random() < 0.03)
        bundles = [[entry() for _ in range(r.randint(1, 4))] for _ in range(0 if every.places else r.randint(0, 6))]
        meshes = [[(verdict(), some(4) if r.random() < 0.5 else []) for _ in range(r.randint(1, 5))] for _ in range(r.randint(0, 6))]
        a, b = [], []
        for which in r.sample([0, 1], 2):
            if which == 0:
                terrain(every, bundles, none_in_scene, False, a, True)
                terrain(fewer, bundles, none_in_scene, True, b, last_rule)
            else:
                models(every, meshes, False, a)
                models(fewer, meshes, True, b)
            a.append(every.found())
            b.append(fewer.found())
        readings += len(a)
        if a != b:
            return False, readings
    return True, readings


if __name__ == '__main__':
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 20000
    results = [play(seed) for seed in range(rounds)]
    wrong = sum(not same for same, _ in results)
    print(f'{rounds} rounds, {sum(n for _, n in results)} readings: {wrong} rounds with another light')
    print(f'without the terrain\'s last entry: {sum(not play(seed, False)[0] for seed in range(2000))} of 2000 rounds')
    maps = sum(not play_light_maps(seed) for seed in range(rounds))
    print(f'{rounds} rounds of light maps: {maps} with another one')
    sys.exit(wrong + maps != 0)
