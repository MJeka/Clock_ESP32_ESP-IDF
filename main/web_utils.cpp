/**
 * @file web_utils.cpp
 * @brief Разбор HTML-форм и экранирование текста.
 */
#include "web_utils.h"
#include <algorithm> // std::clamp
#include <stdlib.h>  // strtol, strtof

/** @brief Значение шестнадцатеричной цифры или -1. */
static int hex_digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

/** @brief Декодирует часть строки: "+" - пробел, "%XX" - байт. */
static std::string url_decode(const std::string &text, size_t begin, size_t end) {
  std::string result; // Декодированный текст
  for (size_t i = begin; i < end; i++) {
    if (text[i] == '+') {
      result += ' ';
    } else if (text[i] == '%' && i + 2 < end && hex_digit(text[i + 1]) >= 0 && hex_digit(text[i + 2]) >= 0) {
      result += (char)(hex_digit(text[i + 1]) * 16 + hex_digit(text[i + 2]));
      i += 2; // Две цифры уже обработаны
    } else {
      result += text[i];
    }
  }
  return result;
}

/** @brief Ищет поле формы по имени и декодирует его значение. */
bool form_get(const std::string &body, const std::string &name, std::string &value) {
  value.clear();
  size_t begin = 0; // Начало пары "имя=значение"
  while (begin < body.size()) {
    size_t end = std::min(body.find('&', begin), body.size()); // Конец пары
    size_t equals = body.find('=', begin);                     // Знак между именем и значением
    if (equals < end && url_decode(body, begin, equals) == name) {
      value = url_decode(body, equals + 1, end);
      return true;
    }
    begin = end + 1; // Следующая пара
  }
  return false;
}

/** @brief Убирает пробелы по краям строки. */
std::string trim(const std::string &text) {
  const char *spaces = " \t\r\n";                  // Удаляемые символы
  size_t begin = text.find_first_not_of(spaces); // Первый значащий символ
  if (begin == std::string::npos)
    return ""; // Только пробелы
  return text.substr(begin, text.find_last_not_of(spaces) - begin + 1);
}

/** @brief Читает число из формы и ограничивает его допустимыми пределами. */
int form_get_int(const std::string &body, const std::string &name, int current, int min_value, int max_value) {
  std::string value; // Текст поля
  form_get(body, name, value);
  value = trim(value);

  char *end = nullptr; // Первый неразобранный символ
  long parsed = strtol(value.c_str(), &end, 10); // 10 - десятичная система
  if (value.empty() || *end != '\0')
    return current; // Не число: остается прежнее значение
  return (int)std::clamp(parsed, (long)min_value, (long)max_value);
}

/** @brief Разделяет "Город,Страна,широта,долгота" на название и координаты. */
city_input_t parse_city(const std::string &text) {
  // Положение трех запятых, npos - запятой нет
  size_t first = text.find(',');
  size_t second = first == std::string::npos ? first : text.find(',', first + 1);
  size_t third = second == std::string::npos ? second : text.find(',', second + 1);
  if (first == 0 || third == std::string::npos)
    return {text, false, 0, 0}; // Введено вручную: координаты не меняются

  // Выбрано из списка: название без координат и сами координаты
  return {text.substr(0, second), true, strtof(text.c_str() + second + 1, nullptr),
          strtof(text.c_str() + third + 1, nullptr)};
}

/** @brief Заменяет символы, имеющие особое значение в HTML. */
std::string html_escape(const std::string &text) {
  std::string result; // Безопасный для страницы текст
  for (char c : text) {
    switch (c) {
    case '&': result += "&amp;"; break;
    case '<': result += "&lt;"; break;
    case '>': result += "&gt;"; break;
    case '"': result += "&quot;"; break;
    case '\'': result += "&#39;"; break;
    default: result += c;
    }
  }
  return result;
}

/** @brief Экранирует служебные символы строки JSON. */
std::string json_escape(const std::string &text) {
  static const char HEX[] = "0123456789abcdef"; // Цифры для записи \u00XX
  std::string result;                           // Безопасный для JSON текст
  for (char c : text) {
    unsigned char byte = (unsigned char)c; // Код символа без знака
    if (c == '"' || c == '\\') {
      result += '\\'; // Кавычке и обратной черте нужна черта впереди
      result += c;
    } else if (byte < 0x20) {
      result += "\\u00"; // Управляющие символы передаются кодом
      result += HEX[byte >> 4];
      result += HEX[byte & 0x0F];
    } else {
      result += c; // Остальное, включая байты UTF-8, без изменений
    }
  }
  return result;
}

/** @brief Укорачивает строку, не разрезая символ UTF-8. */
std::string utf8_truncate(const std::string &text, size_t limit) {
  if (text.size() <= limit)
    return text; // Строка помещается целиком
  // Байты продолжения UTF-8 имеют вид 10xxxxxx: отступаем к началу символа
  while (limit > 0 && ((unsigned char)text[limit] & 0xC0) == 0x80)
    limit--;
  return text.substr(0, limit);
}

/** @brief Проверяет длину и символы токена. */
bool is_token_valid(const std::string &token, size_t limit) {
  // Допустимые символы
  static const char *const ALLOWED = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
  return !token.empty() && token.size() <= limit && token.find_first_not_of(ALLOWED) == std::string::npos;
}

/** @brief Оставляет начало токена, остальное заменяет звездочками. */
std::string mask_token(const std::string &token) {
  // Токен короче 16 символов скрывается полностью: начало раскрыло бы заметную его часть
  return (token.size() >= 16 ? token.substr(0, 4) : "") + "********";
}
