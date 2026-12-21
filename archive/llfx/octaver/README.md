# OCTAVER v1

The original EttoreBox package and sources are kept here for rollback.
See the [EttoreBox notices and shared headers](../../../modules/ettorebox/).
The [active OCTAVER](../../../modules/pedal-effects/OCTAVER.md) uses the same
ID 0x45420200. Install only one version at a time.

Rebuild from the repository root with the JieLi toolchain configured.

```sh
CPATH=$PWD/modules/ettorebox python3 sdk/llfx/build.py archive/llfx/octaver/source/octaver.json archive/llfx/octaver/source/octaver.c build/octaver-v1.llfx
cmp build/octaver-v1.llfx archive/llfx/octaver/octaver-v1.llfx
```
