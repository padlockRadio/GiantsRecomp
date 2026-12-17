# Code mods

A code mod is a DLL (`.so` on Linux) in the `mods` folder next to `giantsrecompiled.exe`. At start
the game loads each one, in name order, and calls its `GiantsModInit`. With no `mods` folder, or an
empty one, nothing changes.

Not the same as F4 > Mods: those are file mods in the data folder (`Documents\Skylanders\Giants\mods`),
laid over the disc's files, and run no code (skylanders-portal `portal/mod_list.h`).

Archipelago is one: `archipelago.dll`, built in
[skylanders-giants-ap](https://github.com/padlockRadio/skylanders-giants-ap) (`mod/`). This
repository has no Archipelago code of its own any more.

## Making one

A mod includes one header, [`src/mods/giants_mod_api.h`](../src/mods/giants_mod_api.h), and exports
one function:

```c
#include "giants_mod_api.h"

GIANTS_MOD_EXPORT int GiantsModInit(const GiantsModHost* host, GiantsModEvents* events) {
  if (host->api_version < GIANTS_MOD_API_VERSION) return 0;
  host->log(GIANTS_MOD_LOG_INFO, "hello");
  events->level_finished = MyLevelFinished;
  return 1;
}
```

It needs neither the SDK nor the generated code, so it builds in seconds with any compiler and keeps
working with every game release of the same API version. `examples/hello_mod` is a whole one; build
it into `<build folder>\mods` with `-DGIANTSRECOMP_EXAMPLE_MOD=ON`.

## What a mod gets

From the game (`GiantsModHost`): the log, guest memory and a page check, the current level, the
data folder, banners in the game's hint style, the emulated portal's figures, and a way to tell the
portal the figure lock changed.

The events (`GiantsModEvents`), each optional:

| Event | From |
| --- | --- |
| `script_assign`, `script_value_stored` | health_hook.cpp (`ScriptAssignEntryHook`, `ScriptStoreValueHook`) |
| `macro_used` (may skip the macro), `parameter_bound`, `parameter_value` | soul_gem_hook.cpp, level_finish_hook.cpp, nightmare_hook.cpp |
| `level_finished`, `soul_gem` | level_finish_hook.cpp, soul_gem_hook.cpp |
| `achievement_unlocked` | the SDK's unlock callback |
| `wants_awards`, `award_before`, `award_after` | multiplier_cheats_hook.cpp (gold and XP awards) |
| `figure_locked` | the portal's outside lock (skylanders-portal `run_rules.h`) |

Script events come on the game's thread in the middle of its work: they must be quick.

## Rules for the API

- Plain C, so the compiler and runtime of a mod don't matter.
- Fields are only ever added at the end of `GiantsModHost` and `GiantsModEvents`; each starts with
  its size. A change an older mod can't handle raises `GIANTS_MOD_API_VERSION`.
- A new event means a new game release; everything a mod does with the existing ones doesn't.
