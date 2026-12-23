/**
 * @file alerts_parser.h
 * @brief Разбор ответов alerts.in.ua. От ESP-IDF не зависит.
 */
#ifndef ALERTS_PARSER_H
#define ALERTS_PARSER_H

#include <ArduinoJson.h> // Разбор JSON
#include <stdint.h>      // uint8_t
#include <string.h>      // strcmp

/** @brief Коды alerts.in.ua для города (0 - не учитывается). */
struct alert_region_t {
  int hromada; // Громада или город
  int raion;   // Район
  int oblast;  // Область
};

/** @brief Уровень тревоги в порядке возрастания опасности. */
enum alert_level_t : uint8_t { ALERT_NONE, ALERT_YELLOW, ALERT_RED };

/** @brief Вид угрозы, от него зависит рисунок значка. */
enum alert_threat_t : uint8_t { THREAT_UNKNOWN, THREAT_DRONE, THREAT_MISSILE };

/**
 * @brief Находит коды города в базе городов.
 * @param city Город из настроек: "Kharkiv,UA" или название на русском, украинском, английском.
 * @return false, если города в базе нет.
 */
bool alerts_find_region(const char *city, alert_region_t &region);

/** @brief Подходит ли код локации городу. */
bool alerts_region_contains(const alert_region_t &region, int uid);

/** @brief Определяет вид угрозы по полю threat_type. */
alert_threat_t alerts_threat_kind(const char *type);

/**
 * @brief Читает строку состояний: символ с номером N относится к локации с кодом N.
 * @param reader Ответ /v2/iot/active_air_raid_alerts.json.
 * @param level Наибольший уровень среди громады, района и области.
 * @return false, если ответ поврежден или в нем нет нужных локаций.
 */
template <typename Reader>
bool alerts_read_level(Reader &reader, const alert_region_t &region, alert_level_t &level) {
  level = ALERT_NONE;
  if (reader.read() != '"')
    return false;

  int last = region.hromada; // Наибольший из нужных кодов
  last = region.raion > last ? region.raion : last;
  last = region.oblast > last ? region.oblast : last;
  int value;
  for (int uid = 0; (value = reader.read()) >= 0 && value != '"'; uid++) {
    if (strchr("NRYPA ", value) == nullptr)
      return false;
    if (uid == last)
      last = 0; // Все нужные локации есть в ответе
    if (!alerts_region_contains(region, uid))
      continue;
    // P (тревога в части территории) не учитывается: у громады есть свой символ
    if (value == 'R' || value == 'A')
      level = ALERT_RED;
    else if (value == 'Y' && level < ALERT_YELLOW)
      level = ALERT_YELLOW;
  }
  return value == '"' && last == 0;
}

/**
 * @brief Определяет вид угрозы по списку активных тревог.
 * Тревоги разбираются по одной: весь список может занимать сотни килобайт.
 * @param reader Ответ /v1/alerts/active.json.
 * @param level Текущий уровень: угрозы этого уровня важнее остальных.
 * @param threat Найденный вид угрозы или THREAT_UNKNOWN.
 * @return false, если ответ поврежден.
 */
template <typename Reader>
bool alerts_read_threat(Reader &reader, const alert_region_t &region, alert_level_t level, alert_threat_t &threat) {
  threat = THREAT_UNKNOWN;

  // Переход к началу массива "alerts"
  static const char KEY[] = "\"alerts\"";
  size_t matched = 0; // Совпало символов ключа
  int value;
  while (KEY[matched] != '\0' && (value = reader.read()) >= 0)
    matched = value == KEY[matched] ? matched + 1 : (value == KEY[0] ? 1 : 0);
  while ((value = reader.read()) >= 0 && value != '[') {
  }
  if (value < 0)
    return false;

  // Остальные поля тревоги в память не попадают
  JsonDocument filter;
  filter["location_uid"] = true;
  filter["alert_type"] = true;
  filter["threats"][0]["threat_type"] = true;
  filter["threats"][0]["level"] = true;

  const char *level_name = level == ALERT_RED ? "red" : "yellow";
  alert_threat_t other = THREAT_UNKNOWN; // Угроза другого уровня
  for (;;) {
    // Пробелы и запятые между тревогами пропускаются, '{' открывает следующую
    while ((value = reader.read()) >= 0 && value != '{' && value != ']') {
    }
    if (value != '{')
      break;

    // Скобка уже прочитана: возвращаем ее разборщику
    struct {
      Reader &source;
      bool brace;
      int read() {
        if (!brace)
          return source.read();
        brace = false;
        return '{';
      }
      size_t readBytes(char *data, size_t length) {
        size_t count = 0;
        int next;
        while (count < length && (next = read()) >= 0)
          data[count++] = (char)next;
        return count;
      }
    } object = {reader, true};

    JsonDocument alert;
    if (deserializeJson(alert, object, DeserializationOption::Filter(filter)))
      return false;
    if (strcmp(alert["alert_type"] | "", "air_raid") != 0 ||
        !alerts_region_contains(region, alert["location_uid"].as<int>()))
      continue;

    for (JsonObjectConst item : alert["threats"].as<JsonArrayConst>()) {
      alert_threat_t kind = alerts_threat_kind(item["threat_type"] | "");
      alert_threat_t &target = strcmp(item["level"] | "", level_name) == 0 ? threat : other;
      if (kind > target)
        target = kind; // При нескольких угрозах показывается самая опасная
    }
  }
  if (threat == THREAT_UNKNOWN)
    threat = other;
  return value == ']';
}

#endif // ALERTS_PARSER_H
