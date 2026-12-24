#include "gtav_settings.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ui/switch_saltynx.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

REXCVAR_DEFINE_BOOL(gtav_settings_file, true, "GTAV",
                    "The pause menu's port settings are read from gtav_settings.ini next to the executable when the "
                    "game starts and saved there when the player changes one. false: the config's values only");
REXCVAR_DEFINE_INT32(gtav_resolution, 432, "GTAV",
                     "Height of the 3D picture in handheld mode, in lines: 432 (768x432), 576 (1024x576) or 720 "
                     "(1280x720). Applied when the game starts: it sets banjo_renut_render_height_handheld")
    .range(432, 720);
REXCVAR_DEFINE_INT32(gtav_picture, 0, "GTAV",
                     "The picture: 1 = 1920x1080 with the 3D at banjo_renut_render_height_docked lines (720), which the "
                     "Switch Lite shrinks to its screen; 2 = 1280x720 with the 3D at 720 lines, sharpened; 3 = 1280x720 "
                     "with the 3D between banjo_renut_dynamic_handheld_low and _high lines; 4 and 5 (EXPERIMENTAL) = 1920x1080 "
                     "and 1280x720 put together over the frames from 3D of gtav_temporal_height lines (gtav_temporal); 0 = the console's mode, or "
                     "Reverse-NX's, decides")
    .range(0, 5);
REXCVAR_DEFINE_INT32(gtav_temporal_height, 540, "GTAV", "gtav_picture 4 and 5: the 3D's lines").range(360, 720);
REXCVAR_DEFINE_BOOL(gtav_upscaler, true, "GTAV",
                    "EXPERIMENTAL: without the developer menu the picture is 5: 1280x720 put together over the frames, the 3D "
                    "at as many lines (468 to 720) as the GPU has time for. false: 2, the 3D at 720 lines always");
REXCVAR_DECLARE(bool, gtav_debug_menu);
REXCVAR_DECLARE(bool, gtav_temporal);
REXCVAR_DECLARE(bool, gtav_temporal_dynamic);
REXCVAR_DECLARE(bool, banjo_renut_dynamic_resolution_docked);
REXCVAR_DECLARE(int32_t, banjo_renut_render_height_docked);
REXCVAR_DECLARE(bool, banjo_renut_dynamic_resolution_handheld);
REXCVAR_DECLARE(bool, gtav_sharpen_native);
REXCVAR_DECLARE(int32_t, gtav_density);
REXCVAR_DECLARE(int32_t, banjo_renut_render_height_handheld);

namespace gtav::settings {

namespace {

constexpr std::string_view kSettings[] = {
    "gtav_resolution",
    "gtav_density",
    "banjo_renut_upscale_filter",
    "gtav_lod_scale",
    "gtav_shadow_cascade_scale",
#if REX_PLATFORM_SWITCH
    "input_gyro",
    "input_gyro_sensitivity",
#endif
};

std::filesystem::path Path() { return rex::filesystem::GetExecutableFolder() / "gtav_settings.ini"; }

void Read() {
  std::ifstream in(Path());
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string name = line.substr(0, eq), value = line.substr(eq + 1);
    if (std::find(std::begin(kSettings), std::end(kSettings), name) == std::end(kSettings)) continue;
    if (rex::cvar::SetFlagByName(name, value)) REXLOG_INFO("[settings] {} = {} (gtav_settings.ini)", name, value);
  }
}

}  // namespace

void Save() {
  if (!REXCVAR_GET(gtav_settings_file)) return;
  std::ofstream out(Path());
  for (std::string_view name : kSettings) out << name << '=' << rex::cvar::GetFlagByName(name) << '\n';
}

void ApplyPicture() {
  static int32_t applied = 0;
  const int32_t picture = REXCVAR_GET(gtav_picture);
  if (picture == applied) return;
  applied = picture;
  rex::ui::switch_saltynx::ForceMode(picture == 1 || picture == 4 ? 1 : picture >= 2 ? 0 : -1);
  static const int32_t docked_height = REXCVAR_GET(banjo_renut_render_height_docked);
  REXCVAR_SET(gtav_temporal, picture >= 4);
  REXCVAR_SET(banjo_renut_render_height_docked, picture == 4 ? REXCVAR_GET(gtav_temporal_height) : docked_height);
  static const bool docked_dynamic = REXCVAR_GET(banjo_renut_dynamic_resolution_docked);
  const bool own_range = REXCVAR_GET(gtav_temporal_dynamic);
  REXCVAR_SET(banjo_renut_dynamic_resolution_docked, picture == 4 ? own_range : docked_dynamic);
  REXCVAR_SET(banjo_renut_dynamic_resolution_handheld, picture == 5 ? own_range : picture != 2);
  REXCVAR_SET(gtav_sharpen_native, picture == 2);
  if (picture == 2) REXCVAR_SET(banjo_renut_render_height_handheld, 720);
  if (picture == 5) REXCVAR_SET(banjo_renut_render_height_handheld, REXCVAR_GET(gtav_temporal_height));
  REXLOG_INFO("[settings] picture {} (gtav_picture)", picture);
}

void Load() {
  // Without the developer menu there is no picture to choose: a kept 1 (1080p, shrunk again by the screen) or another
  // is the 720p of gtav_upscaler.
  if (!REXCVAR_GET(gtav_debug_menu)) REXCVAR_SET(gtav_picture, REXCVAR_GET(gtav_upscaler) ? 5 : 2);
  ApplyPicture();  // before the window opens
  if (REXCVAR_GET(gtav_settings_file)) Read();
  if (REXCVAR_GET(gtav_picture) != 2 && REXCVAR_GET(gtav_picture) != 5)
    REXCVAR_SET(banjo_renut_render_height_handheld, REXCVAR_GET(gtav_resolution));
  REXLOG_INFO("[settings] 3D picture {} lines in handheld mode, population density {} %", REXCVAR_GET(gtav_resolution),
              REXCVAR_GET(gtav_density));
}

}  // namespace gtav::settings
