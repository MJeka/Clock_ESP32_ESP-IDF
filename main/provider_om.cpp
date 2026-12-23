/**
 * @file provider_om.cpp
 * @brief Провайдер данных для сервиса Open-Meteo (open-meteo.com).
 */
#include "provider_om.h"
#include "esp_log.h"      // Вывод в Serial
#include "https_client.h" // Запросы HTTPS
#include <string>         // Текст ответа

static const char *TAG = "WEATHER";          // Метка сообщений в Serial
static const size_t MAX_RESPONSE = 4 * 1024; // Предел ответа: 4 КБ (обычно менее 1 КБ)

/**
 * @brief Загружает ответ сервера.
 * @param url Адрес запроса.
 * @param body Текст ответа.
 * @return true, если получен полный ответ с кодом 200.
 */
static bool http_get(const char *url, std::string &body) {
  bool complete = false; // Получен ли ответ целиком
  // Код ответа HTTP. Токен этому сервису не нужен
  int status = https_get(url, nullptr, [&](HttpsBody &response) {
    int value; // Текущий байт или -1 в конце ответа
    while (body.size() < MAX_RESPONSE && (value = response.read()) >= 0)
      body += (char)value;
    complete = response.is_complete(); // false при обрыве связи или превышении предела
    if (!complete)
      ESP_LOGE(TAG, "Response is incomplete, %u bytes received", (unsigned)body.size());
  });
  return status == 200 && complete;
}

/**
 * @brief Выполняет HTTP-запрос к API Open-Meteo и десериализует ответ.
 * @param lat Широта локации.
 * @param lon Долгота локации.
 * @return Структура weather_data с актуальными данными или флагом невалидности.
 */
weather_data ProviderOM::fetch_current(float lat, float lon) {
  weather_data data = {0.0f, 0, 0, 0, false, false}; // Результат, пока недостоверный

  // Формирование строки запроса с параметрами Open-Meteo
  char url[256]; // Готовый адрес занимает около 200 символов
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,is_day,weather_code,surface_pressure&timezone=auto",
           lat, lon);

  std::string body; // Ответ в формате JSON
  if (!http_get(url, body))
    return data; // is_valid остается false

  JsonDocument doc;                                        // Разобранный ответ
  DeserializationError error = deserializeJson(doc, body); // Результат разбора JSON
  JsonVariant current = doc["current"];                    // Блок текущей погоды

  // Проверка разбора и наличия обязательных полей (иначе они превратятся в нули)
  if (error) {
    ESP_LOGE(TAG, "JSON parse failed (%s)", error.c_str());
  } else if (!current["temperature_2m"].is<float>() || !current["relative_humidity_2m"].is<float>() ||
             !current["weather_code"].is<int>() || !current["is_day"].is<int>()) {
    ESP_LOGE(TAG, "Required fields are missing");
  } else {
    // Все поля на месте: заполняем результат
    data.temperature = current["temperature_2m"].as<float>();
    data.humidity = current["relative_humidity_2m"].as<int>();
    data.pressure_mm = (int)(current["surface_pressure"].as<float>() * 0.750062f); // гПа -> мм рт. ст.
    data.wmo_code = current["weather_code"].as<int>();
    data.is_day = current["is_day"].as<int>() != 0;
    data.is_valid = true;
  }
  return data;
}
