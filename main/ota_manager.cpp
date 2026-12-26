/**
 * @file ota_manager.cpp
 * @brief Обновление прошивки по воздуху.
 */
#include "lang.h"             // Тексты на выбранном языке
#include "ota_manager.h"
#include "app_control.h"       // Приостановка главного цикла
#include "display.h"           // Вывод хода обновления
#include "esp_log.h"           // Вывод в Serial
#include "esp_ota_ops.h"       // Запись прошивки
#include "esp_system.h"        // Перезагрузка
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Паузы
#include "secrets.h"           // Свой пароль OTA, если задан
#include "web_auth.h"          // Метка, сохраняющая пароль страницы
#include <memory>              // Автоматическое освобождение буфера
#include <string.h>            // strlen

static const char *TAG = "OTA";         // Метка сообщений в Serial
static const size_t BUFFER_SIZE = 4096; // Часть прошивки: размер сектора Flash, байт
static const int MAX_TIMEOUTS = 3;      // Допустимо ожиданий данных подряд

// OTA_PASSWORD из secrets.h имеет приоритет, без него действует стандартный
#ifndef OTA_PASSWORD
#define OTA_PASSWORD OTA_DEFAULT_PASSWORD
#endif

/** @brief Проверяет пароль. Время проверки не зависит от числа совпавших символов. */
static bool is_password_valid(httpd_req_t *req) {
  char password[65] = ""; // До 64 символов и завершающий ноль
  if (httpd_req_get_hdr_value_str(req, "x-ota-password", password, sizeof(password)) != ESP_OK)
    return false; // Заголовка нет или пароль слишком длинный

  // Пустой OTA_PASSWORD тоже означает стандартный: без пароля обновление не принимается
  const char *expected = OTA_PASSWORD[0] != '\0' ? OTA_PASSWORD : OTA_DEFAULT_PASSWORD;
  size_t length = strlen(expected); // Длина правильного пароля
  if (strlen(password) != length)
    return false;
  unsigned char difference = 0; // Останется 0 только при полном совпадении
  for (size_t i = 0; i < length; i++)
    difference |= (unsigned char)(password[i] ^ expected[i]);
  return difference == 0;
}

/**
 * @brief Принимает прошивку и записывает ее в свободный раздел.
 * @param req Запрос с файлом прошивки.
 * @param error_text Описание ошибки для экрана.
 * @return ESP_OK, если прошивка записана и проверена.
 */
static esp_err_t receive_firmware(httpd_req_t *req, const char **error_text) {
  *error_text = tr(L_scr_ota_init);
  // Свободный раздел: работающая прошивка остается нетронутой
  const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
  if (partition == nullptr || req->content_len > partition->size)
    return ESP_ERR_INVALID_SIZE;

  // Буфер приема, освобождается при любом выходе из функции
  std::unique_ptr<char, decltype(&free)> buffer((char *)malloc(BUFFER_SIZE), free);
  if (!buffer)
    return ESP_ERR_NO_MEM;

  // Flash стирается по мере записи, поэтому передача начинается без долгой паузы
  esp_ota_handle_t handle = 0; // Дескриптор записи прошивки
  esp_err_t err = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &handle);
  if (err != ESP_OK)
    return err;

  size_t received = 0;    // Принято байт
  int last_percent = -1;  // Последнее выведенное значение
  int timeouts = 0;       // Ожиданий данных подряд
  while (received < req->content_len) {
    size_t left = req->content_len - received; // Осталось принять байт
    // Принято байт, 0 и меньше - ошибка или истекло ожидание
    int length = httpd_req_recv(req, buffer.get(), left < BUFFER_SIZE ? left : BUFFER_SIZE);
    if (length == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < MAX_TIMEOUTS)
      continue; // Короткая пауза в сети: ждем дальше
    if (length <= 0) {
      *error_text = tr(L_scr_ota_recv);
      esp_ota_abort(handle);
      return ESP_ERR_TIMEOUT;
    }
    timeouts = 0;

    // Первая часть содержит заголовок: посторонний файл отклоняется здесь
    err = esp_ota_write(handle, buffer.get(), (size_t)length);
    if (err != ESP_OK) {
      *error_text = tr(L_scr_ota_write);
      esp_ota_abort(handle);
      return err;
    }

    received += (size_t)length;
    // Экран обновляется раз в 1 %, чтобы не замедлять прием
    int percent = (int)((uint64_t)received * 100 / req->content_len);
    if (percent != last_percent) {
      update_screen_statusf("%s\n%d%%", tr(L_scr_ota_progress), percent);
      last_percent = percent;
    }
  }

  *error_text = tr(L_scr_ota_finish);
  err = esp_ota_end(handle); // Проверка контрольной суммы
  web_auth_mark_flash(); // Переключение сотрет один сектор otadata, метка останется в другом
  if (err == ESP_OK)
    err = esp_ota_set_boot_partition(partition); // Следующий запуск - с новой прошивки
  return err;
}

/** @brief Проверяет пароль, принимает прошивку и перезагружает часы. */
esp_err_t ota_post_handler(httpd_req_t *req) {
  // Проверки до начала приема
  if (!is_password_valid(req)) {
    ESP_LOGW(TAG, "Wrong password");
    httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Wrong OTA password");
    return ESP_FAIL; // Соединение закрывается: файл принимать не нужно
  }
  if (req->content_len == 0) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Firmware file is empty");
    return ESP_FAIL;
  }

  ESP_LOGI(TAG, "Update started, %u bytes", (unsigned)req->content_len);
  // Главный цикл останавливается: экран занят ходом обновления
  app_set_paused(true);
  show_status_layer();
  update_screen_statusf("%s\n0%%", tr(L_scr_ota_start));

  const char *error_text = ""; // Этап, на котором произошла ошибка
  esp_err_t err = receive_firmware(req, &error_text);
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
