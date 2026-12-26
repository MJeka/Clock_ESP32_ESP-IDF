/**
 * @file wifi_manager.h
 * @brief Подключение к Wi-Fi, точка доступа для настройки и поиск сетей.
 */
#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <string> // Строки для списка сетей

/** Состояния поиска сетей (значения те же, что у WiFi.scanComplete() в Arduino) */
static const int WIFI_SCAN_IDLE = -2;    // Поиск не запускался
static const int WIFI_SCAN_RUNNING = -1; // Поиск выполняется

/** @brief Инициализирует сетевой стек и драйвер Wi-Fi. */
void wifi_init();

/**
 * @brief Включает режим клиента и начинает подключение к сети.
 * Имя и пароль остаются в драйвере и после запуска точки доступа.
 * @param ssid Имя сети.
 * @param password Пароль (пустая строка - открытая сеть).
 */
void wifi_start_sta(const char *ssid, const char *password);

/** @brief Начинает новую попытку подключения к сети, заданной в драйвере. */
void wifi_reconnect();

/** @brief Прерывает подключение или отключается от сети. */
void wifi_disconnect();

/** @brief Есть ли подключение к Wi-Fi с полученным IP-адресом. */
bool wifi_is_connected();

/** @brief IP-адрес часов в домашней сети. */
std::string wifi_get_ip();

/** @brief Останавливает подключение и запускает открытую точку доступа ESP-CLOCK-XXXX. */
void wifi_start_ap();

/** @brief Выключает точку доступа, не разрывая подключение к домашней сети. */
void wifi_stop_ap();

/** @brief Имя точки доступа. */
const char *wifi_get_ap_name();

/** @brief Пароль точки доступа: "clock" и те же четыре знака, что в конце ее имени. */
const char *wifi_get_ap_password();

/** @brief Количество клиентов, подключенных к точке доступа. */
int wifi_ap_client_count();

/** @brief Запускает фоновый поиск сетей. */
void wifi_scan_start();

/**
 * @brief Собирает список найденных сетей для веб-страницы.
 * Одинаковые имена (несколько точек одной сети) объединяются, остается самый сильный сигнал.
 * @return JSON вида {"status":N,"list":[{"s":"имя","r":-40,"l":1}]}:
 *         status - состояние поиска, r - сигнал в dBm, l - сеть с паролем.
 */
std::string wifi_get_networks_json();

/** @brief Уровень сигнала сети, к которой подключены часы, dBm. 0 - не подключены. */
int wifi_get_rssi();

#endif // WIFI_MANAGER_H
