/**
 * @file web_utils.h
 * @brief Разбор HTML-форм и экранирование текста. От ESP-IDF не зависит.
 */
#ifndef WEB_UTILS_H
#define WEB_UTILS_H

#include <string> // Строки C++

/**
 * @brief Находит поле формы (application/x-www-form-urlencoded) и декодирует его.
 * @param body Тело запроса.
 * @param name Имя поля.
 * @param value Декодированное значение (пустое, если поля нет).
 * @return true, если поле присутствует.
 */
bool form_get(const std::string &body, const std::string &name, std::string &value);

/** @brief Удаляет пробельные символы в начале и в конце строки. */
std::string trim(const std::string &text);

/**
 * @brief Читает целое число из поля формы.
 * @param current Возвращается, если поле пустое или содержит не число.
 * @return Значение в пределах [min_value, max_value].
 */
int form_get_int(const std::string &body, const std::string &name, int current, int min_value, int max_value);

/** @brief Разобранное значение поля "Город". */
struct city_input_t {
  std::string name;     // "Имя,Страна" или введенный вручную текст
  bool has_coordinates; // Выбран город из списка: координаты заданы
  float lat;            // Широта
  float lon;            // Долгота
};

/** @brief Разбирает город в формате "Имя,Страна,Lat,Lon" или произвольный текст. */
city_input_t parse_city(const std::string &text);

/** @brief Заменяет служебные символы HTML, чтобы имя сети не нарушило разметку. */
std::string html_escape(const std::string &text);

/** @brief Обрезает строку до limit байт, не разрывая символ UTF-8. */
std::string utf8_truncate(const std::string &text, size_t limit);

#endif // WEB_UTILS_H
