/* giants_mod_api.h: the interface between GiantsRecomp and a code mod (a DLL in the mods folder
 * next to giantsrecompiled.exe). Plain C, so a mod can be built with any compiler and doesn't need
 * the SDK, the generated code or this repository: this header is all it includes.
 *
 * At start the game loads every *.dll in <install folder>\mods (on Linux *.so), in name order, and
 * calls its exported GiantsModInit. The mod checks the API version, keeps the host table and fills
 * in the events it wants; an event left NULL costs nothing. With no mods the game plays as before.
 *
 * Threads: the script events, awards and achievements come on the game's thread, in the middle of
 * the game's own work, so they must be quick and must not wait for anything. figure_locked comes
 * from the portal (any thread). Every host function may be called from any thread.
 *
 * Guest memory is big-endian, as on the Xbox 360: read and write it through guest_base() with a
 * byte swap. Addresses passed to events are guest addresses (0x40000000-0xBFFFFFFF for the heaps).
 *
 * Versions: GIANTS_MOD_API_VERSION grows by one whenever something here changes in a way an older
 * mod can't handle. Fields are only ever added at the end of the structs; each struct starts with
 * its size, so a newer game can tell what an older mod knows, and a mod can tell what the game has.
 */

#ifndef GIANTS_MOD_API_H
#define GIANTS_MOD_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GIANTS_MOD_API_VERSION 1

#if defined(_WIN32)
#define GIANTS_MOD_EXPORT __declspec(dllexport)
#else
#define GIANTS_MOD_EXPORT __attribute__((visibility("default")))
#endif

enum GiantsModLogLevel { GIANTS_MOD_LOG_DEBUG = 0, GIANTS_MOD_LOG_INFO = 1, GIANTS_MOD_LOG_WARN = 2, GIANTS_MOD_LOG_ERROR = 3 };

/* Gold and XP awards (the game's "Game - Award Money" and "Game - Award Experience" macros). */
enum GiantsModAward { GIANTS_MOD_AWARD_GOLD = 1, GIANTS_MOD_AWARD_XP = 2 };

/* A figure's progress, for figure_stat_locked. */
enum GiantsModStat { GIANTS_MOD_STAT_UPGRADE = 1, GIANTS_MOD_STAT_HAT = 2, GIANTS_MOD_STAT_LEVEL = 3 };

/* One piece of a banner's text, in its colour (0xAABBGGRR, as ImGui's IM_COL32). */
typedef struct GiantsModTextPart {
  const char* text; /* UTF-8 */
  uint32_t colour;
} GiantsModTextPart;

/* What the game offers a mod. Filled by the game; valid until the game shuts down. */
typedef struct GiantsModHost {
  uint32_t size;        /* sizeof(GiantsModHost) as the game knows it */
  uint32_t api_version; /* GIANTS_MOD_API_VERSION of the game */

  /* The game's version text, e.g. "0.9.0-beta.1". */
  const char* game_version;
  /* UTF-8 folders: the game's data folder (Documents\Skylanders\Giants or where Core of Light put
     it) and this mod's own folder (where its DLL is). */
  const char* user_data_folder;
  const char* mod_folder;

  /* A line in the game's log, "<mod file>: <text>". */
  void (*log)(int level, const char* text);

  /* Host address of guest address 0. */
  uint8_t* (*guest_base)(void);
  /* Whether the guest page holding `address` is allocated with read access in the guest's page
     table. It does not prove that host memory is committed behind it: a mod that follows pointers
     of unknown objects should also ask the host OS (VirtualQuery) before reading. */
  int (*guest_page_readable)(uint32_t address);

  /* The level the player is in, e.g. "Chapter1_Main" ("" before the first level). The returned
     text is valid until the next call from the same thread. */
  const char* (*current_level)(void);

  /* A banner at the top middle of the screen, drawn in the game's hint style and font: the parts
     side by side, shown for a few seconds, queued one after another. The game copies the text. */
  void (*show_banner)(const GiantsModTextPart* parts, uint32_t count);

  /* The figure in slot `slot` (0-15) of the emulated portal: its 1024 bytes as the game would read
     them from the toy, copied to `out`. 0 when the slot is empty or there is no emulated portal. */
  int (*portal_figure)(int slot, uint8_t out[1024]);
  /* Call after the answer of figure_locked changes, so the portal asks again (and a USB portal
     takes the lock too). */
  void (*portal_lock_changed)(void);
  /* The figure in `slot` of the emulated portal, read the way the portal menu reads it: its UID
     (the first 4 bytes, big-endian) and its total XP from its save data. 0 when the slot is empty,
     there is no emulated portal, or the figure has no save data yet. */
  int (*portal_figure_xp)(int slot, uint32_t* uid, uint32_t* xp);
  /* The portal menu's run rules held by the mod while `active` (an Archipelago slot): no Soul Gem
     run, every figure listed (not only owned ones), `team_size` Skylanders per level (0 off, 1 to
     6); the menu shows them and doesn't change them. `active` 0 hands them back to its options.
     Check host->size before using it: older games lack it. */
  void (*portal_rules)(int active, int team_size);
  /* The level starts over (a chapter restart, which keeps the level's name): the portal menu's
     out-of-health marks and this level's teams go. Check host->size: older games lack it. */
  void (*portal_level_restarted)(void);
} GiantsModHost;

/* What a mod wants to hear. The game zeroes it and sets `size` before GiantsModInit; the mod fills
   in the functions it wants. */
typedef struct GiantsModEvents {
  uint32_t size; /* sizeof(GiantsModEvents) as the game knows it */

  /* Before the game exits. */
  void (*shutdown)(void);

  /* --- The game's scripts (the Alchemy engine's script interpreter) --- */
  /* A script variable `target` is about to be set (sub_821E42D8). `target`: the variable object,
     its name pointer at +0x1C. */
  void (*script_assign)(uint32_t target);
  /* An evaluated value is about to be stored (0x821E4328 in sub_821E42D8): its 4 raw bytes at guest
     `cell` (an s32 or f32), `type` its type descriptor, into `target` of type `target_type`. The mod
     may change the 4 bytes at `cell`. */
  void (*script_value_stored)(uint32_t cell, uint32_t type, uint32_t target, uint32_t target_type);
  /* A script macro is about to run (sub_821C4490): `def` its definition (name pointer at +8).
     Return nonzero to leave this use of the macro out (nothing bound, linked or run). */
  int (*macro_used)(uint32_t def);
  /* A macro parameter is being bound (its name at +0x1C, its macro at +0x38). */
  void (*parameter_bound)(uint32_t param);
  /* `value` (a ValueRHSVariant) is about to be bound to `param` (0x821C8990). */
  void (*parameter_value)(uint32_t param, uint32_t value);

  /* --- Progress --- */
  /* A level was finished (its script's own end), `level` as current_level names it. */
  void (*level_finished)(const char* level);
  /* A Soul Gem was picked up in `level`. */
  void (*soul_gem)(const char* level);
  /* An achievement was unlocked for the first time (its id in the game's achievement list). */
  void (*achievement_unlocked)(uint32_t id);

  /* --- Gold and XP awards --- */
  /* Whether the mod wants to change awards right now (cheap; asked before each script assignment).
     The award hooks only look for awards while this or the gold/XP cheats are on. */
  int (*wants_awards)(void);
  /* An award's amount before the game's gold/XP cheat multiplies it: `kind` a GiantsModAward,
     `amount` the amount (gold) or the XP before the difficulty's multiplier `factor` (XP; 1 for
     gold), `whole` nonzero when the game counts it in whole numbers. Returns the new amount. */
  double (*award_before)(int kind, double amount, double factor, int whole);
  /* The same after the cheat: the last word (a cap). Only a smaller amount is taken. */
  double (*award_after)(int kind, double amount, double factor);

  /* --- The portal --- */
  /* Whether the figure (toy id, variant id) may not be used now. `german` nonzero for the German
     menu text; when locked, a short reason (UTF-8) may be written to `why` (at most `why_size`
     bytes, NUL included). Nonzero: locked. */
  int (*figure_locked)(uint16_t toy, uint16_t variant, int german, char* why, size_t why_size);
  /* What of a figure's progress is locked now, for the padlocks in the portal menu: `kind` a
     GiantsModStat. An upgrade (`number` 1-7, 8 the Soul Gem upgrade, 9 Wow Pow) or a hat (`number`
     the figure's hat value): nonzero when locked. The level (`number` unused): the highest level
     allowed, 0 for no cap. Asked every frame, so it must be quick. Check events->size before
     setting it: older games lack it. */
  int (*figure_stat_locked)(uint16_t toy, uint16_t variant, int kind, int number);
} GiantsModEvents;

/* Exported by the mod. Return nonzero to stay loaded; 0 unloads it (say why with host->log).
   A mod should return 0 when host->api_version is lower than the version it was built for. */
typedef int (*GiantsModInitFn)(const GiantsModHost* host, GiantsModEvents* events);
#define GIANTS_MOD_INIT_NAME "GiantsModInit"

#ifdef __cplusplus
}
#endif

#endif /* GIANTS_MOD_API_H */
