/**
 * @file web_auth.cpp
 * @brief Пароль веб-интерфейса: хранение и проверка.
 *
 * Вход: страница с одним полем "Пароль". После верного пароля браузер получает
 * cookie со случайным ключом. Ключ один на все браузеры, хранится только в памяти
 * и меняется после перезагрузки часов и смены пароля: тогда нужно войти заново.
 *
 * Пароль сбрасывается только после прошивки по USB, обновление по Wi-Fi его сохраняет.
 *
 * Как распознается прошивка по USB: idf.py flash (и загрузка из Arduino/PlatformIO)
 * всегда заново записывает раздел otadata пустыми байтами 0xFF, даже если прошивается
 * тот же файл. Загрузчик читает в этом разделе только первые 32 байта каждого из двух
 * секторов по 4 КБ, поэтому дальше в каждом секторе часы ставят свою метку. Если метки
 * нет ни в одном секторе, значит прошили по USB. Обновление по Wi-Fi стирает только
 * один сектор, метка в другом остается.
 */
#include "web_auth.h"
#include "esp_log.h"        // Вывод в Serial
#include "esp_partition.h"  // Метка в разделе otadata
#include "esp_random.h"     // Случайный ключ входа
#include "nvs.h"            // Чтение и запись NVS
#include <stdio.h>          // snprintf
#include <string.h>         // strlen, memcmp, memset

static const char *TAG = "WEB_AUTH"; // Метка сообщений в Serial
// То же пространство имен, что у настроек: полный сброс удаляет и пароль страницы
static const char *NVS_NAMESPACE = "wifi-config";
static const char *KEY_PASSWORD = "web_pass"; // Ключ пароля

static const char FLASH_MARK[8] = {'W', 'E', 'B', 'M', 'A', 'R', 'K', '1'}; // Метка "USB-прошивка учтена"
static const size_t MARK_OFFSET = 0x800;  // Место метки от начала сектора: загрузчик его не читает
static const size_t SECTOR_SIZE = 0x1000; // Размер сектора Flash, байт
static const int SECTORS = 2;             // В разделе otadata два сектора

static char s_password[WEB_PASSWORD_MAX + 1] = ""; // Действующий пароль, пустая строка - без пароля
static const char *COOKIE_NAME = "clock_session"; // Имя cookie с ключом входа
static const size_t TOKEN_LENGTH = 32;            // Ключ: 16 случайных байт в виде 32 знаков
static char s_token[TOKEN_LENGTH + 1] = "";       // Действующий ключ входа

/** @return Раздел otadata или nullptr, если его нет. */
static const esp_partition_t *otadata() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
}

/** @return true, если метка есть хотя бы в одном секторе (или проверить нечем). */
static bool has_flash_mark() {
  const esp_partition_t *partition = otadata(); // Раздел с метками
  if (partition == nullptr)
    return true; // Без раздела пароль не трогаем
  for (int i = 0; i < SECTORS; i++) {
    char data[sizeof(FLASH_MARK)]; // Прочитанные байты на месте метки
    if (esp_partition_read(partition, i * SECTOR_SIZE + MARK_OFFSET, data, sizeof(data)) != ESP_OK)
      return true; // Ошибка чтения не повод убирать пароль
    if (memcmp(data, FLASH_MARK, sizeof(data)) == 0)
      return true;
  }
  return false;
}

void web_auth_mark_flash() {
  const esp_partition_t *partition = otadata(); // Раздел с метками
  if (partition == nullptr)
    return;
  for (int i = 0; i < SECTORS; i++) {
    size_t offset = i * SECTOR_SIZE + MARK_OFFSET; // Адрес метки в разделе
    char data[sizeof(FLASH_MARK)];                  // Что там записано сейчас
    char empty[sizeof(FLASH_MARK)];                 // Вид стертой памяти
    memset(empty, 0xFF, sizeof(empty));
    // Пишем только в стертое место: стирать сектор не нужно, записи загрузчика не затрагиваются
    if (esp_partition_read(partition, offset, data, sizeof(data)) == ESP_OK && memcmp(data, empty, sizeof(data)) == 0 &&
        esp_partition_write(partition, offset, FLASH_MARK, sizeof(FLASH_MARK)) != ESP_OK)
      ESP_LOGE(TAG, "Flash mark write failed");
  }
}

/**
 * @brief Создает ключ входа. Вызывается при первом входе: к этому времени Wi-Fi
 * работает, и аппаратный генератор выдает действительно случайные числа.
 */
static void new_token() {
  uint8_t random[TOKEN_LENGTH / 2]; // Случайные байты от аппаратного генератора
  esp_fill_random(random, sizeof(random));
  for (size_t i = 0; i < sizeof(random); i++)
    snprintf(s_token + i * 2, 3, "%02x", random[i]);
}

/** @brief Сравнивает строки за время, не зависящее от числа совпавших символов. */
static bool is_same(const char *given, const char *expected) {
  size_t length = strlen(expected); // Длина правильной строки
  if (strlen(given) != length)
    return false;
  unsigned char difference = 0; // Останется 0 только при полном совпадении
  for (size_t i = 0; i < length; i++)
    difference |= (unsigned char)(given[i] ^ expected[i]);
  return difference == 0;
}

bool web_auth_clear() {
  s_password[0] = '\0';
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return false;
  // Отсутствие ключа ошибкой не считается
  nvs_erase_key(nvs, KEY_PASSWORD);
  esp_err_t err = nvs_commit(nvs); // Результат фиксации
  nvs_close(nvs);
  return err == ESP_OK;
}

void web_auth_init() {
  // Нет метки - часы только что прошиты по USB: пароль удаляется
  if (!has_flash_mark()) {
    ESP_LOGI(TAG, "Flashed over USB, web password removed");
    if (!web_auth_clear())
      return; // Не удалось: метка не ставится, повторим при следующем запуске
  }
  web_auth_mark_flash(); // Восстанавливает метку и в секторе, стертом обновлением по Wi-Fi

  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK)
    return; // Настроек еще нет, значит нет и пароля
  size_t size = sizeof(s_password); // Размер буфера пароля
  if (nvs_get_str(nvs, KEY_PASSWORD, s_password, &size) != ESP_OK)
    s_password[0] = '\0'; // Пароль не задан
  nvs_close(nvs);
  s_token[0] = '\0'; // После перезагрузки нужно войти заново
}

bool web_auth_is_enabled() { return s_password[0] != '\0'; }

bool web_auth_is_valid_password(const std::string &password) {
  if (password.size() < WEB_PASSWORD_MIN || password.size() > WEB_PASSWORD_MAX)
    return false;
  // Только латиница, цифры, знаки и пробел: их все браузеры передают одинаково
  for (unsigned char c : password)
    if (c < 0x20 || c > 0x7E)
      return false;
  return true;
}

bool web_auth_set_password(const std::string &password) {
  if (!web_auth_is_valid_password(password))
    return false;
  nvs_handle_t nvs; // Открытое хранилище
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return false;
  esp_err_t err = nvs_set_str(nvs, KEY_PASSWORD, password.c_str()); // Результат записи
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "NVS write failed: %s", esp_err_to_name(err));
    return false;
  }
  strlcpy(s_password, password.c_str(), sizeof(s_password));
  s_token[0] = '\0'; // Вошедшие со старым паролем входят заново
  return true;
}

bool web_auth_is_allowed(httpd_req_t *req) {
  if (!web_auth_is_enabled())
    return true;
  char token[TOKEN_LENGTH + 1] = ""; // Ключ из cookie браузера
  size_t size = sizeof(token);       // Размер буфера, слишком длинное значение не принимается
  if (httpd_req_get_cookie_val(req, COOKIE_NAME, token, &size) != ESP_OK)
    return false;
  return s_token[0] != '\0' && is_same(token, s_token);
}

bool web_auth_login(httpd_req_t *req, const std::string &password) {
  if (!web_auth_is_enabled() || !is_same(password.c_str(), s_password))
    return false;
  if (s_token[0] == '\0')
    new_token();
  // Строка статическая: сервер читает ее позже, при отправке ответа
  static char cookie[96];
  // HttpOnly: скрипты cookie не видят. SameSite=Strict: с чужих сайтов она не передается
  snprintf(cookie, sizeof(cookie), "%s=%s; Path=/; HttpOnly; SameSite=Strict", COOKIE_NAME, s_token);
  httpd_resp_set_hdr(req, "Set-Cookie", cookie);
  return true;
}
