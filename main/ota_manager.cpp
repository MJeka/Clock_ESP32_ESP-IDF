/**
 * @file ota_manager.cpp
 * @brief Обновление прошивки по воздуху в зашифрованном виде.
 *
 * Обмен:
 * 1. GET /ota - часы отдают строку "CLK1 <32 hex>": случайное одноразовое число.
 * 2. POST /ota - заголовок 40 байт и записи. Заголовок: "CLK1" (4), число часов
 *    (16), число компьютера (16), размер прошивки (4, старший байт первым).
 *    Запись: до 4096 байт прошивки, зашифрованных AES-256-GCM, и метка (16).
 *
 * Ключ свой на каждую передачу: PBKDF2-HMAC-SHA256 из пароля OTA и обоих чисел.
 * Сам пароль по сети не передается: неверный пароль виден по метке первой записи.
 * Номер записи входит в вектор GCM, поэтому записи нельзя переставить или
 * повторить. Заголовок с размером проверяется меткой каждой записи, поэтому файл
 * нельзя обрезать или дополнить.
 */
#include "lang.h"             // Тексты на выбранном языке
#include "ota_manager.h"
#include "app_control.h"       // Приостановка главного цикла
#include "display.h"           // Вывод хода обновления
#include "esp_log.h"           // Вывод в Serial
#include "esp_ota_ops.h"       // Запись прошивки
#include "esp_random.h"        // Случайные числа
#include "esp_system.h"        // Перезагрузка
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Паузы
#include "mbedtls/gcm.h"       // Расшифровка AES-GCM
#include "mbedtls/pkcs5.h"     // Ключ из пароля (PBKDF2)
#include "mbedtls/platform_util.h" // Затирание ключа в памяти
#include "secrets.h"           // Свой пароль OTA, если задан
#include "web_auth.h"          // Метка, сохраняющая пароль страницы
#include <memory>              // Автоматическое освобождение буфера
#include <string.h>            // strlen, memcpy, memcmp

static const char *TAG = "OTA";         // Метка сообщений в Serial
static const size_t BLOCK_SIZE = 4096;  // Прошивка в одной записи: сектор Flash, байт
static const size_t TAG_SIZE = 16;      // Метка подлинности GCM после каждой записи
static const size_t NONCE_SIZE = 16;    // Случайное число часов и компьютера, байт
static const size_t HEADER_SIZE = 40;   // Заголовок: "CLK1", два числа и размер
static const size_t KEY_SIZE = 32;      // Ключ AES-256
static const unsigned ITERATIONS = 10000; // Повторов PBKDF2 (так же в ota_upload.py)
static const char MAGIC[] = "CLK1";     // Метка формата передачи
static const int MAX_TIMEOUTS = 3;      // Допустимо ожиданий данных подряд

static uint8_t s_nonce[NONCE_SIZE];     // Число, выданное по GET /ota
static bool s_nonce_valid = false;      // Число выдано и еще не использовано

// OTA_PASSWORD из secrets.h имеет приоритет, без него действует стандартный
#ifndef OTA_PASSWORD
#define OTA_PASSWORD OTA_DEFAULT_PASSWORD
#endif

/**
 * @brief Принимает ровно length байт запроса.
 * @return false при обрыве связи или долгой паузе.
 */
static bool receive_exact(httpd_req_t *req, uint8_t *data, size_t length) {
  size_t received = 0; // Принято байт
  int timeouts = 0;    // Ожиданий данных подряд
  while (received < length) {
    // Принято байт, 0 и меньше - ошибка или истекло ожидание
    int count = httpd_req_recv(req, (char *)data + received, length - received);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < MAX_TIMEOUTS)
      continue; // Короткая пауза в сети: ждем дальше
    if (count <= 0)
      return false;
    timeouts = 0;
    received += (size_t)count;
  }
  return true;
}

/**
 * @brief Отвечает отказом и дочитывает запрос, чтобы компьютер получил ответ,
 * а не обрыв связи. Запрос больше раздела прошивки не дочитывается.
 * @param status Строка состояния HTTP.
 * @param text Пояснение для ota_upload.py.
 * @param left Сколько байт запроса еще не принято.
 */
static esp_err_t reject(httpd_req_t *req, const char *status, const char *text, size_t left) {
  ESP_LOGW(TAG, "Rejected: %s", text);
  httpd_resp_set_status(req, status);
  httpd_resp_sendstr(req, text);
  uint8_t skip[256]; // Отбрасываемые данные
  const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
  if (partition != nullptr && left <= partition->size + HEADER_SIZE + 16 * 1024) {
    while (left > 0) {
      size_t length = left < sizeof(skip) ? left : sizeof(skip); // Очередная часть
      if (!receive_exact(req, skip, length))
        break;
      left -= length;
    }
  }
  return ESP_FAIL; // Соединение закрывается
}

/** @brief Готовит ключ расшифровки из пароля OTA и чисел из заголовка. */
static bool set_key(mbedtls_gcm_context *gcm, const uint8_t *header) {
  // Пустой OTA_PASSWORD тоже означает стандартный: без пароля обновление не принимается
  const char *password = OTA_PASSWORD[0] != '\0' ? OTA_PASSWORD : OTA_DEFAULT_PASSWORD;
  uint8_t key[KEY_SIZE]; // Ключ этой передачи
  // Соль - оба случайных числа подряд: байты 4..35 заголовка
  bool ok = mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const unsigned char *)password,
                                          strlen(password), header + 4, 2 * NONCE_SIZE,
                                          ITERATIONS, KEY_SIZE, key) == 0 &&
            mbedtls_gcm_setkey(gcm, MBEDTLS_CIPHER_ID_AES, key, KEY_SIZE * 8) == 0;
  mbedtls_platform_zeroize(key, sizeof(key)); // Ключ не остается в стеке (memset компилятор может выбросить)
  return ok;
}

/**
 * @brief Принимает одну запись и расшифровывает ее.
 * @param number Номер записи с нуля: из него строится вектор GCM.
 * @param length Размер прошивки в записи, байт.
 * @param cipher Буфер для принятых данных и метки.
 * @param plain Буфер для расшифрованной прошивки.
 * @return ESP_OK, ESP_ERR_TIMEOUT при обрыве, ESP_ERR_INVALID_MAC при неверной метке.
 */
static esp_err_t receive_record(httpd_req_t *req, mbedtls_gcm_context *gcm, const uint8_t *header,
                                uint32_t number, size_t length, uint8_t *cipher, uint8_t *plain) {
  if (!receive_exact(req, cipher, length + TAG_SIZE))
    return ESP_ERR_TIMEOUT;
  uint8_t iv[12] = {0}; // Вектор GCM: номер записи в последних 4 байтах
  for (int i = 0; i < 4; i++)
    iv[11 - i] = (uint8_t)(number >> (8 * i));
  if (mbedtls_gcm_auth_decrypt(gcm, length, iv, sizeof(iv), header, HEADER_SIZE, cipher + length,
                               TAG_SIZE, cipher, plain) != 0)
    return ESP_ERR_INVALID_MAC;
  return ESP_OK;
}

/**
 * @brief Записывает прошивку в свободный раздел и делает ее загрузочной.
 * Первая запись уже расшифрована и лежит в plain.
 * @param size Размер прошивки, байт.
 * @param error_text Этап ошибки для экрана.
 * @return ESP_OK, если прошивка целиком проверена.
 */
static esp_err_t write_firmware(httpd_req_t *req, mbedtls_gcm_context *gcm, const uint8_t *header,
                                const esp_partition_t *partition, size_t size, uint8_t *cipher,
                                uint8_t *plain, const char **error_text) {
  *error_text = tr(L_scr_ota_init);
  // Flash стирается по мере записи, поэтому передача идет без долгой паузы
  esp_ota_handle_t handle = 0; // Дескриптор записи прошивки
  esp_err_t err = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &handle);
  if (err != ESP_OK)
    return err;

  size_t written = 0;     // Записано байт прошивки
  uint32_t number = 0;    // Номер очередной записи
  int last_percent = -1;  // Последнее выведенное значение
  while (written < size) {
    size_t length = size - written < BLOCK_SIZE ? size - written : BLOCK_SIZE; // Байт в записи
    if (number > 0) {
      err = receive_record(req, gcm, header, number, length, cipher, plain);
      if (err != ESP_OK) {
        *error_text = tr(L_scr_ota_recv);
        esp_ota_abort(handle);
        return err;
      }
    }
    // Первая часть содержит заголовок прошивки: посторонний файл отклоняется здесь
    err = esp_ota_write(handle, plain, length);
    if (err != ESP_OK) {
      *error_text = tr(L_scr_ota_write);
      esp_ota_abort(handle);
      return err;
    }
    written += length;
    number++;
    // Экран обновляется раз в 1 %, чтобы не замедлять прием
    int percent = (int)((uint64_t)written * 100 / size);
    if (percent != last_percent) {
      update_screen_statusf("%s\n%d%%", tr(L_scr_ota_progress), percent);
      last_percent = percent;
    }
  }

  *error_text = tr(L_scr_ota_finish);
  err = esp_ota_end(handle); // Проверка контрольной суммы и SHA-256 всего образа
  web_auth_mark_flash(); // Переключение сотрет один сектор otadata, метка останется в другом
  if (err == ESP_OK)
    err = esp_ota_set_boot_partition(partition); // Следующий запуск - с новой прошивки
  return err;
}

/** @brief Выдает одноразовое число для следующей передачи. */
esp_err_t ota_get_handler(httpd_req_t *req) {
  esp_fill_random(s_nonce, sizeof(s_nonce));
  s_nonce_valid = true;
  char text[sizeof(MAGIC) + 2 * NONCE_SIZE + 1]; // "CLK1 " и 32 знака числа
  int length = snprintf(text, sizeof(text), "%s ", MAGIC); // Занято в строке
  for (size_t i = 0; i < NONCE_SIZE; i++)
    length += snprintf(text + length, sizeof(text) - length, "%02x", s_nonce[i]);
  return httpd_resp_sendstr(req, text);
}

/** @brief Принимает зашифрованную прошивку и перезагружает часы. */
esp_err_t ota_post_handler(httpd_req_t *req) {
  // Число годится только для одной попытки
  bool nonce_valid = s_nonce_valid; // Было ли выдано число для этой передачи
  s_nonce_valid = false;

  uint8_t header[HEADER_SIZE]; // Заголовок передачи
  if (req->content_len < HEADER_SIZE || !receive_exact(req, header, HEADER_SIZE)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Firmware file is empty");
    return ESP_FAIL;
  }
  size_t left = req->content_len - HEADER_SIZE; // Еще не принято байт
  // Старый ota_upload.py шлет прошивку открыто: она не принимается
  if (memcmp(header, MAGIC, 4) != 0)
    return reject(req, "400 Bad Request",
                  "Unencrypted firmware is not accepted: update ota_upload.py", left);
  if (!nonce_valid || memcmp(header + 4, s_nonce, NONCE_SIZE) != 0)
    return reject(req, "409 Conflict", "Session expired, run the upload again", left);

  // Размер прошивки из заголовка и соответствие ему длины запроса
  size_t size = ((size_t)header[36] << 24) | ((size_t)header[37] << 16) |
                ((size_t)header[38] << 8) | (size_t)header[39];
  const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr); // Свободный раздел
  if (partition == nullptr || size == 0 || size > partition->size ||
      left != size + TAG_SIZE * ((size + BLOCK_SIZE - 1) / BLOCK_SIZE))
    return reject(req, "400 Bad Request", "Wrong firmware size", left);

  // Два буфера приема, освобождаются при любом выходе из функции
  std::unique_ptr<uint8_t, decltype(&free)> cipher((uint8_t *)malloc(BLOCK_SIZE + TAG_SIZE), free);
  std::unique_ptr<uint8_t, decltype(&free)> plain((uint8_t *)malloc(BLOCK_SIZE), free);
  if (!cipher || !plain)
    return reject(req, "500 Internal Server Error", "Not enough memory", left);

  mbedtls_gcm_context gcm; // Состояние расшифровки
  mbedtls_gcm_init(&gcm);
  // Первая запись проверяется до любых действий: при неверном пароле часы
  // не стирают Flash и не прерывают работу
  size_t first = size < BLOCK_SIZE ? size : BLOCK_SIZE; // Байт в первой записи
  if (!set_key(&gcm, header)) {
    mbedtls_gcm_free(&gcm);
    return reject(req, "500 Internal Server Error", "Key setup failed", left);
  }
  esp_err_t err = receive_record(req, &gcm, header, 0, first, cipher.get(), plain.get());
  if (err != ESP_OK) {
    mbedtls_gcm_free(&gcm);
    if (err == ESP_ERR_TIMEOUT) // Связь оборвалась: дочитывать нечего
      return reject(req, "408 Request Timeout", "Connection lost", 0);
    // Метка не сошлась: пароль другой. Первая запись уже принята
    return reject(req, "401 Unauthorized", "Wrong OTA password", left - first - TAG_SIZE);
  }

  ESP_LOGI(TAG, "Update started, %u bytes", (unsigned)size);
  // Главный цикл останавливается: экран занят ходом обновления
  app_set_paused(true);
  show_status_layer();
  update_screen_statusf("%s\n0%%", tr(L_scr_ota_start));

  const char *error_text = ""; // Этап, на котором произошла ошибка
  err = write_firmware(req, &gcm, header, partition, size, cipher.get(), plain.get(), &error_text);
  mbedtls_gcm_free(&gcm);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Update complete, restarting");
    update_screen_statusf("%s\n%s", tr(L_scr_ota_done), tr(L_scr_restarting));
    httpd_resp_sendstr(req, "OK. Rebooting...");
    vTaskDelay(pdMS_TO_TICKS(1000)); // Время на доставку ответа: 1 с
    esp_restart();
  }

  // Ошибка: прежняя прошивка продолжает работать
  ESP_LOGE(TAG, "Update failed: %s", esp_err_to_name(err));
  update_screen_statusf("OTA %s\n[%s]", error_text, esp_err_to_name(err));
  httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
  vTaskDelay(pdMS_TO_TICKS(3000)); // Время, чтобы прочитать ошибку: 3 с
  if (!app_is_config_mode())
    hide_status_layer(); // В режиме настройки слой остается: его обновит главный цикл
  app_set_paused(false);
  return ESP_FAIL;
}

/** @brief Отменяет возврат к предыдущей прошивке. */
void ota_confirm_firmware() {
  esp_ota_img_states_t state; // Состояние работающей прошивки
  // Подтверждение нужно только при первом запуске после обновления
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "New firmware confirmed: %s", esp_err_to_name(err));
  }
}
