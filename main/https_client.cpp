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

static const char *TAG = "HTTPS"; // Метка сообщений в Serial
static const int TIMEOUT_MS = 5000;           // Ожидание ответа сервера: 5 с
static SemaphoreHandle_t s_mutex = nullptr;   // Одновременно выполняется один запрос

/** @brief Загружает следующую часть ответа в буфер. */
bool HttpsBody::fill() {
  // Число полученных байт: 0 - конец ответа, меньше 0 - ошибка связи
  int length = esp_http_client_read((esp_http_client_handle_t)client, buffer, sizeof(buffer));
  position = 0; // Чтение начинается с начала буфера
  available = length > 0 ? (size_t)length : 0;
  return available > 0;
}

/** @brief Возвращает следующий байт ответа. */
int HttpsBody::read() {
  // Буфер прочитан: загружаем продолжение
  if (position >= available && !fill())
    return -1;
  // unsigned char: байты больше 127 не должны стать отрицательными и совпасть с -1
  return (unsigned char)buffer[position++];
}

/** @brief Читает несколько байт ответа подряд. */
size_t HttpsBody::readBytes(char *data, size_t length) {
  size_t count = 0; // Прочитано байт
  int value;        // Текущий байт или -1 в конце ответа
  while (count < length && (value = read()) >= 0)
    data[count++] = (char)value;
  return count;
}

/** @brief Проверяет, что ответ не оборвался. */
bool HttpsBody::is_complete() const {
  return esp_http_client_is_complete_data_received((esp_http_client_handle_t)client);
}

/** @brief Создает мьютекс, общий для всех запросов. */
void https_init() { s_mutex = xSemaphoreCreateMutex(); }

/** @brief Выполняет GET-запрос и передает тело ответа обработчику. */
int https_get(const char *url, const char *token, const std::function<void(HttpsBody &)> &on_body) {
  esp_http_client_config_t config = {}; // Параметры соединения
  config.url = url;
  config.timeout_ms = TIMEOUT_MS;
  config.crt_bundle_attach = esp_crt_bundle_attach; // Проверка подлинности сервера

  xSemaphoreTake(s_mutex, portMAX_DELAY); // Ждем завершения запроса другой задачи
  int status = 0;                         // Код ответа, 0 - связи нет
  esp_http_client_handle_t client = esp_http_client_init(&config); // Дескриптор запроса
  if (client == nullptr) {
    ESP_LOGE(TAG, "HTTP client init failed");
  } else {
    // Заголовок авторизации нужен только сервисам с токеном
    if (token != nullptr)
      esp_http_client_set_header(client, "Authorization", (std::string("Bearer ") + token).c_str());

    // Соединение и отправка запроса, 0 - запрос без тела
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Connection failed: %s", esp_err_to_name(err));
    } else if (esp_http_client_fetch_headers(client) < 0) {
      ESP_LOGE(TAG, "No response from server");
    } else {
      status = esp_http_client_get_status_code(client);
      if (status == 200) { // 200 - запрос выполнен
        HttpsBody body(client); // Тело читается по частям, без загрузки в память целиком
        on_body(body);
      } else {
        ESP_LOGE(TAG, "HTTP code %d", status);
      }
    }
    esp_http_client_cleanup(client); // Закрывает соединение и освобождает память
  }
  xSemaphoreGive(s_mutex);
  return status;
}
