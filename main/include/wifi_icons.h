/**
 * @file wifi_icons.h
 * @brief Значок сети 14x11. Хранит только прозрачность, цвет задается стилем.
 */
#ifndef WIFI_ICONS_H
#define WIFI_ICONS_H

#include <lvgl.h> // Описание изображения

// Значки описаны в файле на C, поэтому из C++ нужны имена в стиле C
#ifdef __cplusplus
extern "C" {
#endif

extern const lv_img_dsc_t wifi_icon_signal; // Значок Wi-Fi
extern const lv_img_dsc_t wifi_icon_cut;    // Значок Wi-Fi с просветом под черту
extern const lv_img_dsc_t wifi_icon_slash;  // Косая черта

#ifdef __cplusplus
}
#endif

#endif // WIFI_ICONS_H
