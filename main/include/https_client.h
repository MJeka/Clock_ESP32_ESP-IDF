/**
 * @file https_client.h
 * @brief Загрузка данных по HTTPS. Запросы выполняются по одному: каждое
 * защищенное соединение занимает около 40 КБ памяти.
 */
#ifndef HTTPS_CLIENT_H
#define HTTPS_CLIENT_H

#include <functional> // Обработчик ответа
#include <stddef.h>   // size_t

/** @brief Тело ответа, которое читается по частям. Подходит для ArduinoJson. */
class HttpsBody {
public:
  explicit HttpsBody(void *client) : client(client) {}
  /** @brief Следующий байт или -1, если данные закончились. */
  int read();
  /** @brief Читает до length байт. @return Число прочитанных байт. */
  size_t readBytes(char *data, size_t length);
  /** @brief Получен ли ответ полностью. */
  bool is_complete() const;

private:
  bool fill(); // Загружает следующую часть ответа

  void *client;          // Дескриптор esp_http_client
  char buffer[512];      // Загруженная часть ответа
  size_t position = 0;   // Прочитано байт из buffer
  size_t available = 0;  // Байт в buffer
};

/** @brief Готовит защиту от одновременных запросов. Вызывается один раз при запуске. */
void https_init();

/**
 * @brief Выполняет GET-запрос.
 * @param url Адрес.
 * @param token Токен для заголовка Authorization или nullptr.
 * @param on_body Обработчик тела ответа, вызывается только при коде 200.
 * @return Код ответа HTTP или 0, если связи с сервером нет.
 */
int https_get(const char *url, const char *token, const std::function<void(HttpsBody &)> &on_body);

#endif // HTTPS_CLIENT_H
