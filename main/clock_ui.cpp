/**
 * @file clock_ui.cpp
 * @brief Содержимое основного экрана: время, дата, погода, индикатор сети, яркость.
 */
#include "lang.h"             // Тексты на выбранном языке
#include "clock_ui.h"
#include <string.h>           // Длина строки даты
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
#include "wifi_icons.h"       // Значок сети
#include "wifi_manager.h"     // Состояние Wi-Fi

static const char *TAG = "CLOCK"; // Метка сообщений в Serial

// Названия дней на выбранном языке: tm_wday считает дни с воскресенья
static const lang_key_t DAY_KEYS[] = {L_day_0, L_day_1, L_day_2, L_day_3, L_day_4, L_day_5, L_day_6};

// Состояние погоды (доступ под app_lock)
static ProviderOM s_provider;             // Провайдер погоды
static bool s_has_weather = false;        // Получены ли данные хотя бы один раз
static weather_data s_weather = {};       // Последние достоверные данные
static std::string s_weather_time = "---"; // Время последнего успешного обновления

/**
 * @brief Ставит значок тревоги посередине между последней цифрой даты и правым краем экрана.
 * @param date Текст даты, уже выведенный на экран.
 */
static void place_alert_icon(const char *date) {
  lv_obj_update_layout(ui_uiLabelDate1); // Пересчет ширины надписи после смены текста

  // Пустое место внутри надписи справа от последней цифры зависит от самой цифры
  const lv_font_t *font = lv_obj_get_style_text_font(ui_uiLabelDate1, LV_PART_MAIN); // Шрифт даты
  lv_font_glyph_dsc_t glyph; // Размеры последней цифры
  lv_font_get_glyph_dsc(font, &glyph, date[strlen(date) - 1], 0); // 0 - следующего символа нет
  // Пустое поле = ширина знакоместа - отступ слева - ширина самого рисунка цифры
  lv_coord_t margin = glyph.adv_w - glyph.ofs_x - glyph.box_w;

  lv_coord_t date_end = lv_obj_get_x2(ui_uiLabelDate1) - margin; // Правый край последней цифры, пикс.
  lv_coord_t screen_width = lv_obj_get_width(ui_Screen1);        // Ширина экрана, пикс.
  lv_coord_t icon_width = alert_icon_drone.header.w;             // Ширина значка, пикс.

  // Свободное место справа от даты минус значок делится пополам: отступы слева и справа равны.
  // Отсчет от левого края, высота значка не меняется
  lv_obj_set_align(ui_AlertIcon, LV_ALIGN_LEFT_MID);
  lv_obj_set_x(ui_AlertIcon, date_end + (screen_width - date_end - icon_width) / 2);
}

/** @brief Переводит системное время в местное и проверяет его достоверность. */
bool get_local_time(struct tm *timeinfo) {
  time_t now = time(nullptr); // Секунды с 1970 года
  localtime_r(&now, timeinfo);
  return timeinfo->tm_year > (2016 - 1900); // До синхронизации часы показывают 1970 год
}

/** @brief Устанавливает иконку погоды; для неизвестного кода скрывает ее. */
static void update_weather_icon(int wmo_code, bool is_day) {
  const lv_img_dsc_t *image = nullptr; // Подходящая иконка
  // Поиск кода в таблице иконок
  for (int i = 0; i < weather_icons_count; i++) {
    if (weather_icons[i].code == wmo_code) {
      image = is_day ? weather_icons[i].day_img : weather_icons[i].night_img;
      break;
    }
  }

  // Вывод иконки или ее скрытие
  if (image != nullptr) {
    lv_img_set_src(ui_uiLabelWeather, image);
    lv_obj_clear_flag(ui_uiLabelWeather, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_uiLabelWeather, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGW(TAG, "Weather code %d not found, icon hidden", wmo_code);
  }
}

/** @brief Запрашивает погоду и сохраняет ее для экрана и веб-интерфейса. */
bool fetch_weather() {
  if (!wifi_is_connected())
    return false; // Без сети запрос невозможен

  float lat, lon; // Копия координат: запрос выполняется без блокировки экрана и веб-сервера
  {
    AppLock lock;
    lat = settings.lat;
    lon = settings.lon;
    ESP_LOGI(TAG, "Weather update request for %s (%.4f, %.4f)", settings.city, lat, lon);
  }

  weather_data data = s_provider.fetch_current(lat, lon); // Ответ сервиса погоды
  if (!data.is_valid) {
    ESP_LOGW(TAG, "Weather update failed");
    return false;
  }

  // Сохранение данных и времени их получения
  AppLock lock;
  s_weather = data;
  s_has_weather = true;
  struct tm now; // Текущее местное время
  if (get_local_time(&now)) {
    char text[32]; // "ДД.ММ.ГГГГ ЧЧ:ММ:СС", 19 символов
    strftime(text, sizeof(text), "%d.%m.%Y %H:%M:%S", &now);
    s_weather_time = text;
  }
  update_weather_icon(data.wmo_code, data.is_day);
  ESP_LOGI(TAG, "Weather updated: %.1f C, Hum: %d%%, Pres: %d mm, Code: %d, IsDay: %d", data.temperature,
           data.humidity, data.pressure_mm, data.wmo_code, (int)data.is_day);
  return true;
}

/** @brief Возвращает код последней погоды. */
int get_weather_code() {
  AppLock lock;
  return s_has_weather ? s_weather.wmo_code : -1;
}

/** @brief Возвращает время последнего обновления погоды. */
std::string get_weather_update_time() {
  AppLock lock;
  return s_weather_time;
}

/** @brief Выводит температуру и влажность или прочерки, если данных нет. */
static void draw_weather_values() {
  char text[32]; // Значение с единицей измерения
  if (s_has_weather)
    snprintf(text, sizeof(text), "%4.1f °C", s_weather.temperature);
  lv_label_set_text(ui_uiLabelTemp1, s_has_weather ? text : "-- °C");
  if (s_has_weather)
    snprintf(text, sizeof(text), "%d %%", s_weather.humidity);
  lv_label_set_text(ui_uiLabelHumidity1, s_has_weather ? text : "-- %");
}

/** @brief Перерисовывает время, дату и погоду, если сменилась минута. */
void update_ui_elements(bool force) {
  static int last_drawn_min = -1; // Последняя выведенная минута
  static int last_drawn_day = -1; // Последний выведенный день месяца
  static const char *last_lang = nullptr; // Язык, на котором выведен день недели

  // Язык сменили на веб-странице: день недели выводится заново
  if (last_lang != lang_code()) {
    last_lang = lang_code();
    last_drawn_day = -1;
    force = true;
  }
  AppLock lock;

  struct tm now; // Текущее местное время
  if (!get_local_time(&now)) {
    // Время еще ни разу не получено (нет интернета): прочерки вместо пустого экрана
    if (last_drawn_min == -1) {
      lv_label_set_text(ui_uiLabelTime1, "--:--");
      draw_weather_values();
    }
    return;
  }
  if (!force && now.tm_min == last_drawn_min)
    return; // Минута прежняя: перерисовка не нужна

  check_brightness(); // Вместе с минутой мог смениться режим день/ночь

  char text[32]; // Время, затем дата
  strftime(text, sizeof(text), "%H:%M", &now);
  lv_label_set_text(ui_uiLabelTime1, text);

  // Дата и день недели меняются раз в сутки
  if (now.tm_mday != last_drawn_day) {
    strftime(text, sizeof(text), "%d.%m.%Y", &now);
    lv_label_set_text(ui_uiLabelDate1, text);
    place_alert_icon(text); // Ширина даты меняется, значок переставляется вместе с ней
    lv_label_set_text(ui_uiLabelDay1, tr(DAY_KEYS[now.tm_wday]));
    last_drawn_day = now.tm_mday;
    // Перерисовка всего экрана нужна только при смене даты
    lv_obj_invalidate(lv_scr_act());
  }

  draw_weather_values();
  lv_refr_now(nullptr); // Время и погода появляются на экране одновременно
  last_drawn_min = now.tm_min;
}

/** @brief Определяет день или ночь и меняет яркость при смене режима. */
void check_brightness() {
  static int last_applied = -1; // Последняя установленная яркость
  AppLock lock;

  struct tm now; // Текущее местное время
  if (!get_local_time(&now))
    return; // Время неизвестно: яркость не меняется

  int start = settings.night_start_hour; // Час начала ночи
  int end = settings.night_end_hour;     // Час окончания ночи
  bool is_night;                         // Действует ли ночной режим
  if (start > end) // Ночь переходит через полночь, например с 22:00 до 07:00
    is_night = now.tm_hour >= start || now.tm_hour < end;
  else // Ночь внутри одних суток, например с 01:00 до 05:00
    is_night = now.tm_hour >= start && now.tm_hour < end;

  // Подсветка меняется, только если яркость стала другой
  int target = is_night ? settings.night_brightness : settings.day_brightness;
  if (target != last_applied) {
    display_set_brightness(target);
    last_applied = target;
    ESP_LOGI(TAG, "Brightness updated to %d (Mode: %s)", target, is_night ? "NIGHT" : "DAY");
  }
}

/** @brief Меняет значок и его цвет, если изменилось состояние сети. */
void update_wifi_indicator() {
  static lv_obj_t *signal = nullptr; // Значок Wi-Fi
  static lv_obj_t *slash = nullptr;  // Красная черта "нет подключения"
  static int last_state = -1; // Прошлое состояние (-1 - еще не определено)

  // 0 - нет Wi-Fi, 1 - Wi-Fi без интернета, 2 - Wi-Fi и интернет
  int state = !wifi_is_connected() ? 0 : internet_is_available() ? 2 : 1;
  if (state == last_state)
    return; // Состояние прежнее
  last_state = state;

  static const uint32_t colors[] = {0xB4B4B4, 0xFFA500, 0xFFFFFF}; // Светло-серый, желто-оранжевый, белый
  // Названия состояний для Serial, порядок тот же
  static const char *const names[] = {"no WiFi", "WiFi without internet", "WiFi and internet OK"};
  AppLock lock;

  // Квадрат из SquareLine Studio становится прозрачной рамкой для значка: создается один раз
  if (signal == nullptr) {
    lv_obj_set_style_bg_opa(ui_WiFiStatus, LV_OPA_TRANSP, LV_PART_MAIN); // Фон квадрата не виден
    // Размер рамки равен размеру значка: 14x11 пикс.
    lv_obj_set_size(ui_WiFiStatus, wifi_icon_signal.header.w, wifi_icon_signal.header.h);
    // Смещение от центра экрана 320x240, отступ 2 пикс. сверху и справа:
    // x = 320 / 2 - 2 - 14 / 2 = 151, y = -(240 / 2 - 2 - 11 / 2) = -113 (11 / 2 = 5, деление целое)
    lv_obj_set_pos(ui_WiFiStatus, 151, -113);
    // Два слоя внутри рамки: значок и поверх него черта
    signal = lv_img_create(ui_WiFiStatus);
    slash = lv_img_create(ui_WiFiStatus);
    lv_img_set_src(slash, &wifi_icon_slash);
    lv_obj_set_style_img_recolor(slash, lv_color_hex(0xFF2828), LV_PART_MAIN); // Красный
    // Значки хранят только прозрачность, поэтому заданный цвет накладывается полностью
    lv_obj_set_style_img_recolor_opa(slash, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_img_recolor_opa(signal, LV_OPA_COVER, LV_PART_MAIN);
  }

  // Без подключения значок перечеркнут
  lv_img_set_src(signal, state == 0 ? &wifi_icon_cut : &wifi_icon_signal);
  lv_obj_set_style_img_recolor(signal, lv_color_hex(colors[state]), LV_PART_MAIN);
  // Черта видна только без подключения (state 0)
  if (state == 0)
    lv_obj_clear_flag(slash, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(slash, LV_OBJ_FLAG_HIDDEN);
  ESP_LOGI(TAG, "Network status: %s", names[state]);
}

/** @brief Выбирает рисунок и цвет значка тревоги и выводит его при изменении. */
void update_alert_icon() {
  static int last_shown = -1; // Последнее выведенное состояние (-1 - еще не выводилось)

  AppLock lock;                      // Защита настроек и LVGL
  alerts_info_t info = alerts_get(); // Последние сведения о тревоге
  if (!settings.show_alert_icon)
    info.state = ALERTS_OFF; // Значок отключен в веб-интерфейсе
  // Состояние одним числом: сотни - связь, десятки - уровень, единицы - вид угрозы
  int shown = info.state * 100 + info.level * 10 + info.threat;
  if (shown == last_shown)
    return; // Ничего не изменилось: экран не перерисовывается
  last_shown = shown;

  // Выбор рисунка и цвета
  const lv_img_dsc_t *image = nullptr; // Рисунок, nullptr - значок не нужен
  uint32_t color = 0x808080;           // Серый: данных нет
  if (info.state == ALERTS_NO_DATA || info.state == ALERTS_REJECTED) {
    image = &alert_icon_unknown; // Нет данных: знак вопроса
  } else if (info.state == ALERTS_OK && info.level != ALERT_NONE) {
    bool red = info.level == ALERT_RED; // Красный уровень, иначе желтый
    color = red ? 0xFF0000 : 0xFFA500; // Красный или оранжевый
    // Если вид угрозы не указан: желтый уровень - дрон, красный - ракета
    bool missile = info.threat == THREAT_MISSILE || (info.threat == THREAT_UNKNOWN && red);
    image = missile ? &alert_icon_missile : &alert_icon_drone;
  }

  // Вывод значка или его скрытие
  if (image != nullptr) {
    lv_img_set_src(ui_AlertIcon, image);
    lv_obj_set_style_img_recolor(ui_AlertIcon, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_clear_flag(ui_AlertIcon, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_AlertIcon, LV_OBJ_FLAG_HIDDEN);
  }
}

/** @brief Показывает следующую иконку погоды раз в 2 секунды. */
void handle_weather_test() {
  static const int64_t INTERVAL_US = 2 * 1000000LL; // Смена иконки каждые 2 с
  static int64_t last_change = 0;                   // Время прошлой смены, мкс
  static int step = 0;                              // Четный шаг - день, нечетный - ночь

  if (esp_timer_get_time() - last_change < INTERVAL_US)
    return; // Время следующей иконки еще не наступило
  last_change = esp_timer_get_time();

  AppLock lock;
  const WeatherIconMap &icon = weather_icons[step / 2]; // На каждую иконку два шага
  ESP_LOGI(TAG, "[TEST] Weather icon: code %d, mode: %s", icon.code, step % 2 == 0 ? "DAY" : "NIGHT");
  update_weather_icon(icon.code, step % 2 == 0);
  // После последней иконки проверка начинается сначала
  step = (step + 1) % (weather_icons_count * 2);
}
