/**
 * @file app_control.h
 * @brief Обращения веб-сервера и OTA к главному циклу.
 */
#ifndef APP_CONTROL_H
#define APP_CONTROL_H

/**
 * @brief Просит главный цикл обновить погоду и ждет результата (не более 12 с).
 * HTTPS-запрос выполняет задача погоды по команде главного цикла: у веб-сервера для него мал стек.
 */
void app_request_weather_update();

/**
 * @brief Приостанавливает или возобновляет главный цикл на время обновления прошивки.
 * @param paused true - приостановить, false - возобновить.
 */
void app_set_paused(bool paused);

/** @brief Приостановлен ли главный цикл. */
bool app_is_paused();

/** @brief Выполняется ли режим настройки (точка доступа). */
bool app_is_config_mode();

#endif // APP_CONTROL_H
