/**
 * @file lang.h
 * @brief Язык веб-страницы и экрана часов.
 *
 * Тексты лежат в main/lang (файлы .txt), по файлу на язык. При сборке tools/make_lang.py
 * превращает их в таблицы, поэтому новый язык - это новый файл и пересборка.
 * Тот же язык действует и на экране часов.
 */
#ifndef LANG_H
#define LANG_H

#include "lang_keys.h" // Ключи строк, создаются при сборке
#include <string>      // Строки C++

/** @brief Один язык: код, название и все строки. */
struct language_t {
  const char *code;          // Код языка: "en", "ru", "uk"
  const char *name;          // Название на самом этом языке, для переключателя
  const char *text[L_COUNT]; // Строки по порядку ключей
};

extern const language_t LANGUAGES[]; // Все собранные языки, английский первым
extern const int LANGUAGE_COUNT;     // Количество языков

/** @brief Читает выбранный язык из NVS. Вызывается после settings_load(). */
void lang_load();

/**
 * @brief Выбирает язык и сохраняет выбор.
 * @param code Код языка.
 * @return true, если такой язык есть и выбор записан.
 */
bool lang_set(const std::string &code);

/** @return Код текущего языка. */
const char *lang_code();

/** @return Строка текущего языка по ключу. */
const char *tr(lang_key_t key);

#endif // LANG_H
