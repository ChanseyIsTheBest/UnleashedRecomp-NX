# plume with the deko3d back end

The renderer of the Switch build. (`thirdparty/plume` is the Windows build's, for Direct3D 12.)

* `plume_render_interface*.h`, `plume_deko3d*`, `plume_few_turns.h`, `plume_row_alias_rule.h`, `plume_uam_localize.cmake`:
  copied unchanged from renut_nx_ultimate_base (`app/thirdparty/plume`, commit 4c9b4ee2e, GPL-3.0). plume itself is by
  renderbag and contributors (MIT, `LICENSE`); the Switch additions to its interface come from this port.
  One change of this port's in `plume_deko3d.h` / `.cpp`: the buffer pool (`Deko3DSetBufferPool`, off unless called).
* `../uam`: uam (devkitPro, with Mesa) as the base has it, with the base's patches (`PATCHES.md` there).
* `plume_deko3d_port.cpp`, `CMakeLists.txt`: this port's.

To take a newer back end from the base, copy the same files over these, put the buffer pool in again and build; what the port calls of it is in
`UnleashedRecomp/gpu/deko3d_port.cpp`.
