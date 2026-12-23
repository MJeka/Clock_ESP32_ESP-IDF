/**
 * @file web_pages.h
 * @brief Главная страница веб-интерфейса.
 */
#ifndef WEB_PAGES_H
#define WEB_PAGES_H

#include "esp_http_server.h"  // Отправка ответа браузеру
#include "settings_manager.h" // Настройки, показываемые на странице
#include <string>             // Строки C++

/**
 * @brief Отправляет страницу браузеру частями.
 * Вся страница (около 16 КБ) в оперативной памяти не собирается.
 */
class PageWriter {
public:
  /** @brief Начинает страницу. @param req Запрос, на который отправляется ответ. */
  explicit PageWriter(httpd_req_t *req) : request(req) {}

  /** @brief Добавляет текст к странице. */
  PageWriter &operator+=(const char *text);

  /** @brief То же для строки C++. */
  PageWriter &operator+=(const std::string &text) { return *this += text.c_str(); }

  /** @brief Отправляет остаток и завершает ответ. */
  esp_err_t finish();

private:
  /** @brief Отправляет накопленную часть и очищает буфер. */
  void flush();

  /** @brief Отправляет данные браузеру одной частью. */
  void send(const char *data, size_t length);

  httpd_req_t *request;      // Запрос, на который отправляется страница
  std::string buffer;        // Накопленная часть страницы
  esp_err_t result = ESP_OK; // Первая ошибка отправки
};

/**
 * @brief Формирует главную страницу и отправляет ее по частям.
 * @param s Получатель HTML-кода.
 * @param settings Копия настроек.
 * @param networks Список сетей в виде тегов <option>.
 * @param wmo_code Код погоды (WMO) или -1, если данных еще нет.
 * @param last_update Время последнего обновления погоды.
 * @param alert_text Состояние воздушной тревоги.
 * @param token_hint Начало токена alerts.in.ua со звездочками или пустая строка.
 */
void write_index_page(PageWriter &s, const device_settings_t &settings, const std::string &networks,
                      int wmo_code, const std::string &last_update, const char *alert_text,
                      const std::string &token_hint);

#endif // WEB_PAGES_H
