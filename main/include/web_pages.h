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
  explicit PageWriter(httpd_req_t *req) : request(req) {}
  PageWriter &operator+=(const char *text);
  PageWriter &operator+=(const std::string &text) { return *this += text.c_str(); }
  /** @brief Отправляет остаток и завершает ответ. */
  esp_err_t finish();

private:
  void flush();
  void send(const char *data, size_t length);

  httpd_req_t *request;      // Запрос, на который отправляется страница
  std::string buffer;        // Накопленная часть страницы
  esp_err_t result = ESP_OK; // Первая ошибка отправки
};

/**
 * @brief Формирует главную страницу.
 * @param s Получатель HTML-кода.
 * @param settings Копия настроек.
 * @param networks Список сетей в виде тегов <option>.
 * @param wmo_code Код погоды (WMO) или -1, если данных еще нет.
 * @param last_update Время последнего обновления погоды.
 * @param alert_text Состояние воздушной тревоги.
 */
void write_index_page(PageWriter &s, const device_settings_t &settings, const std::string &networks,
                      int wmo_code, const std::string &last_update, const char *alert_text);

#endif // WEB_PAGES_H
