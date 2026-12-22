// Code mods: DLLs in the mods folder next to the game's executable (giants_mod_api.h says what a
// mod gets). Loaded once at start; the game's hooks hand their events to every loaded mod through
// the functions below, which cost one check when no mod wants the event.
//
// Not the same as F4 > Mods (portal_rex/mods.h): those are file mods in the data folder, laid over
// the disc, and run no code. A code mod is a program; the folder next to the executable is the
// player's own install, so only what they put there runs.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace rex::ui {
class ImGuiDrawer;
}  // namespace rex::ui

namespace giantsrecomp::mods {

// Loads every DLL in <executable folder>\mods (in name order) and calls its GiantsModInit.
// `user_data_root`: the game's data folder. `run_on_ui_thread`: how the banners get to the UI
// thread. Call once, in OnPostSetup, before the game's code runs.
void LoadCodeMods(const std::filesystem::path& user_data_root,
                  std::function<void(std::function<void()>)> run_on_ui_thread);

// The banners' dialog (ReXApp::OnCreateDialogs), and before the drawer goes (OnShutdown).
void RegisterBanners(rex::ui::ImGuiDrawer* drawer);
void Shutdown();

// Whether any mod is loaded at all.
bool Any();

// The events (giants_mod_api.h GiantsModEvents), for the hooks. Guest addresses.
void ScriptAssign(uint32_t target);
void ScriptValueStored(uint32_t cell, uint32_t type, uint32_t target, uint32_t target_type);
bool MacroUsed(uint32_t def);  // true: leave this use of the macro out
void ParameterBound(uint32_t param);
void ParameterValue(uint32_t param, uint32_t value);
void LevelFinished(std::string_view level);
void SoulGem(std::string_view level);
void AchievementUnlocked(uint32_t id);

// Gold and XP awards: kind 1 gold, 2 XP (GiantsModAward).
bool WantsAwards();
double AwardBefore(int kind, double amount, double factor, bool whole);
double AwardAfter(int kind, double amount, double factor);

// Whether a mod wants this figure locked now (`why` its reason). False with no mod that locks.
bool HasFigureLock();
bool FigureLocked(uint16_t toy, uint16_t variant, bool german, std::string* why);
// What of its progress a mod has locked (GiantsModStat): nonzero locked, for the level its cap.
int FigureStatLocked(uint16_t toy, uint16_t variant, int kind, int number);

}  // namespace giantsrecomp::mods
