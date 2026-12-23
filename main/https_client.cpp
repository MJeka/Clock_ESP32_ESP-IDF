/**
 * @file https_client.cpp
 * @brief Загрузка данных по HTTPS.
 */
#include "https_client.h"
#include "esp_crt_bundle.h"    // Корневые сертификаты для HTTPS
#include "esp_http_client.h"   // HTTP-клиент
#include "esp_log.h"           // Вывод в Serial
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/semphr.h"   // Мьютекс
#include <string>              // Заголовок с токеном

static const char *TAG = "HTTPS";
static const int TIMEOUT_MS = 5000;           // Ожидание ответа сервера: 5 с
static SemaphoreHandle_t s_mutex = nullptr;   // Одновременно выполняется один запрос

bool HttpsBody::fill() {
  int length = esp_http_client_read((esp_http_client_handle_t)client, buffer, sizeof(buffer));
  position = 0;
  available = length > 0 ? (size_t)length : 0;
  return available > 0;
}

int HttpsBody::read() {
  if (position >= available && !fill())
    return -1;
  return (unsigned char)buffer[position++];
}

size_t HttpsBody::readBytes(char *data, size_t length) {
  size_t count = 0;
  int value;
  while (count < length && (value = read()) >= 0)
    data[count++] = (char)value;
  return count;
}

bool HttpsBody::is_complete() const {
  return esp_http_client_is_complete_data_received((esp_http_client_handle_t)client);
}

void https_init() { s_mutex = xSemaphoreCreateMutex(); }

int https_get(const char *url, const char *token, const std::function<void(HttpsBody &)> &on_body) {
  esp_http_client_config_t config = {};
  config.url = url;
  config.timeout_ms = TIMEOUT_MS;
  config.crt_bundle_attach = esp_crt_bundle_attach;

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  int status = 0; // Код ответа
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (client == nullptr) {
    ESP_LOGE(TAG, "HTTP client init failed");
  } else {
    if (token != nullptr)
      esp_http_client_set_header(client, "Authorization", (std::string("Bearer ") + token).c_str());

    esp_err_t err = esp_http_client_open(client, 0); // 0 - запрос без тела
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Connection failed: %s", esp_err_to_name(err));
    } else if (esp_http_client_fetch_headers(client) < 0) {
      ESP_LOGE(TAG, "No response from server");
    } else {
      status = esp_http_client_get_status_code(client);
      if (status == 200) {
        HttpsBody body(client);
        on_body(body);
      } else {
        ESP_LOGE(TAG, "HTTP code %d", status);
      }
    }
    esp_http_client_cleanup(client);
  }
  xSemaphoreGive(s_mutex);
  return status;
}
