/**
 * @file settings_manager.cpp
 * @brief Хранение настроек в энергонезависимой памяти (NVS).
 */
#include "settings_manager.h"
#include "esp_log.h"   // Вывод в Serial
#include "nvs.h"       // Чтение и запись NVS
#include "nvs_flash.h" // Инициализация раздела NVS
#include "secrets.h"   // Город по умолчанию
#include <string.h>    // strlcpy

static const char *TAG = "SETTINGS"; // Метка сообщений в Serial
static const char *NVS_NAMESPACE = "wifi-config"; // То же пространство имен, что в Arduino-версии

/** Значения по умолчанию: Киев, яркость 255 / 20, ночь с 22 до 7 часов, значок тревоги включен */
device_settings_t settings = {"", "", "", 50.4501f, 30.5234f, 255, 20, 22, 7, 1, ""};

/** @brief Читает строку. Если ключа нет, значение value не меняется. */
static void read_string(nvs_handle_t nvs, const char *key, char *value, size_t capacity) {
  char buffer[sizeof(settings.alerts_token)]; // Самая длинная строка настроек вместе с нулем
  size_t length = sizeof(buffer);             // Размер буфера, после чтения - длина строки
  if (nvs_get_str(nvs, key, buffer, &length) == ESP_OK)
    strlcpy(value, buffer, capacity);
}

/** @brief Читает float. Preferences хранит его как блок из 4 байт. */
static void read_float(nvs_handle_t nvs, const char *key, float *value) {
  float stored;                   // Прочитанное значение
  size_t length = sizeof(stored); // Ожидаемый размер блока, 4 байта
  if (nvs_get_blob(nvs, key, &stored, &length) == ESP_OK && length == sizeof(stored))
    *value = stored;
}

/** @brief Готовит NVS и читает из него настройки. */
void settings_load() {
  esp_err_t err = nvs_flash_init(); // Результат подготовки раздела
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    // Раздел поврежден или другого формата: очищаем и создаем заново
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  // Город из secrets.h действует, пока не выбран другой
  strlcpy(settings.city, city_legacy, sizeof(settings.city));

  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
    ESP_LOGI(TAG, "No saved settings, using defaults");
    return;
  }
  // Сеть и местоположение
  read_string(nvs, "ssid", settings.ssid, sizeof(settings.ssid));
  read_string(nvs, "pass", settings.password, sizeof(settings.password));
  read_string(nvs, "city", settings.city, sizeof(settings.city));
  read_float(nvs, "lat", &settings.lat);
  read_float(nvs, "lon", &settings.lon);
  // Если ключа нет, nvs_get_i32 оставляет значение по умолчанию
  nvs_get_i32(nvs, "day_br", &settings.day_brightness);
  nvs_get_i32(nvs, "night_br", &settings.night_brightness);
  nvs_get_i32(nvs, "n_start", &settings.night_start_hour);
  nvs_get_i32(nvs, "n_end", &settings.night_end_hour);
  // Воздушная тревога: показ значка и токен
  nvs_get_i32(nvs, "al_show", &settings.show_alert_icon);
  read_string(nvs, "al_token", settings.alerts_token, sizeof(settings.alerts_token));
  nvs_close(nvs);
  ESP_LOGI(TAG, "Settings loaded, WiFi configured: %s", settings.ssid[0] ? "yes" : "no");
}

/** @brief Фиксирует изменения и закрывает NVS. @return true, если все записи успешны. */
static bool commit_and_close(nvs_handle_t nvs, esp_err_t err) {
  // При ошибке записи фиксировать нечего
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "NVS write failed: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

/** @brief Записывает имя и пароль Wi-Fi. */
bool settings_save_wifi(const char *ssid, const char *password) {
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return false;
  esp_err_t err = nvs_set_str(nvs, "ssid", ssid); // Результат записи
  if (err == ESP_OK)
    err = nvs_set_str(nvs, "pass", password);
  return commit_and_close(nvs, err);
}

/** @brief Записывает все настройки, кроме Wi-Fi. */
bool settings_save_device() {
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return false;

  esp_err_t err = ESP_OK; // Первая возникшая ошибка
  // Запоминает первую ошибку, следующие ее не заменяют
  auto keep_error = [&err](esp_err_t result) {
    if (err == ESP_OK)
      err = result;
  };
  keep_error(nvs_set_i32(nvs, "day_br", settings.day_brightness));
  keep_error(nvs_set_i32(nvs, "night_br", settings.night_brightness));
  keep_error(nvs_set_i32(nvs, "n_start", settings.night_start_hour));
  keep_error(nvs_set_i32(nvs, "n_end", settings.night_end_hour));
  keep_error(nvs_set_str(nvs, "city", settings.city));
  keep_error(nvs_set_i32(nvs, "al_show", settings.show_alert_icon));
  keep_error(nvs_set_str(nvs, "al_token", settings.alerts_token));
  keep_error(nvs_set_blob(nvs, "lat", &settings.lat, sizeof(settings.lat)));
  keep_error(nvs_set_blob(nvs, "lon", &settings.lon, sizeof(settings.lon)));
  return commit_and_close(nvs, err);
}

/** @brief Удаляет ключи Wi-Fi, остальные настройки остаются. */
void settings_clear_wifi() {
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return;
  // Отсутствие ключа ошибкой не считается
  nvs_erase_key(nvs, "ssid");
  nvs_erase_key(nvs, "pass");
  commit_and_close(nvs, ESP_OK);
}

/** @brief Удаляет все ключи, включая токен alerts.in.ua. */
void settings_clear_all() {
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return;
  commit_and_close(nvs, nvs_erase_all(nvs));
}
