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
enum alert_level_t : uint8_t {
  ALERT_NONE,   // Тревоги нет
  ALERT_YELLOW, // Желтый уровень
  ALERT_RED     // Красный уровень
};

/** @brief Вид угрозы в порядке возрастания опасности, от него зависит рисунок значка. */
enum alert_threat_t : uint8_t {
  THREAT_UNKNOWN, // Не указан
  THREAT_DRONE,   // Дроны
  THREAT_MISSILE  // Ракеты, авиабомбы, авиация
};

/**
 * @brief Находит коды города в базе городов.
 * @param city Город из настроек: "Kharkiv,UA" или название на русском, украинском, английском.
 * @param region Найденные коды.
 * @return false, если города в базе нет.
 */
bool alerts_find_region(const char *city, alert_region_t &region);

/**
 * @brief Относится ли локация к городу.
 * @param region Коды города.
 * @param uid Код локации из ответа сервиса.
 */
bool alerts_region_contains(const alert_region_t &region, int uid);

/**
 * @brief Определяет вид угрозы.
 * @param type Значение поля threat_type, например "drones".
 */
alert_threat_t alerts_threat_kind(const char *type);

/**
 * @brief Читает строку состояний: символ с номером N относится к локации с кодом N.
 * @tparam Reader Источник данных с методом read().
 * @param reader Ответ /v2/iot/active_air_raid_alerts.json.
 * @param region Коды города.
 * @param level Наибольший уровень среди громады, района и области.
 * @return false, если ответ поврежден или в нем нет нужных локаций.
 */
template <typename Reader>
bool alerts_read_level(Reader &reader, const alert_region_t &region, alert_level_t &level) {
  level = ALERT_NONE;
  // Ответ - строка JSON, поэтому начинается с кавычки
  if (reader.read() != '"')
    return false;

  int last = region.hromada; // Наибольший из нужных кодов
  last = region.raion > last ? region.raion : last;
  last = region.oblast > last ? region.oblast : last;
  int value; // Текущий символ или -1 в конце ответа
  // Номер символа после кавычки равен коду локации, строка заканчивается кавычкой
  for (int uid = 0; (value = reader.read()) >= 0 && value != '"'; uid++) {
    // N - нет тревоги, R - красный, Y - желтый, P - частично, A - тревога, пробел - нет локации
    if (strchr("NRYPA ", value) == nullptr)
      return false;
    if (uid == last)
      last = 0; // Все нужные локации есть в ответе
    if (!alerts_region_contains(region, uid))
      continue; // Чужая локация
    // P (тревога в части территории) не учитывается: у громады есть свой символ
    if (value == 'R' || value == 'A')
      level = ALERT_RED;
    else if (value == 'Y' && level < ALERT_YELLOW)
      level = ALERT_YELLOW;
  }
  // Строка закрыта кавычкой и содержит все нужные локации
  return value == '"' && last == 0;
}

/**
 * @brief Определяет вид угрозы по списку активных тревог.
 * Тревоги разбираются по одной: весь список может занимать сотни килобайт.
 * @tparam Reader Источник данных с методами read() и readBytes().
 * @param reader Ответ /v1/alerts/active.json.
 * @param region Коды города.
 * @param level Текущий уровень: угрозы этого уровня важнее остальных.
 * @param threat Найденный вид угрозы или THREAT_UNKNOWN.
 * @return false, если ответ поврежден.
 */
template <typename Reader>
bool alerts_read_threat(Reader &reader, const alert_region_t &region, alert_level_t level, alert_threat_t &threat) {
  threat = THREAT_UNKNOWN;

  // Переход к началу массива "alerts"
  static const char KEY[] = "\"alerts\""; // Имя поля вместе с кавычками
  size_t matched = 0;                    // Совпало символов ключа
  int value;                             // Текущий символ или -1 в конце ответа
  // При несовпадении поиск начинается заново, кавычка может быть началом ключа
  while (KEY[matched] != '\0' && (value = reader.read()) >= 0)
    matched = value == KEY[matched] ? matched + 1 : (value == KEY[0] ? 1 : 0);
  // Пропуск двоеточия и пробелов до скобки массива
  while ((value = reader.read()) >= 0 && value != '[') {
  }
  if (value < 0)
    return false; // Ответ закончился раньше списка тревог

  // Нужные поля тревоги: остальные в память не попадают
  JsonDocument filter;
  filter["location_uid"] = true;
  filter["alert_type"] = true;
  filter["threats"][0]["threat_type"] = true;
  filter["threats"][0]["level"] = true;

  const char *level_name = level == ALERT_RED ? "red" : "yellow"; // Уровень в обозначениях сервиса
  alert_threat_t other = THREAT_UNKNOWN; // Угроза другого уровня
  for (;;) { // По одной тревоге за проход
    // Пробелы и запятые между тревогами пропускаются, '{' открывает следующую
    while ((value = reader.read()) >= 0 && value != '{' && value != ']') {
    }
    if (value != '{')
      break; // Конец списка или обрыв ответа

    // Скобка уже прочитана: возвращаем ее разборщику
    struct {
      Reader &source; // Исходный ответ
      bool brace;     // Скобка еще не возвращена

      /** @brief Следующий байт: сначала скобка, затем данные ответа. */
      int read() {
        if (!brace)
          return source.read();
        brace = false;
        return '{';
      }

      /** @brief Читает несколько байт. @return Число прочитанных байт. */
      size_t readBytes(char *data, size_t length) {
        size_t count = 0; // Прочитано байт
        int next;         // Текущий байт или -1
        while (count < length && (next = read()) >= 0)
          data[count++] = (char)next;
        return count;
      }
    } object = {reader, true};

    JsonDocument alert; // Одна тревога, только поля из фильтра
    if (deserializeJson(alert, object, DeserializationOption::Filter(filter)))
      return false; // Поврежденный JSON
    // Нужны только воздушные тревоги выбранного города (не обстрелы и не бои)
    if (strcmp(alert["alert_type"] | "", "air_raid") != 0 ||
        !alerts_region_contains(region, alert["location_uid"].as<int>()))
      continue;

    // Поле threats есть не у каждой тревоги: без него цикл не выполняется
    for (JsonObjectConst item : alert["threats"].as<JsonArrayConst>()) {
      alert_threat_t kind = alerts_threat_kind(item["threat_type"] | ""); // Вид текущей угрозы
      // Угрозы текущего уровня и остальные учитываются отдельно
      alert_threat_t &target = strcmp(item["level"] | "", level_name) == 0 ? threat : other;
      if (kind > target)
        target = kind; // При нескольких угрозах показывается самая опасная
    }
  }
  // Угроз текущего уровня нет: используем найденную на другом уровне
  if (threat == THREAT_UNKNOWN)
    threat = other;
  return value == ']'; // Список прочитан до конца
}

#endif // ALERTS_PARSER_H
