# Code rules of the renut ultimate base

`ro_constants.py`, `ro_constants_cfg.py`, `guest_image.py`, `leaf_dead_stores.py`, `stack_forward.py`, `call_reloads.py`,
`loop_locals.py`, `prefetch_ahead.py` and `guest_count.py` are copied unchanged from renut_nx_ultimate_base (`tools/`, commit
9dfccf46a, `call_reloads.py` with the port 2101 that came after it, GPL-3.0); their heads say which ports they come from. `../switch-base-rules.py` runs them on this port's code, and `base_rules.h` (this port's) defines the
names they write. To take newer ones, copy them over these and run `tools/switch-base-rules-test.py`.
