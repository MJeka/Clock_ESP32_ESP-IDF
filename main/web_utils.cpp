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
  std::string result;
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

bool form_get(const std::string &body, const std::string &name, std::string &value) {
  value.clear();
  size_t begin = 0; // Начало пары "имя=значение"
  while (begin < body.size()) {
    size_t end = std::min(body.find('&', begin), body.size());
    size_t equals = body.find('=', begin);
    if (equals < end && url_decode(body, begin, equals) == name) {
      value = url_decode(body, equals + 1, end);
      return true;
    }
    begin = end + 1;
  }
  return false;
}

std::string trim(const std::string &text) {
  const char *spaces = " \t\r\n";
  size_t begin = text.find_first_not_of(spaces);
  if (begin == std::string::npos)
    return "";
  return text.substr(begin, text.find_last_not_of(spaces) - begin + 1);
}

int form_get_int(const std::string &body, const std::string &name, int current, int min_value, int max_value) {
  std::string value;
  form_get(body, name, value);
  value = trim(value);

  char *end = nullptr; // Первый неразобранный символ
  long parsed = strtol(value.c_str(), &end, 10); // 10 - десятичная система
  if (value.empty() || *end != '\0')
    return current;
  return (int)std::clamp(parsed, (long)min_value, (long)max_value);
}

city_input_t parse_city(const std::string &text) {
  size_t first = text.find(',');
  size_t second = first == std::string::npos ? first : text.find(',', first + 1);
  size_t third = second == std::string::npos ? second : text.find(',', second + 1);
  if (first == 0 || third == std::string::npos)
    return {text, false, 0, 0}; // Введено вручную: координаты не меняются

  return {text.substr(0, second), true, strtof(text.c_str() + second + 1, nullptr),
          strtof(text.c_str() + third + 1, nullptr)};
}

std::string html_escape(const std::string &text) {
  std::string result;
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

std::string utf8_truncate(const std::string &text, size_t limit) {
  if (text.size() <= limit)
    return text;
  // Байты продолжения UTF-8 имеют вид 10xxxxxx: отступаем к началу символа
  while (limit > 0 && ((unsigned char)text[limit] & 0xC0) == 0x80)
    limit--;
  return text.substr(0, limit);
}
