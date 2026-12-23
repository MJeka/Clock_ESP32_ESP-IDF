/**
 * @file alerts.cpp
 * @brief Фоновый опрос сервиса воздушных тревог alerts.in.ua.
 */
#include "alerts.h"
#include "app_control.h"       // Пауза на время обновления прошивки
#include "display.h"           // Защита настроек
#include "esp_log.h"           // Вывод в Serial
#include "esp_system.h"        // Свободная память
#include "esp_timer.h"         // Время работы устройства
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Задачи
#include "https_client.h"      // Запросы HTTPS
#include "secrets.h"           // Токен
#include "settings_manager.h"  // Город
#include "wifi_manager.h"      // Состояние Wi-Fi
#include <atomic>              // Обмен результатом между задачами

// Токен не задан в secrets.h: функция отключена
#ifndef ALERTS_TOKEN
#define ALERTS_TOKEN ""
#endif

static const char *TAG = "ALERTS";
static const char *const STATUS_URL = "https://api.alerts.in.ua/v2/iot/active_air_raid_alerts.json";
static const char *const ACTIVE_URL = "https://api.alerts.in.ua/v1/alerts/active.json";
static const int64_t POLL_INTERVAL_US = 30 * 1000000LL;      // Опрос: каждые 30 с
static const int64_t REJECT_INTERVAL_US = 5 * 60 * 1000000LL; // После отказа сервиса: 5 мин, чтобы не попасть под блокировку
static const int64_t STALE_US = 2 * 60 * 1000000LL;          // Данные старше 2 мин считаются неизвестными

static std::atomic<alerts_info_t> s_info{alerts_info_t{ALERTS_NO_DATA, ALERT_NONE, THREAT_UNKNOWN}};

/**
 * @brief Запрашивает уровень тревоги, а при тревоге - и вид угрозы.
 * @return Код ответа HTTP (200 - данные получены) или 0.
 */
static int poll(const alert_region_t &region) {
  alert_level_t level = ALERT_NONE;
  bool valid = false; // Удалось ли разобрать ответ
  int status = https_get(STATUS_URL, ALERTS_TOKEN,
                         [&](HttpsBody &body) { valid = alerts_read_level(body, region, level); });
  if (status == 200 && !valid) {
    ESP_LOGE(TAG, "Unexpected response");
    return 0;
  }
  if (status != 200)
    return status;

  // Уровень показывается сразу, вид угрозы уточняется следующим запросом
  alerts_info_t info = s_info;
  if (info.state != ALERTS_OK || info.level != level)
    info.threat = THREAT_UNKNOWN;
  info.state = ALERTS_OK;
  info.level = level;
  s_info = info;

  if (level != ALERT_NONE) {
    alert_threat_t threat = THREAT_UNKNOWN;
    bool details = false; // Получен ли список угроз
    https_get(ACTIVE_URL, ALERTS_TOKEN,
              [&](HttpsBody &body) { details = alerts_read_threat(body, region, level, threat); });
    if (details) {
      info.threat = threat;
      s_info = info;
    }
  }
  ESP_LOGI(TAG, "Level: %d, threat: %d, free heap: %u, minimum: %u", (int)info.level, (int)info.threat,
           (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size());
  return status;
}

/** @brief Задача опроса. */
static void alerts_task(void *) {
  alert_region_t region = {};           // Коды текущего города
  char city[sizeof(settings.city)] = ""; // Город, для которого получены коды
  bool has_region = false;              // Есть ли город в базе
  int64_t next_poll = 0;                // Время следующего запроса
  int64_t last_success = 0;             // Время последнего ответа

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Пауза между проверками: 500 мс

    bool changed; // Город сменили в веб-интерфейсе
    {
      AppLock lock;
      changed = strcmp(city, settings.city) != 0;
      if (changed)
        strlcpy(city, settings.city, sizeof(city));
    }
    if (changed) {
      has_region = alerts_find_region(city, region);
      s_info = alerts_info_t{has_region ? ALERTS_NO_DATA : ALERTS_NO_REGION, ALERT_NONE, THREAT_UNKNOWN};
      next_poll = 0;
      ESP_LOGI(TAG, "City %s, region codes: %d/%d/%d", city, region.hromada, region.raion, region.oblast);
    }
    if (!has_region)
      continue;

    if (wifi_is_connected() && !app_is_paused() && esp_timer_get_time() >= next_poll) {
      int status = poll(region);
      bool rejected = status == 401 || status == 403 || status == 429;
      next_poll = esp_timer_get_time() + (rejected ? REJECT_INTERVAL_US : POLL_INTERVAL_US);
      if (status == 200)
        last_success = esp_timer_get_time();
      else if (status == 401 || status == 403)
        s_info = alerts_info_t{ALERTS_REJECTED, ALERT_NONE, THREAT_UNKNOWN};
    }

    // Старые данные нельзя выдавать за отсутствие тревоги
    if (s_info.load().state == ALERTS_OK && esp_timer_get_time() - last_success > STALE_US)
      s_info = alerts_info_t{ALERTS_NO_DATA, ALERT_NONE, THREAT_UNKNOWN};
  }
}

void alerts_start() {
  static bool started = false; // Защита от повторного запуска
  if (started)
    return;
  if (ALERTS_TOKEN[0] == '\0') {
    s_info = alerts_info_t{ALERTS_OFF, ALERT_NONE, THREAT_UNKNOWN};
    ESP_LOGW(TAG, "ALERTS_TOKEN is not set, alerts are disabled");
    return;
  }
  // Стек 8192 байта для HTTPS, приоритет 1, ядро 1: экран работает на ядре 0
  started = xTaskCreatePinnedToCore(alerts_task, "alerts", 8192, nullptr, 1, nullptr, 1) == pdPASS;
}

alerts_info_t alerts_get() { return s_info; }

const char *alerts_describe(const alerts_info_t &info) {
  switch (info.state) {
  case ALERTS_OFF:
    return "отключена (нет токена)";
  case ALERTS_NO_REGION:
    return "города нет в базе";
  case ALERTS_REJECTED:
    return "сервис не принял токен";
  case ALERTS_NO_DATA:
    return "нет данных";
  default:
    break;
  }
  if (info.level == ALERT_NONE)
    return "нет";
  static const char *const TEXTS[2][3] = {
      {"желтый уровень", "желтый уровень, дроны", "желтый уровень, ракеты или авиация"},
      {"красный уровень", "красный уровень, дроны", "красный уровень, ракеты или авиация"}};
  return TEXTS[info.level == ALERT_RED][info.threat];
}
