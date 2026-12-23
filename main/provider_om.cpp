/**
 * @file provider_om.cpp
 * @brief Провайдер данных для сервиса Open-Meteo (open-meteo.com).
 */
#include "provider_om.h"
#include "esp_crt_bundle.h"  // Корневые сертификаты для HTTPS
#include "esp_http_client.h" // HTTP-клиент
#include "esp_log.h"         // Вывод в Serial
#include <string>            // Текст ответа

static const char *TAG = "WEATHER";
static const int TIMEOUT_MS = 5000;         // Ожидание ответа сервера: 5 с
static const size_t MAX_RESPONSE = 4 * 1024; // Предел ответа: 4 КБ (обычно менее 1 КБ)

/**
 * @brief Загружает ответ сервера.
 * @param url Адрес запроса.
 * @param body Текст ответа.
 * @return true, если получен полный ответ с кодом 200.
 */
static bool http_get(const char *url, std::string &body) {
  esp_http_client_config_t config = {};
  config.url = url;
  config.timeout_ms = TIMEOUT_MS;
  config.crt_bundle_attach = esp_crt_bundle_attach;

  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (client == nullptr) {
    ESP_LOGE(TAG, "HTTP client init failed");
    return false;
  }

  bool ok = false;
  esp_err_t err = esp_http_client_open(client, 0); // 0 - запрос без тела
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Connection failed: %s", esp_err_to_name(err));
  } else if (esp_http_client_fetch_headers(client) < 0) {
    ESP_LOGE(TAG, "No response from server");
  } else if (int status = esp_http_client_get_status_code(client); status != 200) {
    ESP_LOGE(TAG, "HTTP code %d", status);
  } else {
    char chunk[256]; // Часть ответа
    int length;
    while ((length = esp_http_client_read(client, chunk, sizeof(chunk))) > 0 && body.size() < MAX_RESPONSE)
      body.append(chunk, length);
    ok = length == 0 && esp_http_client_is_complete_data_received(client);
    if (!ok)
      ESP_LOGE(TAG, "Response is incomplete, %u bytes received", (unsigned)body.size());
  }
  esp_http_client_cleanup(client);
  return ok;
}

/**
 * @brief Выполняет HTTP-запрос к API Open-Meteo и десериализует ответ.
 * @param lat Широта локации.
 * @param lon Долгота локации.
 * @return Структура weather_data с актуальными данными или флагом невалидности.
 */
weather_data ProviderOM::fetch_current(float lat, float lon) {
  weather_data data = {0.0f, 0, 0, 0, false, false};

  // Формирование строки запроса с параметрами Open-Meteo
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,is_day,weather_code,surface_pressure&timezone=auto",
           lat, lon);

  std::string body; // Ответ в формате JSON
  if (!http_get(url, body))
    return data;

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, body); // Результат разбора JSON
  JsonVariant current = doc["current"];                    // Блок текущей погоды

  // Проверка разбора и наличия обязательных полей (иначе они превратятся в нули)
  if (error) {
    ESP_LOGE(TAG, "JSON parse failed (%s)", error.c_str());
  } else if (!current["temperature_2m"].is<float>() || !current["relative_humidity_2m"].is<float>() ||
             !current["weather_code"].is<int>() || !current["is_day"].is<int>()) {
    ESP_LOGE(TAG, "Required fields are missing");
  } else {
    data.temperature = current["temperature_2m"].as<float>();
    data.humidity = current["relative_humidity_2m"].as<int>();
    data.pressure_mm = (int)(current["surface_pressure"].as<float>() * 0.750062f); // гПа -> мм рт. ст.
    data.wmo_code = current["weather_code"].as<int>();
    data.is_day = current["is_day"].as<int>() != 0;
    data.is_valid = true;
  }
  return data;
}
