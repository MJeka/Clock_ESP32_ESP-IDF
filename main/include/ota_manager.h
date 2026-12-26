/**
 * @file ota_manager.h
 * @brief Обновление прошивки по воздуху в зашифрованном виде.
 */
#ifndef OTA_MANAGER_H
#define OTA_MANAGER_H

#include "esp_http_server.h" // Прием файла прошивки

/**
 * @brief Стандартный пароль обновления по воздуху. Действует, если в secrets.h
 * не задан OTA_PASSWORD. То же значение записано в ota_upload.py.
 */
#define OTA_DEFAULT_PASSWORD "clockota"

/**
 * @brief Обработчик GET /ota: выдает одноразовое число для шифрования передачи.
 * @param req Запрос, полученный веб-сервером.
 */
esp_err_t ota_get_handler(httpd_req_t *req);

/**
 * @brief Обработчик POST /ota: расшифровывает и записывает прошивку.
 * Тело запроса - заголовок и зашифрованные записи (формат в ota_manager.cpp).
 * @param req Запрос, полученный веб-сервером.
 * @return ESP_FAIL при ошибке, при успехе часы перезагружаются.
 */
esp_err_t ota_post_handler(httpd_req_t *req);

/**
 * @brief Подтверждает, что прошивка работает.
 * Без подтверждения загрузчик при следующем запуске вернет предыдущую версию.
 */
void ota_confirm_firmware();

#endif // OTA_MANAGER_H
