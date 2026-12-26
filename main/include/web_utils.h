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
 * @param body Тело запроса.
 * @param name Имя поля.
 * @param current Возвращается, если поле пустое или содержит не число.
 * @param min_value Наименьшее допустимое значение.
 * @param max_value Наибольшее допустимое значение.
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

/** @brief Экранирует текст для вставки внутрь строки JSON (кавычки, обратная черта, управляющие символы). */
std::string json_escape(const std::string &text);

/**
 * @brief Проверяет токен. Посторонние символы могли бы нарушить заголовок запроса.
 * @param token Введенный токен.
 * @param limit Наибольшая длина, символов.
 * @return true, если токен не пустой и состоит из латинских букв, цифр и знаков - _ .
 */
bool is_token_valid(const std::string &token, size_t limit);

/**
 * @brief Скрывает токен для вывода на страницу.
 * @param token Полный токен.
 * @return Первые 4 символа и 8 звездочек. Их число не зависит от длины токена.
 */
std::string mask_token(const std::string &token);

/** @brief Обрезает строку до limit байт, не разрывая символ UTF-8. */
std::string utf8_truncate(const std::string &text, size_t limit);

#endif // WEB_UTILS_H
