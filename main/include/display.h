/**
 * @file display.h
 * @brief Дисплей ST7789, подсветка, LVGL и служебный экран (заставка).
 */
#ifndef DISPLAY_H
#define DISPLAY_H

/**
 * @brief Настраивает подсветку, дисплей и LVGL.
 * @param brightness Начальная яркость подсветки (0-255).
 */
void display_init(int brightness);

/**
 * @brief Устанавливает яркость подсветки.
 * @param duty Заполнение ШИМ (0-255).
 */
void display_set_brightness(int duty);

/** @brief Обслуживает LVGL. Вызывается из главного цикла. */
void display_process();

/**
 * @brief Захватывает доступ к LVGL и общим данным часов.
 * Главный цикл и веб-сервер работают в разных задачах FreeRTOS, поэтому любое
 * обращение к виджетам, настройкам и данным погоды выполняется под этой защитой.
 */
void app_lock();

/** @brief Освобождает доступ, захваченный app_lock(). */
void app_unlock();

/** @brief Автоматический захват app_lock() до конца области видимости. */
class AppLock {
public:
  AppLock() { app_lock(); }    // Захват при создании объекта
  ~AppLock() { app_unlock(); } // Освобождение при выходе из блока
  // Копирование запрещено: иначе доступ освободился бы дважды
  AppLock(const AppLock &) = delete;
  AppLock &operator=(const AppLock &) = delete;
};

/** @brief Показывает черный служебный слой поверх основного экрана. */
void show_status_layer();

/** @brief Убирает служебный слой и открывает основной экран. */
void hide_status_layer();

/**
 * @brief Выводит текст на служебном слое и сразу перерисовывает экран.
 * Если слой скрыт, вызов ничего не меняет.
 * @param text Текст сообщения (UTF-8).
 */
void update_screen_status(const char *text);

/** @brief То же, что update_screen_status(), с форматированием как в printf. */
void update_screen_statusf(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif // DISPLAY_H
