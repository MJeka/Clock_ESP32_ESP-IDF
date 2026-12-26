/**
 * @file web_pages.h
 * @brief Главная страница веб-интерфейса.
 */
#ifndef WEB_PAGES_H
#define WEB_PAGES_H

#include "alerts.h"           // Состояние воздушной тревоги
#include "esp_http_server.h"  // Отправка ответа браузеру
#include "settings_manager.h" // Настройки, показываемые на странице
#include <string>             // Строки C++

/**
 * @brief Отправляет страницу браузеру частями.
 * Вся страница (около 25 КБ) в оперативной памяти не собирается.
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

/** @brief Сведения о состоянии часов для главной страницы (все, что не входит в настройки). */
struct page_state_t {
  int wmo_code;            // Код погоды (WMO) или -1, если данных еще нет
  std::string last_update; // Время последнего обновления погоды
  alerts_info_t alerts;    // Состояние воздушной тревоги
  std::string token_hint;  // Начало токена alerts.in.ua со звездочками или пустая строка
  bool connected;          // Часы подключены к домашней сети
  int rssi;                // Уровень сигнала этой сети, dBm
  bool setup_mode;         // Режим настройки (точка доступа): раздел Wi-Fi раскрыт
  bool saved;              // Настройки только что сохранены: показать сообщение
  bool has_password;       // Задан пароль страницы
  bool mismatch;           // Два поля нового пароля не совпали: показать сообщение
};

/**
 * @brief Формирует главную страницу и отправляет ее по частям.
 * @param s Получатель HTML-кода.
 * @param settings Копия настроек.
 * @param state Текущее состояние часов.
 */
void write_index_page(PageWriter &s, const device_settings_t &settings, const page_state_t &state);

/**
 * @brief Формирует страницу входа с одним полем "Пароль".
 * @param s Получатель HTML-кода.
 * @param wrong Введен неверный пароль: показать сообщение.
 * @param changed Пароль только что задан или изменен: попросить ввести его.
 */
void write_login_page(PageWriter &s, bool wrong, bool changed);

#endif // WEB_PAGES_H
