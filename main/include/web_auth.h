/**
 * @file web_auth.h
 * @brief Пароль веб-интерфейса (по умолчанию его нет).
 * Пароль задается и убирается на самой странице и сбрасывается после прошивки по USB.
 */
#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include "esp_http_server.h" // Запрос браузера
#include <string>            // Строки C++

/** @brief Наименьшая и наибольшая длина пароля страницы, символов. */
static const size_t WEB_PASSWORD_MIN = 4;
static const size_t WEB_PASSWORD_MAX = 32;

/**
 * @brief Читает пароль из памяти. После прошивки по USB пароль удаляется.
 * Вызывается один раз при запуске, после settings_load().
 */
void web_auth_init();

/**
 * @brief Ставит в разделе otadata метку, по которой прошивка по USB отличается от обычного запуска.
 * Вызывается перед обновлением по Wi-Fi, чтобы оно не выглядело как прошивка по USB.
 */
void web_auth_mark_flash();

/** @return true, если пароль страницы задан. */
bool web_auth_is_enabled();

/**
 * @brief Открыт ли доступ этому браузеру. Ничего не отправляет.
 * @param req Запрос браузера.
 * @return true, если пароль не задан или браузер уже вошел (прислал cookie).
 */
bool web_auth_is_allowed(httpd_req_t *req);

/**
 * @brief Проверяет пароль со страницы входа и при успехе добавляет к ответу cookie.
 * Вызывается до отправки ответа.
 * @param req Запрос, на который будет отправлен ответ.
 * @param password Введенный пароль.
 * @return true, если пароль верный.
 */
bool web_auth_login(httpd_req_t *req, const std::string &password);

/** @return true, если пароль подходит по длине и состоит из печатных символов ASCII. */
bool web_auth_is_valid_password(const std::string &password);

/**
 * @brief Задает или меняет пароль. Все вошедшие браузеры должны войти заново.
 * @return true, если пароль записан в память.
 */
bool web_auth_set_password(const std::string &password);

/**
 * @brief Убирает пароль.
 * @return true, если пароля в памяти больше нет.
 */
bool web_auth_clear();

#endif // WEB_AUTH_H
