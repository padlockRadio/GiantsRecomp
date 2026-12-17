/* hello_mod: the smallest useful code mod (docs/mods.md). It says hello in the log, shows a banner
 * when a level is finished or a Soul Gem is picked up, and counts the script macros it saw.
 * Build: cmake -DGIANTSRECOMP_EXAMPLE_MOD=ON, or any C compiler with giants_mod_api.h. */

#include <stdio.h>

#include "giants_mod_api.h"

static const GiantsModHost* g_host;
static unsigned long g_macros;

static void Banner(const char* lead, const char* rest) {
  GiantsModTextPart parts[2] = {{lead, 0xFF28D6FFu}, {rest, 0xFFFFFFFFu}}; /* yellow, white */
  g_host->show_banner(parts, 2);
}

static void OnLevelFinished(const char* level) {
  char text[160];
  snprintf(text, sizeof(text), " %s finished", level);
  Banner("Hello mod:", text);
}

static void OnSoulGem(const char* level) {
  char text[160];
  snprintf(text, sizeof(text), " a Soul Gem in %s", level);
  Banner("Hello mod:", text);
}

static int OnMacro(uint32_t def) {
  (void)def;
  ++g_macros;
  return 0; /* let every macro run */
}

static void OnShutdown(void) {
  char text[96];
  snprintf(text, sizeof(text), "goodbye after %lu script macros", g_macros);
  g_host->log(GIANTS_MOD_LOG_INFO, text);
}

GIANTS_MOD_EXPORT int GiantsModInit(const GiantsModHost* host, GiantsModEvents* events) {
  if (host->api_version < GIANTS_MOD_API_VERSION) return 0; /* a game older than this mod */
  g_host = host;
  host->log(GIANTS_MOD_LOG_INFO, "hello from the example mod");
  events->level_finished = OnLevelFinished;
  events->soul_gem = OnSoulGem;
  events->macro_used = OnMacro;
  events->shutdown = OnShutdown;
  return 1;
}
