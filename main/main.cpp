/**
 * @file main.cpp
 * @brief Запуск часов, режим настройки, рабочий режим и главный цикл.
 */
#include "alerts.h"            // Воздушные тревоги
#include "app_control.h"       // Обращения из веб-сервера
#include "clock_ui.h"          // Основной экран
#include "display.h"           // Дисплей и заставка
#include "dns_server.h"        // DNS режима настройки
#include "esp_log.h"           // Вывод в Serial
#include "esp_netif_sntp.h"    // Синхронизация времени
#include "esp_system.h"        // Перезагрузка и свободная память
#include "esp_timer.h"         // Время работы устройства
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/semphr.h"   // Семафоры
#include "freertos/task.h"     // Задачи и паузы
#include "http_server.h"       // Веб-интерфейс
#include "https_client.h"      // Запросы HTTPS
#include "internet_check.h"    // Проверка интернета
#include "mdns.h"              // Имя Clock-ESP32.local
#include "ota_manager.h"       // Подтверждение новой прошивки
#include "secrets.h"           // Часовой пояс, NTP и сетевое имя
#include "settings_manager.h"  // Настройки
#include "ui.h"                // Интерфейс SquareLine Studio
#include "wifi_manager.h"      // Wi-Fi
#include <atomic>              // Флаги, общие для нескольких задач
#include <stdlib.h>            // setenv

// Раскомментируйте для активации режима циклической проверки всех иконок
// #define TEST_WEATHER_ICONS

static const char *TAG = "MAIN";

// =============================================================================
// ИНТЕРВАЛЫ (миллисекунды)
// =============================================================================
static const uint32_t WEATHER_INTERVAL = 15 * 60 * 1000;      // Погода: 15 мин * 60 с * 1000 мс
static const uint32_t WEATHER_RETRY_INTERVAL = 2 * 60 * 1000; // Погода после ошибки: 2 мин
static const uint32_t CONFIG_TIMEOUT = 15 * 60 * 1000;        // Перезагрузка из режима настройки: 15 мин
static const uint32_t RECONNECT_INTERVAL = 30 * 1000;         // Повторное подключение к Wi-Fi: 30 с
static const uint32_t WEATHER_WAIT = 12 * 1000;               // Ожидание погоды веб-сервером: 12 с

// =============================================================================
// СОСТОЯНИЕ
// =============================================================================
static std::atomic<bool> s_config_mode{false};      // Активен режим настройки
static std::atomic<bool> s_running{false};          // Главный цикл запущен
static std::atomic<bool> s_paused{false};           // Главный цикл приостановлен (OTA)
static std::atomic<bool> s_weather_requested{false}; // Веб-сервер просит обновить погоду
static SemaphoreHandle_t s_weather_done = nullptr;  // Сигнал о выполнении запроса погоды

static bool s_weather_ok = false;         // Успешен ли последний запрос погоды
static uint32_t s_last_weather = 0;       // Время последнего запроса погоды
static uint32_t s_config_start = 0;       // Время запуска режима настройки
static uint32_t s_last_reconnect = 0;     // Время последней попытки подключения

/** @brief Время работы в миллисекундах (аналог millis() в Arduino). */
static uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

/** @brief Пауза в миллисекундах; остальные задачи продолжают работать. */
static void delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

void app_set_paused(bool paused) { s_paused = paused; }

bool app_is_paused() { return s_paused; }

bool app_is_config_mode() { return s_config_mode; }

void app_request_weather_update() {
  s_weather_requested = true;
  // Во время заставки погода запрашивается и так, в режиме настройки ее получить нельзя
  if (s_running && !s_config_mode && wifi_is_connected()) {
    xSemaphoreTake(s_weather_done, 0); // Сброс сигнала от прошлого запроса
    xSemaphoreTake(s_weather_done, pdMS_TO_TICKS(WEATHER_WAIT));
  }
}

/** @brief Запрашивает погоду, обновляет экран и запоминает результат. */
static void refresh_weather() {
  s_weather_requested = false;
  s_weather_ok = fetch_weather();
  s_last_weather = millis();
}

// =============================================================================
// РАБОЧИЙ РЕЖИМ
// =============================================================================

/** @brief Публикует имя Clock-ESP32.local в домашней сети. */
static void start_mdns() {
  if (mdns_init() != ESP_OK)
    return;
  mdns_hostname_set(OTA_HOSTNAME);
  mdns_instance_name_set(OTA_HOSTNAME);
  mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
}

/** @brief Запускает синхронизацию времени и ждет ее не более 15 секунд. */
static void sync_system_time() {
  esp_sntp_config_t config = {};
  config.start = true;
  config.num_of_servers = 2; // Основной и резервный серверы
  config.servers[0] = ntpServer;
  config.servers[1] = ntpServer2;
  esp_err_t err = esp_netif_sntp_init(&config);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "SNTP start failed: %s", esp_err_to_name(err));

  // 30 попыток * 500 мс = 15 с. Дальше SNTP продолжает работу в фоне
  struct tm now;
  for (int i = 0; i < 30 && !get_local_time(&now); i++)
    delay_ms(500);
}

/** @brief Запускает рабочий режим после подключения к Wi-Fi. */
static void start_online_mode() {
  std::string ip = wifi_get_ip();
  update_screen_statusf("Сеть подключена!\nIP: %s\n\n\nv. %s", ip.c_str(), BUILD_VERSION);
  delay_ms(1000);

  internet_check_start();
  start_mdns();
  http_server_start();
  ota_confirm_firmware(); // Сеть и веб-сервер работают: прошивку можно обновить снова

  update_screen_statusf("Синхронизация времени...\nIP: %s\n\n\nv. %s", ip.c_str(), BUILD_VERSION);
  sync_system_time();
  delay_ms(1000);

  update_screen_statusf("Обновление погоды...\nIP: %s\n\n\nv. %s", ip.c_str(), BUILD_VERSION);
  refresh_weather();
  delay_ms(1000);

  alerts_start(); // После погоды: запросы не мешают друг другу
  update_wifi_indicator();
  update_alert_icon();
  update_ui_elements(true); // Экран заполняется до снятия заставки

  update_screen_statusf("Система готова!\nIP: %s\n\n\nv. %s", ip.c_str(), BUILD_VERSION);
  delay_ms(2000);
  if (!s_paused) // Обновление прошивки могло начаться во время заставки
    hide_status_layer();
  ESP_LOGI(TAG, "System ready, free heap: %u bytes", (unsigned)esp_get_free_heap_size());
}

// =============================================================================
// РЕЖИМ НАСТРОЙКИ
// =============================================================================

/** @brief Запускает точку доступа, DNS и веб-сервер. */
static void start_config_mode() {
  s_config_mode = true;
  wifi_start_ap();
  wifi_scan_start(); // К открытию страницы список сетей уже будет готов
  dns_server_start();
  http_server_start();
  ota_confirm_firmware();
  s_config_start = millis();
  s_last_reconnect = s_config_start; // Первая фоновая попытка через RECONNECT_INTERVAL
}

/**
 * @brief Фоновое подключение к сохраненной сети в режиме настройки.
 * Нужно, если роутер загружается дольше часов (например, после отключения света).
 * Пока к точке доступа подключен клиент, попытки не выполняются: они меняют
 * радиоканал и могут прервать настройку.
 */
static void handle_config_reconnect() {
  static bool attempt_active = false; // Есть незавершенная попытка подключения
  if (settings.ssid[0] == '\0')
    return; // Сеть не настроена

  bool has_clients = wifi_ap_client_count() > 0;
  if (wifi_is_connected()) {
    if (!has_clients) {
      ESP_LOGI(TAG, "Saved WiFi is available. Leaving config mode");
      attempt_active = false;
      s_config_mode = false;
      dns_server_stop();
      wifi_stop_ap();
      start_online_mode(); // Рабочий режим запускается без перезагрузки
    }
  } else if (has_clients) {
    if (attempt_active) {
      wifi_disconnect(); // Клиент открыл настройку: прерываем попытку
      attempt_active = false;
    }
  } else if (millis() - s_last_reconnect >= RECONNECT_INTERVAL) {
    ESP_LOGI(TAG, "Config mode: trying saved WiFi %s", settings.ssid);
    wifi_reconnect();
    attempt_active = true;
    s_last_reconnect = millis();
  }
}

/** @brief Обратный отсчет на экране, перезагрузка по таймауту и поиск сети. */
static void handle_config_mode() {
  static uint32_t last_display = 0; // Время последнего вывода отсчета
  uint32_t elapsed = millis() - s_config_start;

  if (elapsed >= CONFIG_TIMEOUT) {
    ESP_LOGW(TAG, "Config mode timeout. Restarting...");
    update_screen_status("Время вышло!\nПерезагрузка...");
    delay_ms(2000);
    esp_restart();
  }

  if (millis() - last_display >= 1000) { // Раз в секунду
    last_display = millis();
    unsigned remaining = (CONFIG_TIMEOUT - elapsed) / 1000; // Осталось секунд
    update_screen_statusf("НАСТРОЙКА\nСеть: %s\nIP: 192.168.4.1\n\nПерезагрузка через\n%u:%02u",
                          wifi_get_ap_name(), remaining / 60, remaining % 60);
  }
  handle_config_reconnect();
}

// =============================================================================
// ГЛАВНЫЙ ЦИКЛ
// =============================================================================

/** @brief Обновляет погоду и восстанавливает подключение в рабочем режиме. */
static void handle_network_tasks() {
  if (wifi_is_connected()) {
    s_last_reconnect = millis(); // После обрыва 30 с отводится быстрым повторам драйвера
    uint32_t interval = s_weather_ok ? WEATHER_INTERVAL : WEATHER_RETRY_INTERVAL;
    if (s_weather_requested || millis() - s_last_weather >= interval) {
      refresh_weather();
      update_ui_elements(true);
      xSemaphoreGive(s_weather_done); // Веб-сервер может отправлять страницу
    }
  } else if (millis() - s_last_reconnect >= RECONNECT_INTERVAL) {
    ESP_LOGI(TAG, "Attempting to reconnect to WiFi...");
    wifi_reconnect();
    s_last_reconnect = millis();
  }
}

/** @brief Один проход главного цикла. */
static void main_loop() {
  static uint32_t last_update = 0; // Время последней проверки часов

  if (s_config_mode)
    handle_config_mode();
  else
    handle_network_tasks();

  update_wifi_indicator();
  if (!s_config_mode)
    update_alert_icon();

  if (millis() - last_update >= 1000) { // Раз в секунду
    last_update = millis();
    if (s_config_mode)
      check_brightness(); // Основной экран закрыт служебным слоем
    else
      update_ui_elements();
  }

#ifdef TEST_WEATHER_ICONS
  handle_weather_test();
#endif

  display_process();
}

/** @brief Ожидание подключения при запуске: 30 попыток * 500 мс = 15 с. */
static bool wait_for_wifi() {
  static const char *const dots[] = {"", ".", "..", "..."}; // Анимация ожидания
  for (int i = 0; i < 30 && !wifi_is_connected(); i++) {
    update_screen_statusf("Подключение к\n%s%s\n\n\nv. %s", settings.ssid, dots[i % 4], BUILD_VERSION);
    delay_ms(500);
  }
  return wifi_is_connected();
}

extern "C" void app_main() {
  ESP_LOGI(TAG, "Firmware version: %s", BUILD_VERSION);
  setenv("TZ", TZ_INFO, 1); // Часовой пояс нужен до первого вывода времени
  tzset();
  s_weather_done = xSemaphoreCreateBinary();

  https_init();
  settings_load();
  display_init(settings.day_brightness);
  update_screen_statusf("Инициализация...\n\n\nv. %s", BUILD_VERSION);
  {
    AppLock lock;
    ui_init(); // Основной экран создается под служебным слоем
  }
  wifi_init();
  delay_ms(1000);

  if (settings.ssid[0] == '\0') {
    ESP_LOGI(TAG, "No WiFi settings found. Starting access point");
    update_screen_statusf("Настройки не найдены\nЗапуск точки доступа...\n\n\nv. %s", BUILD_VERSION);
    delay_ms(2000);
    start_config_mode();
  } else {
    update_screen_statusf("Поиск сети...\n\n\nv. %s", BUILD_VERSION);
    wifi_start_sta(settings.ssid, settings.password);
    if (wait_for_wifi()) {
      start_online_mode();
    } else {
      update_screen_statusf("Ошибка WiFi!\nРежим настройки...\n\nv. %s", BUILD_VERSION);
      delay_ms(2000);
      start_config_mode();
    }
  }

  s_running = true;
  for (;;) {
    if (!s_paused)
      main_loop();
    delay_ms(5); // Пауза 5 мс для остальных задач
  }
}
