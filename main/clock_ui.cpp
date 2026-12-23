/**
 * @file clock_ui.cpp
 * @brief Содержимое основного экрана: время, дата, погода, индикатор сети, яркость.
 */
#include "clock_ui.h"
#include "alert_icons.h"      // Значки тревоги
#include "alerts.h"           // Воздушные тревоги
#include "display.h"          // Яркость и защита LVGL
#include "esp_log.h"          // Вывод в Serial
#include "esp_timer.h"        // Время работы устройства
#include "internet_check.h"   // Доступность интернета
#include "provider_om.h"      // Погода Open-Meteo
#include "settings_manager.h" // Координаты и режимы яркости
#include "ui.h"               // Виджеты SquareLine Studio
#include "ui_weather.h"       // Иконки погоды
#include "wifi_manager.h"     // Состояние Wi-Fi

static const char *TAG = "CLOCK";

// Локализация: tm_wday считает дни с воскресенья
static const char *const days_ru[] = {"ВС", "ПН", "ВТ", "СР", "ЧТ", "ПТ", "СБ"};

// Состояние погоды (доступ под app_lock)
static ProviderOM s_provider;             // Провайдер погоды
static bool s_has_weather = false;        // Получены ли данные хотя бы один раз
static weather_data s_weather = {};       // Последние достоверные данные
static std::string s_weather_time = "---"; // Время последнего успешного обновления

bool get_local_time(struct tm *timeinfo) {
  time_t now = time(nullptr);
  localtime_r(&now, timeinfo);
  return timeinfo->tm_year > (2016 - 1900); // До синхронизации часы показывают 1970 год
}

/** @brief Устанавливает иконку погоды; для неизвестного кода скрывает ее. */
static void update_weather_icon(int wmo_code, bool is_day) {
  const lv_img_dsc_t *image = nullptr; // Подходящая иконка
  for (int i = 0; i < weather_icons_count; i++) {
    if (weather_icons[i].code == wmo_code) {
      image = is_day ? weather_icons[i].day_img : weather_icons[i].night_img;
      break;
    }
  }

  if (image != nullptr) {
    lv_img_set_src(ui_uiLabelWeather, image);
    lv_obj_clear_flag(ui_uiLabelWeather, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_uiLabelWeather, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGW(TAG, "Weather code %d not found, icon hidden", wmo_code);
  }
}

bool fetch_weather() {
  if (!wifi_is_connected())
    return false;

  float lat, lon; // Копия координат: запрос выполняется без блокировки экрана и веб-сервера
  {
    AppLock lock;
    lat = settings.lat;
    lon = settings.lon;
    ESP_LOGI(TAG, "Weather update request for %s (%.4f, %.4f)", settings.city, lat, lon);
  }

  weather_data data = s_provider.fetch_current(lat, lon);
  if (!data.is_valid) {
    ESP_LOGW(TAG, "Weather update failed");
    return false;
  }

  AppLock lock;
  s_weather = data;
  s_has_weather = true;
  struct tm now;
  if (get_local_time(&now)) {
    char text[32];
    strftime(text, sizeof(text), "%d.%m.%Y %H:%M:%S", &now);
    s_weather_time = text;
  }
  update_weather_icon(data.wmo_code, data.is_day);
  ESP_LOGI(TAG, "Weather updated: %.1f C, Hum: %d%%, Pres: %d mm, Code: %d, IsDay: %d", data.temperature,
           data.humidity, data.pressure_mm, data.wmo_code, (int)data.is_day);
  return true;
}

int get_weather_code() {
  AppLock lock;
  return s_has_weather ? s_weather.wmo_code : -1;
}

std::string get_weather_update_time() {
  AppLock lock;
  return s_weather_time;
}

/** @brief Выводит температуру и влажность или прочерки, если данных нет. */
static void draw_weather_values() {
  char text[32];
  if (s_has_weather)
    snprintf(text, sizeof(text), "%4.1f °C", s_weather.temperature);
  lv_label_set_text(ui_uiLabelTemp1, s_has_weather ? text : "-- °C");
  if (s_has_weather)
    snprintf(text, sizeof(text), "%d %%", s_weather.humidity);
  lv_label_set_text(ui_uiLabelHumidity1, s_has_weather ? text : "-- %");
}

void update_ui_elements(bool force) {
  static int last_drawn_min = -1; // Последняя выведенная минута
  static int last_drawn_day = -1; // Последний выведенный день месяца
  AppLock lock;

  struct tm now;
  if (!get_local_time(&now)) {
    // Время еще ни разу не получено (нет интернета): прочерки вместо пустого экрана
    if (last_drawn_min == -1) {
      lv_label_set_text(ui_uiLabelTime1, "--:--");
      draw_weather_values();
    }
    return;
  }
  if (!force && now.tm_min == last_drawn_min)
    return;

  check_brightness();

  char text[32];
  strftime(text, sizeof(text), "%H:%M", &now);
  lv_label_set_text(ui_uiLabelTime1, text);

  if (now.tm_mday != last_drawn_day) {
    strftime(text, sizeof(text), "%d.%m.%Y", &now);
    lv_label_set_text(ui_uiLabelDate1, text);
    lv_label_set_text(ui_uiLabelDay1, days_ru[now.tm_wday]);
    last_drawn_day = now.tm_mday;
    // Перерисовка всего экрана нужна только при смене даты
    lv_obj_invalidate(lv_scr_act());
  }

  draw_weather_values();
  lv_refr_now(nullptr); // Время и погода появляются на экране одновременно
  last_drawn_min = now.tm_min;
}

void check_brightness() {
  static int last_applied = -1; // Последняя установленная яркость
  AppLock lock;

  struct tm now;
  if (!get_local_time(&now))
    return;

  int start = settings.night_start_hour;
  int end = settings.night_end_hour;
  bool is_night;
  if (start > end) // Ночь переходит через полночь, например с 22:00 до 07:00
    is_night = now.tm_hour >= start || now.tm_hour < end;
  else // Ночь внутри одних суток, например с 01:00 до 05:00
    is_night = now.tm_hour >= start && now.tm_hour < end;

  int target = is_night ? settings.night_brightness : settings.day_brightness;
  if (target != last_applied) {
    display_set_brightness(target);
    last_applied = target;
    ESP_LOGI(TAG, "Brightness updated to %d (Mode: %s)", target, is_night ? "NIGHT" : "DAY");
  }
}

void update_wifi_indicator() {
  static int last_state = -1; // Прошлое состояние (-1 - еще не определено)

  // 0 - нет Wi-Fi, 1 - Wi-Fi без интернета, 2 - Wi-Fi и интернет
  int state = !wifi_is_connected() ? 0 : internet_is_available() ? 2 : 1;
  if (state == last_state)
    return;
  last_state = state;

  static const uint32_t colors[] = {0xFF0000, 0xFFA500, 0x02C112}; // Красный, желто-оранжевый, зеленый
  static const char *const names[] = {"no WiFi", "WiFi without internet", "WiFi and internet OK"};
  AppLock lock;
  lv_obj_set_style_bg_color(ui_WiFiStatus, lv_color_hex(colors[state]), LV_PART_MAIN | LV_STATE_DEFAULT);
  ESP_LOGI(TAG, "Network status: %s", names[state]);
}

void update_alert_icon() {
  static int last_shown = -1; // Последнее выведенное состояние

  alerts_info_t info = alerts_get();
  int shown = info.state * 100 + info.level * 10 + info.threat; // Состояние одним числом
  if (shown == last_shown)
    return;
  last_shown = shown;

  AppLock lock;
  const lv_img_dsc_t *image = nullptr; // nullptr - значок не нужен
  uint32_t color = 0x808080;           // Серый: данных нет
  if (info.state == ALERTS_NO_DATA || info.state == ALERTS_REJECTED) {
    image = &alert_icon_unknown;
  } else if (info.state == ALERTS_OK && info.level != ALERT_NONE) {
    bool red = info.level == ALERT_RED;
    color = red ? 0xFF0000 : 0xFFA500; // Красный или оранжевый
    // Если вид угрозы не указан: желтый уровень - дрон, красный - ракета
    bool missile = info.threat == THREAT_MISSILE || (info.threat == THREAT_UNKNOWN && red);
    image = missile ? &alert_icon_missile : &alert_icon_drone;
  }

  if (image != nullptr) {
    lv_img_set_src(ui_AlertIcon, image);
    lv_obj_set_style_img_recolor(ui_AlertIcon, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_clear_flag(ui_AlertIcon, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_AlertIcon, LV_OBJ_FLAG_HIDDEN);
  }
}

void handle_weather_test() {
  static const int64_t INTERVAL_US = 2 * 1000000LL; // Смена иконки каждые 2 с
  static int64_t last_change = 0;                   // Время прошлой смены, мкс
  static int step = 0;                              // Четный шаг - день, нечетный - ночь

  if (esp_timer_get_time() - last_change < INTERVAL_US)
    return;
  last_change = esp_timer_get_time();

  AppLock lock;
  const WeatherIconMap &icon = weather_icons[step / 2];
  ESP_LOGI(TAG, "[TEST] Weather icon: code %d, mode: %s", icon.code, step % 2 == 0 ? "DAY" : "NIGHT");
  update_weather_icon(icon.code, step % 2 == 0);
  step = (step + 1) % (weather_icons_count * 2);
}
