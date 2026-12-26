/**
 * @file lang.cpp
 * @brief Язык веб-страницы и экрана часов: выбор и хранение.
 *
 * Выбор хранится в NVS и переживает перезагрузку и обновление прошивки. Пока язык
 * не выбран (и после полного сброса) действует DEFAULT_LANGUAGE из secrets.h,
 * а если он не задан или такого перевода нет - английский.
 */
#include "lang.h"
#include "esp_err.h" // Коды ошибок
#include "esp_log.h" // Предупреждение в Serial
#include "nvs.h"     // Хранение выбора
#include "secrets.h" // DEFAULT_LANGUAGE, если задан
#include <atomic>    // Язык читают разные задачи

#ifndef DEFAULT_LANGUAGE
#define DEFAULT_LANGUAGE "en" // Язык новых часов
#endif

static const char *TAG = "LANG";                   // Метка сообщений в Serial
static const char *NVS_NAMESPACE = "wifi-config"; // Общее пространство настроек
static const char *NVS_KEY = "lang";              // Ключ с кодом языка
static std::atomic<int> s_current{0};             // Номер языка в LANGUAGES, 0 - английский

/** @return Номер языка по коду или -1. */
static int find_language(const std::string &code) {
  for (int i = 0; i < LANGUAGE_COUNT; i++)
    if (code == LANGUAGES[i].code)
      return i;
  return -1;
}

void lang_load() {
  int fallback = find_language(DEFAULT_LANGUAGE); // Язык по умолчанию из secrets.h
  if (fallback < 0) {                             // Опечатка в коде или нет такого файла
    ESP_LOGW(TAG, "DEFAULT_LANGUAGE \"%s\" is not available, English is used", DEFAULT_LANGUAGE);
    fallback = 0;
  }

  char code[8] = "";  // Сохраненный код, пустой - язык еще не выбирали
  nvs_handle_t nvs;   // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
    size_t size = sizeof(code); // Размер буфера
    if (nvs_get_str(nvs, NVS_KEY, code, &size) != ESP_OK)
      code[0] = '\0'; // Ключа нет или значение не читается
    nvs_close(nvs);
  }
  int index = find_language(code); // -1: не выбран или файла перевода больше нет
  s_current = index < 0 ? fallback : index;
}

bool lang_set(const std::string &code) {
  int index = find_language(code); // Принимаются только собранные языки
  if (index < 0)
    return false;
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return false;
  esp_err_t err = nvs_set_str(nvs, NVS_KEY, LANGUAGES[index].code); // Результат записи
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err != ESP_OK)
    return false;
  s_current = index;
  return true;
}

const char *lang_code() { return LANGUAGES[s_current].code; }

const char *tr(lang_key_t key) { return LANGUAGES[s_current].text[key]; }
