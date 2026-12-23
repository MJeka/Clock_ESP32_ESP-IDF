/**
 * @file alerts_parser.cpp
 * @brief Сопоставление городов и видов угроз с данными alerts.in.ua.
 */
#include "alerts_parser.h"
#include "cities_db.h" // База городов с кодами локаций
#include <stdio.h>     // sscanf
#include <strings.h>   // strncasecmp

/** @brief Ищет город в базе по названию на одном из трех языков. */
bool alerts_find_region(const char *city, alert_region_t &region) {
  size_t length = strcspn(city, ","); // Название без кода страны
  if (length == 0)
    return false; // Город не задан

  for (const char *record : CITIES_DATABASE) {
    const char *field = record; // Начало текущего поля записи
    bool found = false;         // Совпало ли одно из названий
    for (int i = 0; i < 3; i++) { // Названия на трех языках
      size_t size = strcspn(field, "|"); // Длина названия до разделителя
      // Совпасть должно все название, регистр латинских букв не важен
      found |= size == length && strncasecmp(field, city, length) == 0;
      field += size + 1; // Переход за разделитель
    }
    // Коды - последнее поле записи, три числа через дробь
    if (found)
      return sscanf(strrchr(record, '|') + 1, "%d/%d/%d", &region.hromada, &region.raion, &region.oblast) == 3;
  }
  return false; // Города нет в базе
}

/** @brief Сравнивает код локации с кодами громады, района и области. */
bool alerts_region_contains(const alert_region_t &region, int uid) {
  // Код 0 означает "не учитывается" и ни с чем не совпадает
  return uid > 0 && (uid == region.hromada || uid == region.raion || uid == region.oblast);
}

/** @brief Сводит типы угроз сервиса к дрону или ракете. */
alert_threat_t alerts_threat_kind(const char *type) {
  if (strcmp(type, "drones") == 0)
    return THREAT_DRONE;

  // Авиация - носитель ракет и авиабомб, поэтому тоже показывается ракетой
  static const char *const MISSILES[] = {"ballistic_missiles",       "cruise_missiles",           "unspecified_missiles",
                                         "guided_aerial_bombs",      "mig31k_departure",          "tactic_aircraft_activity",
                                         "strategic_aircraft_activity"};
  for (const char *missile : MISSILES)
    if (strcmp(type, missile) == 0)
      return THREAT_MISSILE;
  return THREAT_UNKNOWN; // Работа ПВО и новые типы
}
