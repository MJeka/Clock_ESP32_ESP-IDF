/**
 * @file alert_icons.h
 * @brief Значки тревоги 32x32. Хранят только прозрачность, цвет задается стилем.
 */
#ifndef ALERT_ICONS_H
#define ALERT_ICONS_H

#include <lvgl.h> // Описание изображения

// Значки описаны в файле на C, поэтому из C++ нужны имена в стиле C
#ifdef __cplusplus
extern "C" {
#endif

extern const lv_img_dsc_t alert_icon_drone;   // Дрон
extern const lv_img_dsc_t alert_icon_missile; // Ракета
extern const lv_img_dsc_t alert_icon_unknown; // Нет данных от сервиса

#ifdef __cplusplus
}
#endif

#endif // ALERT_ICONS_H
