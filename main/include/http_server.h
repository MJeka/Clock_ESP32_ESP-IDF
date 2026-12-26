/**
 * @file http_server.h
 * @brief Веб-сервер настройки устройства.
 */
#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

/**
 * @brief Запускает веб-сервер на порту 80. Повторный вызов ничего не делает.
 * @return true, если сервер работает.
 */
bool http_server_start();

#endif // HTTP_SERVER_H
