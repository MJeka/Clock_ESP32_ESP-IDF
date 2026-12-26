/**
 * @file main.cpp
 * @brief Запуск часов, режим настройки, рабочий режим и главный цикл.
 */
#include "lang.h"             // Язык веб-страницы и экрана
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
#include "web_auth.h"          // Пароль веб-интерфейса
#include "ui.h"                // Интерфейс SquareLine Studio
#include "wifi_manager.h"      // Wi-Fi
#include <atomic>              // Флаги, общие для нескольких задач
#include <stdlib.h>            // setenv

// Раскомментируйте для активации режима циклической проверки всех иконок
// #define TEST_WEATHER_ICONS

static const char *TAG = "MAIN"; // Метка сообщений в Serial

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
static std::atomic<bool> s_weather_busy{false};      // Задача погоды выполняет запрос
static std::atomic<bool> s_weather_fresh{false};     // Есть новые данные, экран еще не перерисован
static TaskHandle_t s_weather_task = nullptr;        // Фоновая задача запроса погоды
static SemaphoreHandle_t s_weather_done = nullptr;  // Сигнал о выполнении запроса погоды

static std::atomic<bool> s_weather_ok{false};     // Успешен ли последний запрос погоды
static std::atomic<uint32_t> s_last_weather{0};   // Время последнего запроса погоды
static uint32_t s_config_start = 0;       // Время запуска режима настройки
static uint32_t s_last_reconnect = 0;     // Время последней попытки подключения

/** @brief Время работы в миллисекундах (аналог millis() в Arduino). */
static uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

/** @brief Пауза в миллисекундах; остальные задачи продолжают работать. */
static void delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

/** @brief Приостанавливает или возобновляет главный цикл. */
void app_set_paused(bool paused) { s_paused = paused; }

/** @brief Приостановлен ли главный цикл на время обновления прошивки. */
bool app_is_paused() { return s_paused; }

/** @brief Активен ли режим настройки. */
bool app_is_config_mode() { return s_config_mode; }

/** @brief Передает запрос погоды главному циклу и ждет его выполнения. */
void app_request_weather_update() {
  xSemaphoreTake(s_weather_done, 0); // Сброс сигнала от прошлого запроса
  s_weather_requested = true;         // Только после сброса, иначе сигнал можно потерять
  // Во время заставки погода запрашивается и так, в режиме настройки ее получить нельзя
  if (s_running && !s_config_mode && wifi_is_connected()) {
    xSemaphoreTake(s_weather_done, pdMS_TO_TICKS(WEATHER_WAIT));
  }
}

/** @brief Запрашивает погоду и запоминает результат. Выполняется несколько секунд. */
static void refresh_weather() {
  s_weather_ok = fetch_weather(); // От результата зависит время следующего запроса
  s_last_weather = millis();
}

/**
 * @brief Фоновая задача погоды: ждет команду главного цикла и выполняет запрос.
 * Пока сервер погоды отвечает, главный цикл продолжает рисовать экран.
 */
static void weather_task(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY); // Ожидание команды
    refresh_weather();
    s_weather_fresh = true; // Главный цикл перерисует значения
    s_weather_busy = false;
    // Если за время запроса веб-сервер попросил новый (сменился город), он ждет следующего
    if (!s_weather_requested)
      xSemaphoreGive(s_weather_done); // Веб-сервер может отправлять страницу
  }
}

// =============================================================================
// РАБОЧИЙ РЕЖИМ
// =============================================================================

/** @brief Публикует имя Clock-ESP32.local в домашней сети. */
static void start_mdns() {
  if (mdns_init() != ESP_OK)
    return; // Часы останутся доступны по IP-адресу
  mdns_hostname_set(OTA_HOSTNAME);
  mdns_instance_name_set(OTA_HOSTNAME);
  // Веб-интерфейс на порту 80 виден в списке устройств сети
  mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
}

/** @brief Запускает синхронизацию времени и ждет ее не более 15 секунд. */
static void sync_system_time() {
  esp_sntp_config_t config = {}; // Параметры синхронизации
  config.start = true;           // Запуск сразу после настройки
  config.num_of_servers = 2; // Основной и резервный серверы
  config.servers[0] = ntpServer;
  config.servers[1] = ntpServer2;
  esp_err_t err = esp_netif_sntp_init(&config);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "SNTP start failed: %s", esp_err_to_name(err));

  // 30 попыток * 500 мс = 15 с. Дальше SNTP продолжает работу в фоне
  struct tm now; // Полученное время, нужен только сам факт синхронизации
  for (int i = 0; i < 30 && !get_local_time(&now); i++)
    delay_ms(500);
}

/** @brief Запускает рабочий режим после подключения к Wi-Fi. */
static void start_online_mode() {
  std::string ip = wifi_get_ip(); // Адрес часов для заставки
  update_screen_statusf("%s\nIP: %s\n\n\nv. %s", tr(L_scr_connected), ip.c_str(), BUILD_VERSION);
  delay_ms(1000);

  // Сетевые службы
  internet_check_start();
  start_mdns();
  // Сеть и веб-сервер работают: прошивку можно обновить снова. Если сервер не
  // запустился, прошивка не подтверждается и после перезагрузки вернется прежняя
  if (http_server_start())
    ota_confirm_firmware();

  // Время и погода: заставка показывает текущий этап, паузы по 1 с дают его прочитать
  update_screen_statusf("%s\nIP: %s\n\n\nv. %s", tr(L_scr_time_sync), ip.c_str(), BUILD_VERSION);
  sync_system_time();
  delay_ms(1000);

  update_screen_statusf("%s\nIP: %s\n\n\nv. %s", tr(L_scr_weather), ip.c_str(), BUILD_VERSION);
  // Во время заставки запрос выполняется прямо здесь: часов на экране еще нет
  s_weather_requested = false;
  refresh_weather();
  delay_ms(1000);

  alerts_start(); // После погоды: запросы не мешают друг другу
  update_wifi_indicator();
  update_alert_icon();
  update_ui_elements(true); // Экран заполняется до снятия заставки

  update_screen_statusf("%s\nIP: %s\n\n\nv. %s", tr(L_scr_ready), ip.c_str(), BUILD_VERSION);
  delay_ms(2000); // Сообщение остается на экране 2 с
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
  if (http_server_start()) // Без веб-сервера новая прошивка не подтверждается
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

  bool has_clients = wifi_ap_client_count() > 0; // Кто-то открыл настройку
  if (wifi_is_connected()) {
    // Домашняя сеть появилась: выходим, если настройкой никто не занят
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
    // Клиентов нет: очередная попытка раз в 30 с
    ESP_LOGI(TAG, "Config mode: trying saved WiFi %s", settings.ssid);
    wifi_reconnect();
    attempt_active = true;
    s_last_reconnect = millis();
  }
}

/** @brief Обратный отсчет на экране, перезагрузка по таймауту и поиск сети. */
static void handle_config_mode() {
  static uint32_t last_display = 0; // Время последнего вывода отсчета
  uint32_t elapsed = millis() - s_config_start; // Прошло с начала режима настройки, мс

  // Время истекло: сообщение на 2 с и перезагрузка
  if (elapsed >= CONFIG_TIMEOUT) {
    ESP_LOGW(TAG, "Config mode timeout. Restarting...");
    update_screen_statusf("%s\n%s", tr(L_scr_timeout), tr(L_scr_restarting));
    delay_ms(2000);
    esp_restart();
  }

  if (millis() - last_display >= 1000) { // Раз в секунду
    last_display = millis();
    unsigned remaining = (CONFIG_TIMEOUT - elapsed) / 1000; // Осталось секунд
    // Название и пароль точки доступа нужны, чтобы подключиться к часам с телефона
    update_screen_statusf("%s\n%s: %s\n%s: %s\nIP: 192.168.4.1\n\n%s\n%u:%02u", tr(L_scr_setup), tr(L_scr_network),
                          wifi_get_ap_name(), tr(L_scr_password), wifi_get_ap_password(), tr(L_scr_restart_in),
                          remaining / 60, remaining % 60);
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
    // После ошибки погода запрашивается чаще
    uint32_t interval = s_weather_ok ? WEATHER_INTERVAL : WEATHER_RETRY_INTERVAL;
    if (!s_weather_busy && (s_weather_requested || millis() - s_last_weather >= interval)) {
      s_weather_requested = false; // Запрос принят
      s_weather_busy = true;
      xTaskNotifyGive(s_weather_task); // Сам запрос выполняет фоновая задача
    }
  } else if (millis() - s_last_reconnect >= RECONNECT_INTERVAL) {
    // Связи нет: новая попытка раз в 30 с
    ESP_LOGI(TAG, "Attempting to reconnect to WiFi...");
    wifi_reconnect();
    s_last_reconnect = millis();
  }
}

/** @brief Один проход главного цикла. */
static void main_loop() {
  static uint32_t last_update = 0; // Время последней проверки часов

  // Задачи текущего режима
  if (s_config_mode)
    handle_config_mode();
  else
    handle_network_tasks();

  if (s_weather_fresh.exchange(false))
    update_ui_elements(true); // Новые значения погоды на экран

  update_wifi_indicator();
  if (!s_config_mode) // В режиме настройки основной экран закрыт
    update_alert_icon();

  if (millis() - last_update >= 1000) { // Раз в секунду
    last_update = millis();
    if (s_config_mode)
      check_brightness(); // Основной экран закрыт служебным слоем
    else
      update_ui_elements();
  }

#ifdef TEST_WEATHER_ICONS // Проверка иконок погоды включается вверху файла
  handle_weather_test();
#endif

  display_process(); // Отрисовка изменений на экране
}

/** @brief Ожидание подключения при запуске: 30 попыток * 500 мс = 15 с. */
static bool wait_for_wifi() {
  static const char *const dots[] = {"", ".", "..", "..."}; // Анимация ожидания
  for (int i = 0; i < 30 && !wifi_is_connected(); i++) {
    update_screen_statusf("%s\n%s%s\n\n\nv. %s", tr(L_scr_connecting), settings.ssid, dots[i % 4], BUILD_VERSION);
    delay_ms(500);
  }
  return wifi_is_connected();
}

/** @brief Точка входа: подготовка устройства, выбор режима и главный цикл. */
extern "C" void app_main() {
  ESP_LOGI(TAG, "Firmware version: %s", BUILD_VERSION);
  setenv("TZ", TZ_INFO, 1); // Часовой пояс нужен до первого вывода времени
  tzset();
  s_weather_done = xSemaphoreCreateBinary(); // Сигнал для веб-сервера о готовой погоде

  // Задача погоды: стек 8192 байта для HTTPS, приоритет 1, ядро 1 (экран работает на ядре 0)
  xTaskCreatePinnedToCore(weather_task, "weather", 8192, nullptr, 1, &s_weather_task, 1);
  https_init(); // До первого запроса погоды и тревог
  settings_load(); // До дисплея: из настроек берется яркость
  lang_load(); // Язык веб-страницы и экрана
  web_auth_init(); // Пароль страницы, сбрасывается после прошивки по USB
  display_init(settings.day_brightness);
  update_screen_statusf("%s\n\n\nv. %s", tr(L_scr_init), BUILD_VERSION);
  {
    AppLock lock;
    ui_init(); // Основной экран создается под служебным слоем
  }
  wifi_init(); // Подключение начнется позже
  delay_ms(1000);

  // Выбор режима: без настроек Wi-Fi часы открывают точку доступа
  if (settings.ssid[0] == '\0') {
    ESP_LOGI(TAG, "No WiFi settings found. Starting access point");
    update_screen_statusf("%s\n%s\n\n\nv. %s", tr(L_scr_no_settings), tr(L_scr_ap_start), BUILD_VERSION);
    delay_ms(2000);
    start_config_mode();
  } else {
    update_screen_statusf("%s\n\n\nv. %s", tr(L_scr_searching), BUILD_VERSION);
    wifi_start_sta(settings.ssid, settings.password);
    if (wait_for_wifi()) {
      start_online_mode();
    } else {
      update_screen_statusf("%s\n%s\n\nv. %s", tr(L_scr_wifi_error), tr(L_scr_setup_mode), BUILD_VERSION);
      delay_ms(2000);
      start_config_mode();
    }
  }

  s_running = true; // Веб-сервер может передавать запросы главному циклу
  for (;;) {
    if (!s_paused)
      main_loop();
    delay_ms(5); // Пауза 5 мс для остальных задач
  }
}
