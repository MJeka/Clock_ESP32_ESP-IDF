/**
 * @file alerts.cpp
 * @brief Фоновый опрос сервиса воздушных тревог alerts.in.ua.
 */
#include "alerts.h"
#include "lang.h"   // Тексты на выбранном языке
#include "app_control.h"       // Пауза на время обновления прошивки
#include "display.h"           // Защита настроек
#include "esp_log.h"           // Вывод в Serial
#include "esp_system.h"        // Свободная память
#include "esp_timer.h"         // Время работы устройства
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Задачи
#include "https_client.h"      // Запросы HTTPS
#include "secrets.h"           // Запасной токен
#include "settings_manager.h"  // Город и токен
#include "wifi_manager.h"      // Состояние Wi-Fi
#include <atomic>              // Обмен результатом между задачами

// Старый secrets.h без токена: его можно ввести в веб-интерфейсе
#ifndef ALERTS_TOKEN
#define ALERTS_TOKEN ""
#endif

static const char *TAG = "ALERTS"; // Метка сообщений в Serial
// Уровни тревоги всех локаций одной строкой, около 2 КБ
static const char *const STATUS_URL = "https://api.alerts.in.ua/v2/iot/active_air_raid_alerts.json";
// Подробный список тревог с видами угроз, десятки килобайт
static const char *const ACTIVE_URL = "https://api.alerts.in.ua/v1/alerts/active.json";
static const int64_t POLL_INTERVAL_US = 30 * 1000000LL;      // Опрос: каждые 30 с
static const int64_t REJECT_INTERVAL_US = 5 * 60 * 1000000LL; // После отказа сервиса: 5 мин, чтобы не попасть под блокировку
static const int64_t STALE_US = 2 * 60 * 1000000LL;          // Данные старше 2 мин считаются неизвестными

// Последние сведения: записывает задача опроса, читают экран и веб-сервер
static std::atomic<alerts_info_t> s_info{alerts_info_t{ALERTS_NO_DATA, ALERT_NONE, THREAT_UNKNOWN}};

/** @brief Возвращает действующий токен. */
std::string alerts_get_token() {
  AppLock lock; // Настройки может менять веб-сервер
  // Токен из веб-интерфейса важнее вшитого в прошивку
  return settings.alerts_token[0] != '\0' ? settings.alerts_token : ALERTS_TOKEN;
}

/**
 * @brief Запрашивает уровень тревоги, а при тревоге - и вид угрозы.
 * @param region Коды города.
 * @param token Токен сервиса.
 * @return Код ответа HTTP (200 - данные получены) или 0.
 */
static int poll(const alert_region_t &region, const std::string &token) {
  alert_level_t level = ALERT_NONE; // Уровень тревоги из ответа
  bool valid = false;               // Удалось ли разобрать ответ
  // Код ответа HTTP
  int status = https_get(STATUS_URL, token.c_str(),
                         [&](HttpsBody &body) { valid = alerts_read_level(body, region, level); });
  // Нераспознанный ответ считается отсутствием данных, а не отсутствием тревоги
  if (status == 200 && !valid) {
    ESP_LOGE(TAG, "Unexpected response");
    return 0;
  }
  if (status != 200)
    return status; // Причину обрабатывает задача опроса

  // Уровень показывается сразу, вид угрозы уточняется следующим запросом
  alerts_info_t info = s_info; // Копия прошлых сведений
  // Уровень изменился: прежний вид угрозы к нему может не относиться
  if (info.state != ALERTS_OK || info.level != level)
    info.threat = THREAT_UNKNOWN;
  info.state = ALERTS_OK;
  info.level = level;
  s_info = info;

  if (level != ALERT_NONE) {
    alert_threat_t threat = THREAT_UNKNOWN; // Вид угрозы из ответа
    bool details = false;                   // Получен ли список угроз
    https_get(ACTIVE_URL, token.c_str(),
              [&](HttpsBody &body) { details = alerts_read_threat(body, region, level, threat); });
    // При ошибке остается прежний вид угрозы: уровень уже показан
    if (details) {
      info.threat = threat;
      s_info = info;
    }
  }
  // Свободная память в журнале помогает заметить ее нехватку
  ESP_LOGI(TAG, "Level: %d, threat: %d, free heap: %u, minimum: %u", (int)info.level, (int)info.threat,
           (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size());
  return status;
}

/**
 * @brief Задача опроса: следит за сменой города и токена, запрашивает данные
 * по расписанию и отмечает устаревшие.
 */
static void alerts_task(void *) {
  alert_region_t region = {};           // Коды текущего города
  char city[sizeof(settings.city)] = ""; // Город, для которого получены коды
  bool has_region = false;              // Есть ли город в базе
  std::string token;                    // Действующий токен
  int64_t next_poll = 0;                // Время следующего запроса, мкс от запуска
  int64_t last_success = 0;             // Время последнего ответа, мкс от запуска

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Пауза между проверками: 500 мс

    // --- Смена настроек ---
    std::string new_token = alerts_get_token(); // Токен из настроек на текущий момент
    bool changed = new_token != token; // Город или токен сменили в веб-интерфейсе
    {
      AppLock lock; // Город может менять веб-сервер
      changed |= strcmp(city, settings.city) != 0;
      strlcpy(city, settings.city, sizeof(city));
    }
    if (changed) {
      token = new_token;
      has_region = alerts_find_region(city, region);
      // Прежние сведения относились к другому городу или токену
      s_info = alerts_info_t{token.empty() ? ALERTS_OFF : has_region ? ALERTS_NO_DATA : ALERTS_NO_REGION, ALERT_NONE,
                             THREAT_UNKNOWN};
      next_poll = 0; // Запрос выполняется сразу
      ESP_LOGI(TAG, "City %s, region codes: %d/%d/%d", city, region.hromada, region.raion, region.oblast);
    }
    if (!has_region || token.empty())
      continue; // Запрашивать нечего

    // --- Запрос по расписанию ---
    // Во время обновления прошивки запросы не выполняются
    if (wifi_is_connected() && !app_is_paused() && esp_timer_get_time() >= next_poll) {
      int status = poll(region, token); // Код ответа HTTP
      // 401 - неверный токен, 403 - доступ закрыт, 429 - слишком много запросов
      bool rejected = status == 401 || status == 403 || status == 429;
      next_poll = esp_timer_get_time() + (rejected ? REJECT_INTERVAL_US : POLL_INTERVAL_US);
      if (status == 200)
        last_success = esp_timer_get_time();
      else if (status == 401 || status == 403)
        s_info = alerts_info_t{ALERTS_REJECTED, ALERT_NONE, THREAT_UNKNOWN};
    }

    // --- Устаревание ---
    // Старые данные нельзя выдавать за отсутствие тревоги
    if (s_info.load().state == ALERTS_OK && esp_timer_get_time() - last_success > STALE_US)
      s_info = alerts_info_t{ALERTS_NO_DATA, ALERT_NONE, THREAT_UNKNOWN};
  }
}

/** @brief Создает задачу опроса. */
void alerts_start() {
  static bool started = false; // Защита от повторного запуска
  if (started)
    return;
  // Стек 8192 байта для HTTPS, приоритет 1, ядро 1: экран работает на ядре 0
  started = xTaskCreatePinnedToCore(alerts_task, "alerts", 8192, nullptr, 1, nullptr, 1) == pdPASS;
}

/** @brief Возвращает копию последних сведений. */
alerts_info_t alerts_get() { return s_info; }

/** @brief Подбирает текст по состоянию связи, уровню и виду угрозы. */
const char *alerts_describe(const alerts_info_t &info) {
  // Сначала причины, по которым сведений нет
  switch (info.state) {
  case ALERTS_OFF:
    return tr(L_al_off);
  case ALERTS_NO_REGION:
    return tr(L_al_no_city);
  case ALERTS_REJECTED:
    return tr(L_al_rejected);
  case ALERTS_NO_DATA:
    return tr(L_al_no_data);
  default:
    break; // ALERTS_OK: данные есть, описываем тревогу
  }
  if (info.level == ALERT_NONE)
    return tr(L_al_none);
  // Строка - уровень (желтый, красный), столбец - вид угрозы (не указан, дроны, ракеты)
  static const lang_key_t TEXTS[2][3] = {{L_al_yellow, L_al_yellow_drones, L_al_yellow_missiles},
                                         {L_al_red, L_al_red_drones, L_al_red_missiles}};
  return tr(TEXTS[info.level == ALERT_RED][info.threat]);
}
