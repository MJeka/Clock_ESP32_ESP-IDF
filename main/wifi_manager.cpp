/**
 * @file wifi_manager.cpp
 * @brief Подключение к Wi-Fi, точка доступа для настройки и поиск сетей.
 */
#include "wifi_manager.h"
#include "esp_event.h"         // Цикл событий ESP-IDF
#include "esp_log.h"           // Вывод в Serial
#include "esp_mac.h"           // MAC-адрес чипа
#include "esp_netif.h"         // Сетевые интерфейсы
#include "esp_wifi.h"          // Драйвер Wi-Fi
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/semphr.h"   // Мьютексы
#include "secrets.h"           // Сетевое имя устройства
#include "web_utils.h"         // Экранирование имен сетей для JSON
#include <algorithm>           // std::find_if, std::sort
#include <atomic>              // Обмен флагами между задачами
#include <string.h>            // strlcpy
#include <vector>              // Список найденных сетей

static const char *TAG = "WIFI"; // Метка сообщений в Serial

/** Быстрые повторы после обрыва. Дальше подключением управляет таймер главного цикла (30 с) */
static const int FAST_RETRIES = 5;
static const int BOOT_RETRIES = 10; // Повторы при запуске, пока на экране идет ожидание сети

static std::atomic<bool> s_connected{false};      // Получен IP-адрес
static std::atomic<bool> s_connecting{false};     // Попытка подключения выполняется
static std::atomic<bool> s_connect_on_start{false}; // Подключиться сразу после запуска драйвера
static std::atomic<int> s_fast_retries{0};        // Оставшиеся быстрые повторы
static std::atomic<uint32_t> s_ip{0};             // IP-адрес в сетевом порядке байт
static std::atomic<int> s_scan_state{WIFI_SCAN_IDLE}; // Состояние поиска или число найденных сетей
static std::vector<wifi_ap_record_t> s_networks;  // Результат последнего поиска
static SemaphoreHandle_t s_networks_mutex = nullptr; // Защита s_networks
static char s_ap_name[24] = "";                   // ESP-CLOCK-XXXX
// Начало пароля точки доступа. Весь пароль: это слово и те же XXXX, что в имени сети.
// Защита простая (от случайных людей): пароль описан в README. WPA2 требует не меньше 8 символов
static const char AP_PASSWORD_PREFIX[] = "clock";
static char s_ap_password[16] = "";               // clockXXXX, 9 символов

/** @brief Начинает одну попытку подключения, если она еще не выполняется. */
static void start_connect() {
  if (s_connecting.exchange(true))
    return; // Попытка уже идет
  esp_err_t err = esp_wifi_connect(); // Результат придет событием
  if (err != ESP_OK) {
    s_connecting = false;
    ESP_LOGW(TAG, "Connect failed to start: %s", esp_err_to_name(err));
  }
}

/** @brief Сохраняет результат завершенного поиска сетей. */
static void store_scan_result() {
  uint16_t count = 0; // Число найденных сетей
  esp_wifi_scan_get_ap_num(&count);
  if (count > 30)
    count = 30; // Ограничение размера страницы: 30 самых сильных сетей

  // Копирование списка из драйвера, при ошибке список пустой
  std::vector<wifi_ap_record_t> found(count);
  if (count > 0 && esp_wifi_scan_get_ap_records(&count, found.data()) != ESP_OK)
    count = 0;
  found.resize(count);
  esp_wifi_clear_ap_list(); // Освобождаем память драйвера

  // Замена прежнего списка: в это время его может читать веб-сервер
  xSemaphoreTake(s_networks_mutex, portMAX_DELAY);
  s_networks.swap(found);
  xSemaphoreGive(s_networks_mutex);
  s_scan_state = count;
  ESP_LOGI(TAG, "Scan done, networks: %d", (int)count);
}

/** @brief Обработчик событий Wi-Fi и получения IP-адреса. */
static void on_network_event(void *, esp_event_base_t base, int32_t id, void *data) {
  // Роутер выдал адрес: подключение завершено
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    s_ip = ((ip_event_got_ip_t *)data)->ip_info.ip.addr;
    s_connecting = false;
    s_fast_retries = FAST_RETRIES;
    s_connected = true;
    ESP_LOGI(TAG, "Connected, IP: %s", wifi_get_ip().c_str());
    return;
  }
  // Адрес потерян: сеть считается недоступной
  if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
    s_connected = false;
    return;
  }
  if (base != WIFI_EVENT)
    return; // Остальные события не нужны

  switch (id) {
  case WIFI_EVENT_STA_START:
    // В режиме точки доступа клиент тоже включен (для поиска сетей), но сам не подключается
    if (s_connect_on_start.exchange(false))
      start_connect();
    break;
  case WIFI_EVENT_STA_DISCONNECTED: {
    int reason = ((wifi_event_sta_disconnected_t *)data)->reason; // Код причины из esp_wifi_types
    s_connected = false;
    s_connecting = false;
    ESP_LOGW(TAG, "Disconnected, reason %d", reason);
    // ASSOC_LEAVE - отключение по нашей команде, повтор не нужен
    if (reason != WIFI_REASON_ASSOC_LEAVE && s_fast_retries > 0) {
      s_fast_retries--;
      start_connect();
    }
    break;
  }
  case WIFI_EVENT_SCAN_DONE:
    // Подключение к сети тоже завершает внутренний поиск: учитываем только свой
    if (s_scan_state == WIFI_SCAN_RUNNING)
      store_scan_result();
    break;
  case WIFI_EVENT_AP_STACONNECTED:
    ESP_LOGI(TAG, "Client joined the access point");
    break;
  }
}

/** @brief Готовит сетевой стек, драйвер Wi-Fi и обработчики событий. */
void wifi_init() {
  s_networks_mutex = xSemaphoreCreateMutex();
  ESP_ERROR_CHECK(s_networks_mutex != nullptr ? ESP_OK : ESP_ERR_NO_MEM);

  // Имя точки доступа из последних байтов MAC: это старшие 16 бит MAC, (uint16_t)(MAC >> 32)
  uint8_t mac[6]; // MAC-адрес, 6 байт
  ESP_ERROR_CHECK(esp_efuse_mac_get_default(mac));
  snprintf(s_ap_name, sizeof(s_ap_name), "ESP-CLOCK-%02X%02X", mac[5], mac[4]);
  // Пароль заканчивается так же, как имя: его легко прочитать с экрана или вывести из имени сети
  snprintf(s_ap_password, sizeof(s_ap_password), "%s%02X%02X", AP_PASSWORD_PREFIX, mac[5], mac[4]);

  // Сетевой стек и интерфейсы клиента и точки доступа
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_t *sta = esp_netif_create_default_wifi_sta(); // Интерфейс клиента
  esp_netif_create_default_wifi_ap(); // Адрес по умолчанию: 192.168.4.1
  esp_netif_set_hostname(sta, OTA_HOSTNAME);

  wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT(); // Параметры драйвера по умолчанию
  ESP_ERROR_CHECK(esp_wifi_init(&config));
  // Настройки сети хранит settings_manager, драйверу запись во Flash не нужна
  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  // Один обработчик для событий Wi-Fi и IP
  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network_event, nullptr));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_network_event, nullptr));
}

/** @brief Записывает сеть в драйвер и запускает режим клиента. */
void wifi_start_sta(const char *ssid, const char *password) {
  wifi_config_t config = {}; // Параметры подключения
  // Поля драйвера не требуют завершающего нуля: имя может занимать все 32 байта
  memcpy(config.sta.ssid, ssid, strnlen(ssid, sizeof(config.sta.ssid)));
  memcpy(config.sta.password, password, strnlen(password, sizeof(config.sta.password)));
  // Минимальная защита сети: WPA2, для сети без пароля - открытая
  config.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH; // Поддержка обоих вариантов WPA3
  config.sta.pmf_cfg.capable = true;          // Защита служебных кадров, если ее требует роутер

  // Подключение начнется по событию запуска драйвера
  s_fast_retries = BOOT_RETRIES;
  s_connect_on_start = true;
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
  ESP_ERROR_CHECK(esp_wifi_start());
}

/** @brief Начинает новую попытку подключения к заданной сети. */
void wifi_reconnect() {
  // Сначала сбрасываем прежнюю попытку: она могла зависнуть
  esp_wifi_disconnect();
  s_connecting = false;
  start_connect();
}

/** @brief Отключается от сети без автоматических повторов. */
void wifi_disconnect() {
  s_fast_retries = 0; // Отключение намеренное: повторы не нужны
  esp_wifi_disconnect();
}

/** @brief Есть ли подключение с полученным IP-адресом. */
bool wifi_is_connected() { return s_connected; }

/** @brief Возвращает IP-адрес текстом. */
std::string wifi_get_ip() {
  esp_ip4_addr_t address = {s_ip.load()}; // Адрес в формате драйвера
  char text[16]; // Самый длинный адрес: 255.255.255.255 и завершающий ноль
  return esp_ip4addr_ntoa(&address, text, sizeof(text));
}

/** @brief Запускает открытую точку доступа для настройки. */
void wifi_start_ap() {
  wifi_config_t config = {}; // Параметры точки доступа
  strlcpy((char *)config.ap.ssid, s_ap_name, sizeof(config.ap.ssid));
  config.ap.ssid_len = strlen(s_ap_name);
  config.ap.max_connection = 4; // Одновременно до 4 клиентов
  strlcpy((char *)config.ap.password, s_ap_password, sizeof(config.ap.password));
  config.ap.authmode = WIFI_AUTH_WPA2_PSK; // Вход в сеть настройки по паролю

  // Сброс прежнего состояния: подключение и поиск начнутся заново
  s_fast_retries = 0;
  s_connect_on_start = false;
  esp_wifi_stop(); // Если драйвер не запущен, ошибка не важна
  s_connecting = false;
  s_scan_state = WIFI_SCAN_IDLE;

  // Режим AP+STA: клиент нужен для поиска сетей и фоновых попыток подключения
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
  ESP_ERROR_CHECK(esp_wifi_start());
  ESP_LOGI(TAG, "Access point started: %s", s_ap_name);
}

/** @brief Выключает точку доступа, клиент продолжает работать. */
void wifi_stop_ap() {
  esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Access point stop failed: %s", esp_err_to_name(err));
}

/** @brief Возвращает имя точки доступа. */
const char *wifi_get_ap_name() { return s_ap_name; }

/** @brief Возвращает пароль точки доступа. */
const char *wifi_get_ap_password() { return s_ap_password; }

/** @brief Считает клиентов точки доступа. */
int wifi_ap_client_count() {
  wifi_sta_list_t clients = {}; // Список подключенных устройств
  return esp_wifi_ap_get_sta_list(&clients) == ESP_OK ? clients.num : 0;
}

/** @brief Запускает поиск сетей в фоне. */
void wifi_scan_start() {
  if (s_scan_state.exchange(WIFI_SCAN_RUNNING) == WIFI_SCAN_RUNNING)
    return; // Поиск уже выполняется
  esp_err_t err = esp_wifi_scan_start(nullptr, false); // false: не ждать завершения
  if (err != ESP_OK) {
    // Во время подключения драйвер поиск не выполняет: вызывающий код повторит позже
    s_scan_state = WIFI_SCAN_IDLE;
    ESP_LOGW(TAG, "Scan failed to start: %s", esp_err_to_name(err));
  }
}

/** @brief Собирает список сетей для веб-страницы в JSON. */
std::string wifi_get_networks_json() {
  int state = s_scan_state; // Копия: состояние может измениться во время работы
  if (state == WIFI_SCAN_IDLE) {
    wifi_scan_start(); // Поиска еще не было или он не запустился: начинаем
    state = s_scan_state;
  }

  std::string json = "{\"status\":" + std::to_string(state) + ",\"list\":["; // Начало ответа
  if (state > 0) {
    std::vector<wifi_ap_record_t> unique; // По одной записи на каждое имя сети
    xSemaphoreTake(s_networks_mutex, portMAX_DELAY);
    for (const wifi_ap_record_t &network : s_networks) {
      const char *name = (const char *)network.ssid; // Имя сети
      if (name[0] == '\0')
        continue; // Скрытая сеть без имени: выбирать нечего
      // Ищем уже добавленную сеть с таким же именем
      auto same = std::find_if(unique.begin(), unique.end(), [name](const wifi_ap_record_t &other) {
        return strcmp((const char *)other.ssid, name) == 0;
      });
      if (same == unique.end())
        unique.push_back(network); // Новое имя
      else if (network.rssi > same->rssi)
        *same = network; // Та же сеть с более сильным сигналом
    }
    xSemaphoreGive(s_networks_mutex);

    // Сильные сети первыми
    std::sort(unique.begin(), unique.end(),
              [](const wifi_ap_record_t &a, const wifi_ap_record_t &b) { return a.rssi > b.rssi; });

    const char *separator = ""; // Перед первым элементом запятая не нужна
    for (const wifi_ap_record_t &network : unique) {
      // Имя сети задает посторонний роутер, поэтому оно экранируется
      json += separator;
      json += "{\"s\":\"" + json_escape((const char *)network.ssid) + "\",\"r\":" + std::to_string(network.rssi) +
              ",\"l\":" + (network.authmode == WIFI_AUTH_OPEN ? "0" : "1") + "}";
      separator = ",";
    }
  }
  return json + "]}";
}

/** @brief Возвращает уровень сигнала подключенной сети. */
int wifi_get_rssi() {
  wifi_ap_record_t info; // Сведения о точке доступа, к которой подключены часы
  return s_connected && esp_wifi_sta_get_ap_info(&info) == ESP_OK ? info.rssi : 0;
}
