/**
 * @file display.cpp
 * @brief Дисплей ST7789, подсветка, LVGL и служебный экран (заставка).
 */
#include "display.h"
#include "driver/ledc.h"          // Аппаратный ШИМ для подсветки
#include "driver/spi_master.h"    // Шина SPI
#include "esp_err.h"              // Проверка кодов ошибок ESP-IDF
#include "esp_heap_caps.h"        // Выделение памяти, доступной DMA
#include "esp_lcd_panel_io.h"     // Обмен с дисплеем по SPI
#include "esp_lcd_panel_ops.h"    // Общие команды панели
#include "esp_lcd_panel_vendor.h" // Драйвер ST7789
#include "esp_timer.h"            // Микросекундный таймер (тик LVGL)
#include "freertos/FreeRTOS.h"    // Ядро FreeRTOS
#include "freertos/semphr.h"      // Мьютексы
#include "lvgl.h"                 // Графическая библиотека
#include "ui.h"                   // Интерфейс SquareLine Studio (шрифт заставки)
#include <stdarg.h>               // Переменное число аргументов
#include <stdio.h>                // vsnprintf

// =============================================================================
// ПОДКЛЮЧЕНИЕ ДИСПЛЕЯ
// =============================================================================

/**
 * Дисплей подключен к штатным пинам SPI3 (VSPI): сигналы идут напрямую, без
 * задержек матрицы GPIO, через которую эти же пины работали бы на SPI2.
 */
static const spi_host_device_t LCD_HOST = SPI3_HOST;
static const int LCD_CLOCK_HZ = 40 * 1000 * 1000; // Частота SPI: 40 МГц (предел ST7789 около 62 МГц)
static const int CS_MARGIN_BITS = 2;              // Запас CS до и после передачи, тактов SPI
static const int PIN_MOSI = 23; // Данные (SDA)
static const int PIN_SCLK = 18; // Тактирование (SCL)
static const int PIN_CS = 5;    // Выбор дисплея
static const int PIN_DC = 27;   // Данные / команда
static const int PIN_RST = 33;  // Аппаратный сброс
static const int PIN_BL = 22;   // Подсветка

static const int SCREEN_WIDTH = 320;  // Ширина в альбомной ориентации, пикс.
static const int SCREEN_HEIGHT = 240; // Высота в альбомной ориентации, пикс.
static const int BUFFER_ROWS = 20;    // Строк в буфере: 320 * 20 * 2 байта = 12 800 байт

// Подсветка
static const uint32_t BL_FREQ_HZ = 5000; // Частота ШИМ: 5 кГц, мерцание незаметно
static const ledc_mode_t BL_MODE = LEDC_LOW_SPEED_MODE; // Группа каналов ШИМ
static const ledc_channel_t BL_CHANNEL = LEDC_CHANNEL_0;  // Канал ШИМ подсветки

// =============================================================================
// СОСТОЯНИЕ
// =============================================================================
static esp_lcd_panel_handle_t s_panel = nullptr; // Дескриптор панели ST7789
static lv_disp_draw_buf_t s_draw_buf;            // Описание буфера LVGL
static lv_disp_drv_t s_disp_drv;                 // Драйвер дисплея LVGL
static lv_obj_t *s_status_label = nullptr;       // Текст служебного слоя
static lv_font_t s_status_font;                   // Roboto 20 из SquareLine с запасным шрифтом
LV_FONT_DECLARE(font_extra20);                    // Буквы, которых нет в Roboto 20 (font_extra20.c)
static SemaphoreHandle_t s_mutex = nullptr;      // Защита LVGL и общих данных

/** @brief Ждет освобождения общих данных и захватывает доступ. */
void app_lock() { xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY); }

/** @brief Освобождает доступ к общим данным. */
void app_unlock() { xSemaphoreGiveRecursive(s_mutex); }

// =============================================================================
// ВЫВОД НА ДИСПЛЕЙ
// =============================================================================

/**
 * @brief Сообщает LVGL, что DMA закончил передачу буфера (вызов из прерывания).
 * @return false: переключение задач не требуется.
 */
static bool on_transfer_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  lv_disp_flush_ready(&s_disp_drv);
  return false;
}

/** @brief Отправляет готовый участок изображения LVGL на дисплей. */
static void flush_display(lv_disp_drv_t *, const lv_area_t *area, lv_color_t *colors) {
  // Дисплей ждет старший байт первым: меняем байты местами (аналог setSwapBytes)
  uint32_t count = lv_area_get_size(area); // Число пикселей участка
  uint16_t *pixels = (uint16_t *)colors; // Пиксели RGB565, по 2 байта
  for (uint32_t i = 0; i < count; i++)
    pixels[i] = __builtin_bswap16(pixels[i]);

  // Правая и нижняя границы в esp_lcd не включаются, поэтому +1
  esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, colors);
  if (err != ESP_OK)
    lv_disp_flush_ready(&s_disp_drv); // Передачи не будет: не оставляем LVGL в ожидании
}

/** @brief Настраивает ШИМ подсветки. */
static void init_backlight(int brightness) {
  // Таймер задает частоту и разрядность ШИМ
  ledc_timer_config_t timer = {};
  timer.speed_mode = BL_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT; // 8 бит: яркость 0-255
  timer.timer_num = LEDC_TIMER_0;
  timer.freq_hz = BL_FREQ_HZ;
  timer.clk_cfg = LEDC_AUTO_CLK; // Источник тактов выбирает драйвер
  ESP_ERROR_CHECK(ledc_timer_config(&timer));

  // Канал выводит сигнал таймера на ножку подсветки
  ledc_channel_config_t channel = {};
  channel.gpio_num = PIN_BL;
  channel.speed_mode = BL_MODE;
  channel.channel = BL_CHANNEL;
  channel.timer_sel = LEDC_TIMER_0;
  channel.duty = (uint32_t)brightness;
  ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

/** @brief Настраивает SPI и контроллер ST7789. */
static void init_panel() {
  // --- Шина SPI ---
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_MOSI;
  bus.miso_io_num = -1; // Чтение из дисплея не используется
  bus.sclk_io_num = PIN_SCLK;
  bus.quadwp_io_num = -1; // Линии четырехбитного режима не подключены
  bus.quadhd_io_num = -1;
  // Самая большая передача - один буфер LVGL
  bus.max_transfer_sz = SCREEN_WIDTH * BUFFER_ROWS * sizeof(lv_color_t);
  ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

  // --- Канал обмена ---
  esp_lcd_panel_io_handle_t io = nullptr; // Канал обмена с дисплеем
  esp_lcd_panel_io_spi_config_t io_config = {};
  io_config.cs_gpio_num = PIN_CS;
  io_config.dc_gpio_num = PIN_DC;
  io_config.spi_mode = 3; // Режим SPI, который TFT_eSPI использует для ST7789
  io_config.pclk_hz = LCD_CLOCK_HZ;
  // Без запаса CS опускается вместе с первым тактом: дисплей теряет бит, и
  // изображение сдвигается с искажением цветов
  io_config.cs_ena_pretrans = CS_MARGIN_BITS;
  io_config.cs_ena_posttrans = CS_MARGIN_BITS;
  io_config.trans_queue_depth = 10; // Очередь передач SPI
  io_config.on_color_trans_done = on_transfer_done; // Сообщает LVGL о завершении передачи
  io_config.lcd_cmd_bits = 8;                       // Длина команды, бит
  io_config.lcd_param_bits = 8;                     // Длина параметра, бит
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io));

  // --- Контроллер дисплея ---
  esp_lcd_panel_dev_config_t panel_config = {};
  panel_config.reset_gpio_num = PIN_RST;
  panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR; // Порядок цветов матрицы: синий, зеленый, красный
  panel_config.bits_per_pixel = 16;                       // Цвет RGB565
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &s_panel));
  ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
  vTaskDelay(pdMS_TO_TICKS(120)); // После сброса ST7789 требует до 120 мс
  ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));

  // Напряжения и гамма из TFT_eSPI: без них оттенки отличаются от Arduino-версии
  struct PanelRegister {
    uint8_t cmd;      // Регистр ST7789
    uint8_t data[14]; // Значения
    uint8_t length;   // Количество байт
  };
  static const PanelRegister tuning[] = {
      {0xB0, {0x00, 0xE0}, 2},                   // RAMCTRL: преобразование цвета 5 -> 6 бит
      {0xB2, {0x0c, 0x0c, 0x00, 0x33, 0x33}, 5}, // PORCTRL: интервалы развертки
      {0xB7, {0x35}, 1},                         // GCTRL: напряжения VGH / VGL
      {0xBB, {0x28}, 1},                         // VCOMS
      {0xC0, {0x0C}, 1},                         // LCMCTRL
      {0xC2, {0x01, 0xFF}, 2},                   // VDVVRHEN
      {0xC3, {0x10}, 1},                         // VRHS
      {0xC4, {0x20}, 1},                         // VDVSET
      {0xC6, {0x0f}, 1},                         // FRCTR2: частота кадров 60 Гц
      {0xD0, {0xa4, 0xa1}, 2},                   // PWCTRL1
      {0xE0, {0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0e, 0x12, 0x14, 0x17}, 14}, // Гамма +
      {0xE1, {0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x31, 0x54, 0x47, 0x0e, 0x1c, 0x17, 0x1b, 0x1e}, 14}, // Гамма -
  };
  for (const auto &reg : tuning)
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, reg.cmd, reg.data, reg.length));

  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, false)); // Инверсия цветов этой матрице не нужна
  // Ориентация: аналог tft.setRotation(1) - обмен осей и зеркалирование по X
  ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, true));
  ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, true, false));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
}

/** @brief Запускает дисплей, LVGL и подсветку. */
void display_init(int brightness) {
  // Рекурсивный мьютекс: функции экрана вызывают друг друга под одной защитой
  s_mutex = xSemaphoreCreateRecursiveMutex();
  ESP_ERROR_CHECK(s_mutex != nullptr ? ESP_OK : ESP_ERR_NO_MEM);

  init_panel();

  // --- LVGL: буфер отрисовки и драйвер экрана ---
  lv_init();
  size_t pixels = SCREEN_WIDTH * BUFFER_ROWS; // Размер буфера в пикселях
  // Буфер в памяти, доступной DMA: SPI читает его без участия процессора
  lv_color_t *buffer = (lv_color_t *)heap_caps_malloc(pixels * sizeof(lv_color_t), MALLOC_CAP_DMA);
  ESP_ERROR_CHECK(buffer != nullptr ? ESP_OK : ESP_ERR_NO_MEM);
  lv_disp_draw_buf_init(&s_draw_buf, buffer, nullptr, pixels);

  lv_disp_drv_init(&s_disp_drv);
  s_disp_drv.hor_res = SCREEN_WIDTH;
  s_disp_drv.ver_res = SCREEN_HEIGHT;
  s_disp_drv.flush_cb = flush_display;
  s_disp_drv.draw_buf = &s_draw_buf;
  lv_disp_drv_register(&s_disp_drv);

  // Сначала черный экран, затем подсветка: содержимое памяти дисплея не мелькнет
  show_status_layer();
  update_screen_status("");
  init_backlight(brightness);
}

/** @brief Меняет заполнение ШИМ подсветки. */
void display_set_brightness(int duty) {
  ledc_set_duty(BL_MODE, BL_CHANNEL, (uint32_t)duty);
  ledc_update_duty(BL_MODE, BL_CHANNEL);
}

/** @brief Передает LVGL прошедшее время и выполняет отрисовку. */
void display_process() {
  static int64_t last_tick_us = esp_timer_get_time(); // Время прошлого вызова, мкс
  AppLock lock;

  // Передаем LVGL прошедшее время в мс, остаток микросекунд сохраняем
  uint32_t elapsed_ms = (uint32_t)((esp_timer_get_time() - last_tick_us) / 1000);
  last_tick_us += (int64_t)elapsed_ms * 1000;
  lv_tick_inc(elapsed_ms);
  lv_timer_handler();
}

// =============================================================================
// СЛУЖЕБНЫЙ СЛОЙ
// =============================================================================

/** @brief Закрывает основной экран черным слоем с текстовой меткой. */
void show_status_layer() {
  AppLock lock;
  lv_obj_t *top_layer = lv_layer_top(); // Слой LVGL поверх всех экранов
  lv_obj_clear_flag(top_layer, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_bg_opa(top_layer, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(top_layer, lv_color_hex(0x000000), 0); // Черный фон

  // Метка создается заново, если слой уже закрывали
  if (s_status_label == nullptr) {
    s_status_label = lv_label_create(top_layer);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(0xFFFFFF), 0); // Белый текст
    // Копия шрифта в RAM: ей можно назначить запасной, не меняя файлы SquareLine
    s_status_font = ui_font_roboto20;
    s_status_font.fallback = &font_extra20;
    lv_obj_set_style_text_font(s_status_label, &s_status_font, 0);
    lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_status_label, LV_ALIGN_CENTER, 0, 0);
  }
}

/** @brief Удаляет метку, скрывает слой и перерисовывает основной экран. */
void hide_status_layer() {
  AppLock lock;
  if (s_status_label != nullptr) {
    lv_obj_del(s_status_label);
    s_status_label = nullptr;
  }
  lv_obj_t *top_layer = lv_layer_top();
  lv_obj_set_style_bg_opa(top_layer, LV_OPA_TRANSP, 0);
  lv_obj_add_flag(top_layer, LV_OBJ_FLAG_HIDDEN);
  // Полная перерисовка: под слоем могли остаться старые данные
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
}

/** @brief Меняет текст на служебном слое. */
void update_screen_status(const char *text) {
  AppLock lock;
  if (s_status_label == nullptr)
    return; // Слой скрыт
  lv_label_set_text(s_status_label, text);
  lv_refr_now(nullptr); // Перерисовка сразу, не дожидаясь главного цикла
}

/** @brief Форматирует сообщение и выводит его на служебном слое. */
void update_screen_statusf(const char *format, ...) {
  char message[256]; // Кириллица занимает по 2 байта: хватает на самое длинное сообщение
  va_list args; // Переменные аргументы, как у printf
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  update_screen_status(message);
}
