/**
 * @file settings_manager.h
 * @brief Хранение настроек в энергонезависимой памяти (NVS).
 *
 * Пространство имен, ключи и форматы совпадают с Arduino-версией (Preferences),
 * поэтому при смене прошивки сохраненные настройки остаются.
 */
#ifndef SETTINGS_MANAGER_H
#define SETTINGS_MANAGER_H

#include <stdint.h> // Целые типы фиксированного размера

/** @brief Настройки устройства. */
struct device_settings_t {
  char ssid[33];              // Имя Wi-Fi: до 32 символов по стандарту 802.11 + завершающий ноль
  char password[64];          // Пароль Wi-Fi: до 63 символов + завершающий ноль
  char city[64];              // Город для отображения
  float lat;                  // Широта
  float lon;                  // Долгота
  int32_t day_brightness;     // Яркость днем (0-255)
  int32_t night_brightness;   // Яркость ночью (0-255)
  int32_t night_start_hour;   // Час начала ночного режима (0-23)
  int32_t night_end_hour;     // Час окончания ночного режима (0-23)
  int32_t show_alert_icon;    // Показывать значок тревоги: 1 - да, 0 - нет
  char alerts_token[129];     // Токен alerts.in.ua: до 128 символов + завершающий ноль
};

/** Текущие настройки. Доступ из разных задач - под app_lock() */
extern device_settings_t settings;

/** @brief Инициализирует NVS и загружает настройки (или значения по умолчанию). */
void settings_load();

/** @brief Сохраняет имя и пароль Wi-Fi. @return true при успехе. */
bool settings_save_wifi(const char *ssid, const char *password);

/** @brief Сохраняет яркость, ночной режим, город и параметры тревоги из settings. @return true при успехе. */
bool settings_save_device();

/** @brief Удаляет только имя и пароль Wi-Fi. */
void settings_clear_wifi();

/** @brief Удаляет все настройки, включая токен alerts.in.ua. */
void settings_clear_all();

#endif // SETTINGS_MANAGER_H
