/**
 * @file dns_server.h
 * @brief DNS-сервер режима настройки: на любое имя отвечает адресом часов.
 * За счет этого телефон сам открывает страницу настройки (Captive Portal).
 */
#ifndef DNS_SERVER_H
#define DNS_SERVER_H

/** @brief Запускает DNS-сервер на порту 53. */
void dns_server_start();

/** @brief Останавливает DNS-сервер. */
void dns_server_stop();

#endif // DNS_SERVER_H
