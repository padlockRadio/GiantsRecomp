// Code mods (mod_host.h).

#include "mods/mod_host.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <imgui.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>

#include "dev/where.h"
#include "mods/giants_mod_api.h"
#include "portal/figure_stats.h"
#include "portal/portal_device.h"
#include "portal/software/software_portal.h"
#include "portal_rex/menu_draw.h"
#include "portal_rex/portal_menu.h"
#include "portal_rex/portal_rex.h"
#include "portal_rex/run_rules.h"
#include "portal_rex/utf8_path.h"
#include "xex/xex_verify.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace giantsrecomp::mods {
namespace {

namespace fs = std::filesystem;

struct Mod {
  std::string name;  // the file's name, for the log
  std::string folder;
  GiantsModHost host{};
  GiantsModEvents events{};
  void* handle = nullptr;
};

// Loaded once at start and never changed after: the hooks read it without a lock.
std::vector<std::unique_ptr<Mod>> g_mods;
std::string g_user_data_folder;
std::function<void(std::function<void()>)> g_run_on_ui_thread;

// Which mod is calling a host function (log lines carry its name). Set around init; the other
// host functions don't need it.
thread_local const Mod* t_current = nullptr;

fs::path ExecutableFolder() {
#ifdef _WIN32
  std::wstring path(32768, L'\0');
  const DWORD n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
  if (n == 0 || n >= path.size()) return {};
  path.resize(n);
  return fs::path(path).parent_path();
#else
  std::error_code ec;
  const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::path() : exe.parent_path();
#endif
}

#ifdef _WIN32
constexpr const char* kLibraryExtension = ".dll";
#else
constexpr const char* kLibraryExtension = ".so";
#endif

void* OpenLibrary(const fs::path& file, std::string& error) {
#ifdef _WIN32
  // The mod's own folder first for the DLLs it needs itself.
  HMODULE h = LoadLibraryExW(file.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (!h) error = "LoadLibrary failed, error " + std::to_string(GetLastError());
  return h;
#else
  void* h = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!h) error = dlerror() ? dlerror() : "dlopen failed";
  return h;
#endif
}

void* Symbol(void* handle, const char* name) {
#ifdef _WIN32
  return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
#else
  return dlsym(handle, name);
#endif
}

void CloseLibrary(void* handle) {
#ifdef _WIN32
  FreeLibrary(static_cast<HMODULE>(handle));
#else
  dlclose(handle);
#endif
}

// --- Host functions (giants_mod_api.h GiantsModHost) ----------------------------------------------

void HostLog(int level, const char* text) {
  const char* who = t_current ? t_current->name.c_str() : "code mod";
  const char* what = text ? text : "";
  switch (level) {
    case GIANTS_MOD_LOG_DEBUG: REXLOG_DEBUG("Mod {}: {}", who, what); break;
    case GIANTS_MOD_LOG_WARN: REXLOG_WARN("Mod {}: {}", who, what); break;
    case GIANTS_MOD_LOG_ERROR: REXLOG_ERROR("Mod {}: {}", who, what); break;
    default: REXLOG_INFO("Mod {}: {}", who, what); break;
  }
}

uint8_t* HostGuestBase() {
  auto* kernel = rex::system::kernel_state();
  return kernel && kernel->memory() ? kernel->memory()->virtual_membase() : nullptr;
}

int HostGuestPageReadable(uint32_t address) {
  if (address < 0x40000000u || address >= 0xC0000000u) return 0;
  auto* memory = rex::system::kernel_state() ? rex::system::kernel_memory() : nullptr;
  auto* heap = memory ? memory->LookupHeap(address) : nullptr;
  uint32_t protect = 0;
  return heap && heap->QueryProtect(address, &protect) && (protect & rex::memory::kMemoryProtectRead) ? 1 : 0;
}

const char* HostCurrentLevel() {
  thread_local std::string level;
  level = skylanders::dev::CurrentLevel();
  return level.c_str();
}

int HostPortalFigure(int slot, uint8_t out[1024]) {
  static_assert(skylanders::portal::kFigureSize == 1024);
  if (!out || slot < 0 || slot >= skylanders::portal::kMaxFigures) return 0;
  skylanders::portal::SoftwarePortal* portal = skylanders::GetSoftwarePortal();
  if (!portal) return 0;
  const std::optional<skylanders::portal::FigureData> data = portal->Figure(slot);
  if (!data) return 0;
  std::memcpy(out, data->data(), data->size());
  return 1;
}

void HostPortalLockChanged() { skylanders::PortalLockChanged(); }

int HostPortalFigureXp(int slot, uint32_t* uid, uint32_t* xp) {
  std::array<uint8_t, 1024> data{};
  if (!HostPortalFigure(slot, data.data())) return 0;
  skylanders::portal::FigureData figure{};
  std::memcpy(figure.data(), data.data(), figure.size());
  const auto stats = skylanders::portal::ParseFigureStats(figure);
  if (!stats) return 0;
  if (uid) *uid = uint32_t(data[0]) << 24 | uint32_t(data[1]) << 16 | uint32_t(data[2]) << 8 | data[3];
  if (xp) *xp = stats->xp;
  return 1;
}

// --- Banners ---------------------------------------------------------------------------------------

struct Banner {
  struct Part {
    std::string text;
    ImU32 colour;
  };
  std::vector<Part> parts;
};

std::mutex g_banner_mutex;
std::deque<Banner> g_banner_inbox;  // from any thread, until the UI thread takes them

using Clock = std::chrono::steady_clock;
constexpr float kFadeSeconds = 0.25f;
constexpr float kHoldSeconds = 3.5f;
constexpr float kHoldSecondsBusy = 1.8f;  // while more are waiting

// The game's hint banner: a see-through dark rounded box at the top middle, the text in the game's
// font with an outline (as Archipelago's pop-ups were drawn before mods).
class BannerDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit BannerDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {
    // Registered only while there is something to show: a registered dialog makes the presenter
    // paint from the UI thread.
    drawer->RemoveDialog(this);
  }

  void Take() {
    {
      std::lock_guard lock(g_banner_mutex);
      while (!g_banner_inbox.empty()) {
        queue_.push_back({std::move(g_banner_inbox.front()), std::nullopt});
        g_banner_inbox.pop_front();
      }
    }
    if (!queue_.empty() && !registered_) {
      imgui_drawer()->AddDialog(this);
      registered_ = true;
    }
  }

  void Unregister() {
    if (registered_) imgui_drawer()->RemoveDialog(this);
    registered_ = false;
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    using namespace skylanders::menu_draw;
    const auto now = Clock::now();
    float age = 0, total = 0;
    while (!queue_.empty()) {
      Pending& front = queue_.front();
      if (!front.since) front.since = now;
      total = 2 * kFadeSeconds + (queue_.size() > 1 ? kHoldSecondsBusy : kHoldSeconds);
      age = std::chrono::duration<float>(now - *front.since).count();
      if (age < total) break;
      queue_.pop_front();
    }
    if (queue_.empty()) {
      imgui_drawer()->RemoveDialog(this);
      registered_ = false;
      return;
    }
    const Banner& banner = queue_.front().banner;
    SetScale(io.DisplaySize.y / 1080.0f);
    const float alpha = std::clamp(std::min(age, total - age) / kFadeSeconds, 0.0f, 1.0f);

    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##mod_banner", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int first_vertex = dl->VtxBuffer.Size;

    const float size = S(30);
    float text_w = 0, text_h = 0;
    for (const Banner::Part& part : banner.parts) {
      const ImVec2 ts = TextSize(BoldFont(), size, part.text);
      text_w += ts.x;
      text_h = std::max(text_h, ts.y);
    }
    // Long text: the box keeps to 90 % of the width, the text is cut at its edge.
    const float pad_x = S(30), pad_y = S(14);
    const float w = std::min(text_w + 2 * pad_x, io.DisplaySize.x * 0.9f);
    const float h = text_h + 2 * pad_y;
    // A little slide down as it comes in.
    const float slide = (1 - std::clamp(age / kFadeSeconds, 0.0f, 1.0f)) * S(12);
    const float cx = io.DisplaySize.x / 2, top = io.DisplaySize.y * 0.11f - slide;
    const ImVec2 p0{cx - w / 2, top}, p1{cx + w / 2, top + h};
    dl->AddRectFilled({p0.x, p0.y + S(4)}, {p1.x, p1.y + S(4)}, IM_COL32(0, 0, 0, 90), S(14));
    dl->AddRectFilled(p0, p1, IM_COL32(12, 12, 18, 205), S(14));
    dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 40), S(14), 0, S(1.5f));
    dl->PushClipRect({p0.x + S(8), p0.y}, {p1.x - S(8), p1.y}, true);
    float x = std::max(p0.x + pad_x, cx - text_w / 2);
    for (const Banner::Part& part : banner.parts) {
      OutlinedLabel(dl, BoldFont(), size, {x, CapCentredY((p0.y + p1.y) / 2, size)}, part.colour, part.text, S(2));
      x += TextSize(BoldFont(), size, part.text).x;
    }
    dl->PopClipRect();
    FadeVertices(dl, first_vertex, alpha);
    ImGui::End();
  }

 private:
  struct Pending {
    Banner banner;
    std::optional<Clock::time_point> since;
  };
  std::deque<Pending> queue_;
  bool registered_ = false;
};

std::unique_ptr<BannerDialog> g_banner_dialog;

void HostShowBanner(const GiantsModTextPart* parts, uint32_t count) {
  if (!parts || count == 0) return;
  Banner banner;
  for (uint32_t i = 0; i < count && i < 32; ++i) {
    if (parts[i].text) banner.parts.push_back({parts[i].text, ImU32(parts[i].colour)});
  }
  if (banner.parts.empty()) return;
  {
    std::lock_guard lock(g_banner_mutex);
    if (g_banner_inbox.size() >= 64) g_banner_inbox.pop_front();  // a mod gone wild can't fill memory
    g_banner_inbox.push_back(std::move(banner));
  }
  if (g_run_on_ui_thread) {
    g_run_on_ui_thread([] {
      if (g_banner_dialog) g_banner_dialog->Take();
    });
  }
}

void HostPortalLevelRestarted() { skylanders::LevelRestarted(); }

void HostPortalRules(int active, int team_size) { skylanders::run::SetOutsideRules(active != 0, team_size); }

// --- Loading -------------------------------------------------------------------------------------

void FillHost(Mod& mod) {
  GiantsModHost& h = mod.host;
  h.size = sizeof(GiantsModHost);
  h.api_version = GIANTS_MOD_API_VERSION;
  h.game_version = skylanders::xex::GameVersion();
  h.user_data_folder = g_user_data_folder.c_str();
  h.mod_folder = mod.folder.c_str();
  h.log = HostLog;
  h.guest_base = HostGuestBase;
  h.guest_page_readable = HostGuestPageReadable;
  h.current_level = HostCurrentLevel;
  h.show_banner = HostShowBanner;
  h.portal_figure = HostPortalFigure;
  h.portal_lock_changed = HostPortalLockChanged;
  h.portal_figure_xp = HostPortalFigureXp;
  h.portal_rules = HostPortalRules;
  h.portal_level_restarted = HostPortalLevelRestarted;
}

}  // namespace

void LoadCodeMods(const fs::path& user_data_root, std::function<void(std::function<void()>)> run_on_ui_thread) {
  if (!g_mods.empty()) return;
  g_run_on_ui_thread = std::move(run_on_ui_thread);
  g_user_data_folder = skylanders::Utf8Path(user_data_root);
  const fs::path folder = ExecutableFolder() / "mods";
  std::error_code ec;
  if (!fs::is_directory(folder, ec)) return;
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(folder, ec)) {
    std::error_code fec;
    if (!entry.is_regular_file(fec)) continue;
    std::string ext = skylanders::Utf8Path(entry.path().extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (ext == kLibraryExtension) files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end());
  REXLOG_INFO("Code mods: {} in {}", files.size(), skylanders::Utf8Path(folder));
  for (const fs::path& file : files) {
    auto mod = std::make_unique<Mod>();
    mod->name = skylanders::Utf8Path(file.filename());
    mod->folder = skylanders::Utf8Path(folder);
    std::string error;
    mod->handle = OpenLibrary(file, error);
    if (!mod->handle) {
      REXLOG_WARN("Code mods: {} not loaded: {}", mod->name, error);
      continue;
    }
    auto init = reinterpret_cast<GiantsModInitFn>(Symbol(mod->handle, GIANTS_MOD_INIT_NAME));
    if (!init) {
      REXLOG_WARN("Code mods: {} has no {}; not a mod for this game", mod->name, GIANTS_MOD_INIT_NAME);
      CloseLibrary(mod->handle);
      continue;
    }
    FillHost(*mod);
    mod->events = {};
    mod->events.size = sizeof(GiantsModEvents);
    t_current = mod.get();
    int ok = 0;
    try {
      ok = init(&mod->host, &mod->events);
    } catch (...) {
      ok = 0;
    }
    t_current = nullptr;
    if (!ok) {
      REXLOG_WARN("Code mods: {} declined to load", mod->name);
      CloseLibrary(mod->handle);
      continue;
    }
    // The mod may have been built against an older header: the events it didn't know stay null.
    REXLOG_INFO("Code mods: {} loaded", mod->name);
    g_mods.push_back(std::move(mod));
  }
}

void RegisterBanners(rex::ui::ImGuiDrawer* drawer) {
  if (!g_banner_dialog && drawer) g_banner_dialog = std::make_unique<BannerDialog>(drawer);
  // Banners a mod showed before the dialog existed.
  if (g_banner_dialog) g_banner_dialog->Take();
}

void Shutdown() {
  for (const auto& mod : g_mods) {
    if (mod->events.shutdown) mod->events.shutdown();
  }
  if (g_banner_dialog) g_banner_dialog->Unregister();
  g_banner_dialog.reset();
  // The libraries stay loaded: a thread of theirs may still be running as the process ends.
}

bool Any() { return !g_mods.empty(); }

// Every mod that has the event, in load order.
#define GIANTS_EACH_MOD(event) \
  for (const auto& mod : g_mods) \
    if (auto* fn = mod->events.event)

void ScriptAssign(uint32_t target) {
  GIANTS_EACH_MOD(script_assign) fn(target);
}

void ScriptValueStored(uint32_t cell, uint32_t type, uint32_t target, uint32_t target_type) {
  GIANTS_EACH_MOD(script_value_stored) fn(cell, type, target, target_type);
}

bool MacroUsed(uint32_t def) {
  bool skip = false;
  GIANTS_EACH_MOD(macro_used) skip = fn(def) != 0 || skip;
  return skip;
}

void ParameterBound(uint32_t param) {
  GIANTS_EACH_MOD(parameter_bound) fn(param);
}

void ParameterValue(uint32_t param, uint32_t value) {
  GIANTS_EACH_MOD(parameter_value) fn(param, value);
}

void LevelFinished(std::string_view level) {
  if (g_mods.empty()) return;
  const std::string text(level);
  GIANTS_EACH_MOD(level_finished) fn(text.c_str());
}

void SoulGem(std::string_view level) {
  if (g_mods.empty()) return;
  const std::string text(level);
  GIANTS_EACH_MOD(soul_gem) fn(text.c_str());
}

void AchievementUnlocked(uint32_t id) {
  GIANTS_EACH_MOD(achievement_unlocked) fn(id);
}

bool WantsAwards() {
  GIANTS_EACH_MOD(wants_awards) if (fn()) return true;
  return false;
}

double AwardBefore(int kind, double amount, double factor, bool whole) {
  GIANTS_EACH_MOD(award_before) amount = fn(kind, amount, factor, whole ? 1 : 0);
  return amount;
}

double AwardAfter(int kind, double amount, double factor) {
  GIANTS_EACH_MOD(award_after) amount = std::min(amount, fn(kind, amount, factor));
  return amount;
}

bool HasFigureLock() {
  return std::any_of(g_mods.begin(), g_mods.end(), [](const auto& mod) { return mod->events.figure_locked != nullptr; });
}

bool FigureLocked(uint16_t toy, uint16_t variant, bool german, std::string* why) {
  GIANTS_EACH_MOD(figure_locked) {
    std::array<char, 256> text{};
    if (fn(toy, variant, german ? 1 : 0, text.data(), text.size())) {
      text.back() = '\0';
      if (why) *why = text.data();
      return true;
    }
  }
  return false;
}

int FigureStatLocked(uint16_t toy, uint16_t variant, int kind, int number) {
  GIANTS_EACH_MOD(figure_stat_locked) {
    if (const int locked = fn(toy, variant, kind, number)) return locked;
  }
  return 0;
}

#undef GIANTS_EACH_MOD

}  // namespace giantsrecomp::mods
