#include "gtav_cheat_menu.h"

#include "game_menu.h"
#include "gtav_cheats.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/virtual_key.h>
#include <rex/ui/windowed_app_context.h>

#include <deque>
#include <mutex>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_debug_menu, false, "GTAV",
                    "Test builds: the test places and the place to the log on the game menu's Cheats tab");

namespace {

using Setting = blur::GameMenuDialog::Setting;

constexpr int kRussian = 6;

struct Text {
  const char* en;
  const char* ru;
};

struct Item {
  Text label;
  std::string command;
};

std::mutex g_mutex;
std::deque<std::string> g_commands;
rex::ui::WindowInputListener* g_input = nullptr;

const Text kCodeHelp = {
    "The game's own Xbox 360 cheat code, entered for you: the game applies it by its own rules, as when typed on "
    "the pad",
    "Код игры с Xbox 360, введённый за вас: игра включает его по своим правилам, как при вводе с пульта"};
const Text kTrainerHelp = {"As in the PC trainers, by the rules of the game's codes: refused when they would be",
                           "Как в трейнерах для ПК, по правилам кодов игры: нельзя там, где нельзя коды"};
const Text kToggleHelp = {"Holds until turned off, the game restarts or the rules of the game's codes end it (missions)",
                          "Действует, пока не выключить, не перезапустить игру или правила кодов игры не снимут (миссии)"};

Setting Row(bool ru, Text label, std::string key, Text help, const std::vector<Item>& items, bool instant = false) {
  Setting s;
  s.label = ru ? label.ru : label.en;
  s.key = std::move(key);
  s.help = ru ? help.ru : help.en;
  s.action = true;
  s.instant = instant;
  s.always_in_file = false;
  for (const Item& item : items)
    s.choices.push_back({ru ? item.label.ru : item.label.en, item.command, ""});
  return s;
}

Setting Toggle(bool ru, Text label, std::string key, const std::string& command) {
  return Row(ru, label, std::move(key), kToggleHelp,
             {{{"Off", "Выкл."}, command + " 0"}, {{"On", "Вкл."}, command + " 1"}}, true);
}

void AddTestRows(std::vector<Setting>& rows, bool ru) {
  const Text help = {"Test builds: the run is not marked as a cheat", "Тестовые сборки: читом не отмечается"};
  rows.push_back(Row(ru, {"Test: places", "Проверка: точки"}, "gtav_cheat_test_tp", help,
                     {{{"Downtown square", "Центр, площадь"}, "tp 195 -933 31 351"},
                      {{"Downtown road", "Центр, дорога"}, "tp 229.5 -980.5 29.5 352"},
                      {{"Night street of the bench", "Ночная улица из замера"}, "tp 273.9 -1832.4 26.9 351"},
                      {{"Desert bushes", "Пустыня, кусты"}, "tp 1747 3273 41.3 180"},
                      {{"Franklin's aunt's house, mirror", "Дом Франклина, зеркало"}, "tp -16.5 -1437.5 31.1"},
                      {{"Wires at the Grove Street station", "Провода у заправки, Гроув-стрит"}, "tp -50 -1780 31 135"}}));
  rows.push_back(Row(ru, {"Test: place to the log", "Проверка: место в журнал"}, "gtav_cheat_test_pos", help,
                     {{{"Write", "Записать"}, "pos"}}));
}

void Rows(std::vector<Setting>& rows, int language_row, const std::string&) {
  const bool ru = language_row == kRussian;
  rows.clear();
  // Not a cheat: the menu's own Frame rate row was cleared with the rest, so the modes could not be chosen in the game.
  // 2026-12-24 (the user): three profiles, 720p or 1080p, frame generation on or off; the rest only with gtav_debug_menu.
  // The menu applies it at once and writes it to gtav.toml when it closes.
  Setting mode;
  mode.key = "frame_cap";
  mode.label = ru ? "Профиль питания" : "Power profile";
  mode.help = ru ? "Только частоты процессора, графики и памяти. Картинка не меняется."
                 : "Processor, graphics and memory speeds only. The picture never changes. Battery: low clocks, lasts longest. "
                   "Balanced: in between. Performance: the highest clocks, for the most fps.";
  mode.choices = {{ru ? "Батарея" : "Battery", "Battery", "\"Battery\""},
                  {ru ? "Баланс" : "Balanced", "Balanced", "\"Balanced\""},
                  {ru ? "Производительность" : "Performance", "MaxFps", "\"MaxFps\""}};
  const bool developer = REXCVAR_GET(gtav_debug_menu);
  if (developer) {
    mode.choices.push_back({"Auto (full detail)", "Auto", "\"Auto\""});
    mode.choices.push_back({"30 fps", "30", "\"30\""});
  }
  rows.push_back(std::move(mode));
  // The player has one picture, 720p (the user, 2026-12-24): the Switch Lite's screen has 1280x720 pixels.
  if (developer && rex::cvar::GetFlagInfo("gtav_picture")) {  // gtav_settings.cpp; applied by gtav_high_fps.cpp
    Setting picture;
    picture.key = "gtav_picture";
    picture.label = ru ? "Качество картинки" : "Picture quality";
    picture.help = ru ? "3D всегда в 720 строк. Экран Switch Lite - 720p: 1080p на нём сжимается, выглядит почти так же и стоит кадров."
                      : "The 3D is always drawn at 720 lines. The Switch Lite's screen is 720p: 1080p is shrunk to fit it, looks almost "
                      "the same and costs frames.";
    picture.choices = {{"720p", "2", "2"}, {"1080p", "1", "1"}};
    picture.choices.push_back({"1080p from frames", "4", "4"});
    picture.choices.push_back({"720p from frames", "5", "5"});
    picture.choices.push_back({"Fast 720p", "3", "3"});
    picture.choices.push_back({"The console's mode", "0", "0"});
    rows.push_back(std::move(picture));
  }
  if (rex::cvar::GetFlagInfo("gtav_frame_generation")) {  // gtav_high_fps.cpp
    Setting frames;
    frames.key = "gtav_frame_generation";
    frames.label = ru ? "Генерация кадров" : "Frame generation";
    frames.help = ru ? "Плавнее движение: недостающие до 60 кадры достраиваются, при любой частоте игры. Управление чуть медленнее."
                     : "Smoother motion: fills up to the screen's 60 from however many frames the game makes. The controls "
                       "answer a little later.";
    frames.choices = {{ru ? "Выкл" : "Off", "0", "0"}, {ru ? "Вкл" : "On", "2", "2"}};
    if (developer) frames.choices.push_back({"Lossless Scaling", "1", "1"});
    rows.push_back(std::move(frames));
  }
  if (developer && rex::cvar::GetFlagInfo("gtav_mode_clocks")) {  // gtav_clocks.cpp
    Setting clocks;
    clocks.key = "gtav_mode_clocks";
    clocks.label = "Clock speeds";
    clocks.help = "Set by the profile, for this game only, or the player's own Horizon OC profile.";
    clocks.choices = {{"Set by the profile", "true", "true"}, {"My own (Horizon OC)", "false", "false"}};
    rows.push_back(std::move(clocks));
  }
  rows.push_back(Row(ru, {"Teleport", "Телепорт"}, "gtav_cheat_teleport",
                     {"To the marker: set a waypoint on the pause map first; in a vehicle, the vehicle goes too; by the "
                      "rules of the game's codes",
                      "К метке: сначала поставьте метку на карте паузы; в машине переносит вместе с ней; по правилам "
                      "кодов игры"},
                     {{{"To the map marker", "К метке на карте"}, "waypoint"},
                      {{"Michael's house", "Дом Майкла"}, "go -852.4 160.0 65.6"},
                      {{"Franklin's house", "Дом Франклина"}, "go 7.9 548.1 175.5"},
                      {{"Trevor's trailer", "Трейлер Тревора"}, "go 1985.7 3812.2 32.2"},
                      {{"Los Santos airport", "Аэропорт Лос-Сантоса"}, "go -1336.0 -3044.0 13.9"},
                      {{"Pier, Ferris wheel", "Пирс, колесо обозрения"}, "go -1670.7 -1125.0 13.0"},
                      {{"Vanilla Unicorn", "Ванилла Юникорн"}, "go 127.4 -1307.7 29.2"},
                      {{"Elysian Island", "Остров Элизиан"}, "go 338.2 -2715.9 38.5"},
                      {{"Mount Chiliad", "Гора Чилиад"}, "go 425.4 5614.3 766.5"},
                      {{"Fort Zancudo", "Форт-Занкудо"}, "go -2047.4 3132.1 32.8"},
                      {{"Sandy Shores airfield", "Аэродром Сэнди-Шорс"}, "go 1747.0 3273.7 41.1"},
                      {{"McKenzie airfield", "Аэродром Маккензи"}, "go 2121.7 4796.3 41.1"},
                      {{"Wind farm", "Ветряки"}, "go 2354.0 1830.3 101.1"},
                      {{"Chumash", "Чумаш"}, "go -3192.6 1100.0 20.2"}}));
  rows.push_back(Toggle(ru, {"Always invincible", "Бессмертие навсегда"}, "gtav_cheat_god", "god"));
  rows.push_back(Toggle(ru, {"Infinite ammo", "Бесконечные патроны"}, "gtav_cheat_ammo", "ammo"));
  rows.push_back(Toggle(ru, {"Never wanted", "Без розыска"}, "gtav_cheat_never_wanted", "neverwanted"));
  rows.push_back(Row(ru, {"Player: game codes", "Игрок: коды игры"}, "gtav_cheat_player", kCodeHelp,
                     {{{"Invincibility, 5 minutes", "Бессмертие на 5 минут"}, "code INVINCIBILITY"},
                      {{"Max health and armor", "Здоровье и броня"}, "code HEALTH_ARMOR"},
                      {{"Recharge special ability", "Зарядить способность"}, "code ABILITY"},
                      {{"Fast run", "Быстрый бег"}, "code FAST_RUN"},
                      {{"Fast swim", "Быстрое плавание"}, "code FAST_SWIM"},
                      {{"Super jump", "Суперпрыжок"}, "code SUPER_JUMP"},
                      {{"Parachute", "Парашют"}, "code PARACHUTE"},
                      {{"Skyfall", "Падение с неба"}, "code SKYFALL"},
                      {{"Drunk mode", "Опьянение"}, "code DRUNK"}}));
  rows.push_back(Row(ru, {"Weapons: game codes", "Оружие: коды игры"}, "gtav_cheat_weapons", kCodeHelp,
                     {{{"Weapons and ammo", "Оружие и патроны"}, "code WEAPONS"},
                      {{"Explosive ammo", "Взрывные пули"}, "code EXPLOSIVE_AMMO"},
                      {{"Flaming bullets", "Огненные пули"}, "code FLAMING_BULLETS"},
                      {{"Explosive melee", "Взрывные удары"}, "code EXPLOSIVE_MELEE"},
                      {{"Slow motion aim", "Замедление при прицеливании"}, "code SLOWMO_AIM"}}));
  rows.push_back(Row(ru, {"Vehicles: game codes", "Транспорт: коды игры"}, "gtav_cheat_code_vehicles", kCodeHelp,
                     {{{"Buzzard", "Buzzard"}, "code BUZZARD"},
                      {{"Comet", "Comet"}, "code COMET"},
                      {{"Sanchez", "Sanchez"}, "code SANCHEZ"},
                      {{"Trashmaster", "Trashmaster"}, "code TRASHMASTER"},
                      {{"Limo", "Limo"}, "code LIMO"},
                      {{"Stunt plane", "Трюковой самолёт"}, "code STUNT_PLANE"},
                      {{"Caddy", "Caddy"}, "code CADDY"},
                      {{"Rapid GT", "Rapid GT"}, "code RAPID_GT"},
                      {{"Duster", "Duster"}, "code DUSTER"},
                      {{"PCJ-600", "PCJ-600"}, "code PCJ600"},
                      {{"BMX", "BMX"}, "code BMX"}}));
  rows.push_back(Row(ru, {"Vehicles", "Транспорт"}, "gtav_cheat_vehicles", kTrainerHelp,
                     {{{"Nearest car", "Ближайшая машина"}, "car"},
                      {{"Adder", "Adder"}, "spawn ADDER"},
                      {{"Entity XF", "Entity XF"}, "spawn ENTITYXF"},
                      {{"Cheetah", "Cheetah"}, "spawn CHEETAH"},
                      {{"Infernus", "Infernus"}, "spawn INFERNUS"},
                      {{"Banshee", "Banshee"}, "spawn BANSHEE"},
                      {{"Sultan", "Sultan"}, "spawn SULTAN"},
                      {{"Dominator", "Dominator"}, "spawn DOMINATOR"},
                      {{"Bati 801", "Bati 801"}, "spawn BATI"},
                      {{"Akuma", "Akuma"}, "spawn AKUMA"},
                      {{"Police cruiser", "Полиция"}, "spawn POLICE"},
                      {{"Ambulance", "Скорая"}, "spawn AMBULANCE"},
                      {{"Fire truck", "Пожарная"}, "spawn FIRETRUK"},
                      {{"Taxi", "Такси"}, "spawn TAXI"},
                      {{"Bus", "Автобус"}, "spawn BUS"},
                      {{"Rhino tank", "Танк Rhino"}, "spawn RHINO"},
                      {{"Lazer jet", "Истребитель Lazer"}, "spawn LAZER"},
                      {{"Frogger helicopter", "Вертолёт Frogger"}, "spawn FROGGER"},
                      {{"Cargobob", "Cargobob"}, "spawn CARGOBOB"}}));
  rows.push_back(Row(ru, {"Vehicle", "Машина"}, "gtav_cheat_vehicle", kTrainerHelp,
                     {{{"Repair and wash", "Починить и помыть"}, "repair"}}));
  rows.push_back(Row(ru, {"Wanted level", "Розыск"}, "gtav_cheat_wanted",
                     {"Lower and raise: the game's own Xbox 360 codes, by its rules; clear: as in the PC trainers",
                      "Меньше и больше: коды игры с Xbox 360, по её правилам; снять: как в трейнерах для ПК"},
                     {{{"Lower, game code", "Меньше, код игры"}, "code WANTED_DOWN"},
                      {{"Raise, game code", "Больше, код игры"}, "code WANTED_UP"},
                      {{"Clear", "Снять"}, "wanted"}}));
  rows.push_back(Row(ru, {"Weather", "Погода"}, "gtav_cheat_weather",
                     {"The game's: its own weather changes again", "Как в игре: погода снова меняется сама"},
                     {{{"The game's", "Как в игре"}, "weathergame"},
                      {{"Extra sunny", "Ясно"}, "weather EXTRASUNNY"},
                      {{"Clear", "Безоблачно"}, "weather CLEAR"},
                      {{"Clouds", "Облачно"}, "weather CLOUDS"},
                      {{"Overcast", "Пасмурно"}, "weather OVERCAST"},
                      {{"Rain", "Дождь"}, "weather RAIN"},
                      {{"Thunder", "Гроза"}, "weather THUNDER"},
                      {{"Fog", "Туман"}, "weather FOGGY"},
                      {{"Smog", "Смог"}, "weather SMOG"},
                      {{"Snow", "Снег"}, "weather SNOW"},
                      {{"Light snow", "Лёгкий снег"}, "weather SNOWLIGHT"},
                      {{"Blizzard", "Метель"}, "weather BLIZZARD"},
                      {{"Christmas", "Рождество"}, "weather XMAS"}}));
  rows.push_back(Row(ru, {"Time", "Время"}, "gtav_cheat_time", {"The clock runs on", "Часы идут дальше"},
                     {{{"00:00", "00:00"}, "hour 0"},
                      {{"03:00", "03:00"}, "hour 3"},
                      {{"06:00", "06:00"}, "hour 6"},
                      {{"09:00", "09:00"}, "hour 9"},
                      {{"12:00", "12:00"}, "hour 12"},
                      {{"15:00", "15:00"}, "hour 15"},
                      {{"18:00", "18:00"}, "hour 18"},
                      {{"21:00", "21:00"}, "hour 21"}}));
  rows.push_back(Row(ru, {"Stop the clock", "Остановить время"}, "gtav_cheat_freeze_time",
                     {"Holds until turned off or the game restarts", "Действует, пока не выключить или не перезапустить игру"},
                     {{{"Off", "Выкл."}, "freezetime 0"}, {{"On", "Вкл."}, "freezetime 1"}}, true));
  rows.push_back(Row(ru, {"World: game codes", "Мир: коды игры"}, "gtav_cheat_world", kCodeHelp,
                     {{{"Change weather", "Сменить погоду"}, "code WEATHER"},
                      {{"Slow motion", "Замедление"}, "code SLOWMO"},
                      {{"Moon gravity", "Лунная гравитация"}, "code MOON_GRAVITY"},
                      {{"Slidey cars", "Скользкие машины"}, "code SLIDEY_CARS"}}));
  rows.push_back(Row(ru, {"Money", "Деньги"}, "gtav_cheat_money",
                     {"Added to the current character's money, saved with the game; by the rules of the game's codes",
                      "Добавляет деньги текущему герою, они сохраняются с игрой; по правилам кодов игры"},
                     {{{"+$100,000", "+$100 000"}, "money 100000"}, {{"+$1,000,000", "+$1 000 000"}, "money 1000000"}}));
  if (REXCVAR_GET(gtav_debug_menu))
    AddTestRows(rows, ru);
}

blur::GameMenuTab Tab(int language_row) {
  if (language_row == kRussian)
    return {"Чит-меню", "Вверх/вниз: выбор   Влево/вправо: вариант   A: выполнить   L/R: вкладки   +: закрыть"};
  return {"Settings and cheats", "Up/Down: choose   Left/Right: option   A: do it   L/R: tabs   +: close"};
}

std::string Value(const Setting& row) {
  const std::string& raw = row.choices.front().raw;
  const std::string command = raw.substr(0, raw.find(' '));
  return command + (gtav::cheats::ToggleOn(command) ? " 1" : " 0");
}

void Queue(const std::string& command) {
  std::lock_guard lock(g_mutex);
  g_commands.push_back(command);
  REXLOG_INFO("[cheat menu] {}", command);
}

rex::ui::VirtualKey KeyOf(const std::string& name) {
  using rex::ui::VirtualKey;
  if (name == "F8") return VirtualKey::kF8;
  if (name == "UP") return VirtualKey::kUp;
  if (name == "DOWN") return VirtualKey::kDown;
  if (name == "LEFT") return VirtualKey::kLeft;
  if (name == "RIGHT") return VirtualKey::kRight;
  if (name == "ENTER") return VirtualKey::kReturn;
  if (name == "ESCAPE") return VirtualKey::kEscape;
  if (name == "PAGEUP") return VirtualKey::kPrior;
  if (name == "PAGEDOWN") return VirtualKey::kNext;
  return VirtualKey::kNone;
}

}  // namespace

void GtavInstallCheatMenu(rex::ui::ImGuiDrawer* drawer) {
  g_input = drawer;
  blur::SetGameMenuRows(Rows);
  blur::SetGameMenuTab(Tab);
  blur::SetGameMenuValue(Value);
  blur::SetGameMenuCommand(Queue);
}

std::string GtavTakeMenuCommand() {
  std::lock_guard lock(g_mutex);
  if (g_commands.empty())
    return {};
  std::string command = std::move(g_commands.front());
  g_commands.pop_front();
  return command;
}

void GtavMenuKey(const std::string& name) {
  const rex::ui::VirtualKey key = KeyOf(name);
  rex::ui::WindowedAppContext* app = rex::Runtime::instance()->app_context();
  if (key == rex::ui::VirtualKey::kNone || !app || !g_input)
    return;
  app->CallInUIThread([key] {
    rex::ui::KeyEvent down(nullptr, key, 1, false, false, false, false, false);
    if (!rex::ui::ProcessKeyEvent(down))
      g_input->OnKeyDown(down);
    rex::ui::KeyEvent up(nullptr, key, 1, true, false, false, false, false);
    g_input->OnKeyUp(up);
  });
}
