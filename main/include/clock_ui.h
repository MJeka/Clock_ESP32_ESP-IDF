/**
 * @file clock_ui.h
 * @brief Содержимое основного экрана: время, дата, погода, индикатор сети, яркость.
 */
#ifndef CLOCK_UI_H
#define CLOCK_UI_H

#include <string> // Время обновления погоды для веб-интерфейса
#include <time.h> // Структура tm

/**
 * @brief Получает местное время.
 * @return false, если время еще не синхронизировано.
 */
bool get_local_time(struct tm *timeinfo);

/**
 * @brief Обновляет время, дату и погоду на экране.
 * @param force true - сразу, false - только при смене минуты.
 */
void update_ui_elements(bool force = false);

/** @brief Применяет дневную или ночную яркость по текущему времени. */
void check_brightness();

/**
 * @brief Меняет цвет индикатора сети при изменении состояния.
 * Красный - нет Wi-Fi, желто-оранжевый - Wi-Fi есть, но нет интернета,
 * зеленый - есть и Wi-Fi, и интернет.
 */
void update_wifi_indicator();

/**
 * @brief Запрашивает погоду и обновляет данные для экрана и веб-интерфейса.
 * Выполняется несколько секунд, вызывается только из главного цикла.
 * @return true, если данные получены.
 */
bool fetch_weather();

/** @brief Код погоды (WMO) или -1, если данных еще нет. */
int get_weather_code();

/** @brief Дата и время последнего успешного обновления погоды или "---". */
std::string get_weather_update_time();

/** @brief Режим проверки: по очереди показывает все иконки погоды. */
void handle_weather_test();

#endif // CLOCK_UI_H
