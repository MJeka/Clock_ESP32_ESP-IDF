/**
 * @file internet_check.cpp
 * @brief Фоновая проверка доступности интернета.
 */
#include "internet_check.h"
#include "esp_timer.h"         // Время работы устройства
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Задачи
#include "lwip/sockets.h"      // Сокеты TCP
#include "wifi_manager.h"      // Состояние Wi-Fi
#include <atomic>              // Обмен результатом между задачами
#include <fcntl.h>             // Неблокирующий режим сокета

static const int64_t CHECK_INTERVAL_US = 30 * 1000000LL; // Интернет есть: каждые 30 с
static const int64_t RETRY_INTERVAL_US = 10 * 1000000LL; // Интернета нет: каждые 10 с
static const int CONNECT_TIMEOUT_S = 2;                  // Ожидание ответа одного сервера: 2 с
static const uint16_t CHECK_PORT = 443;                  // HTTPS: редко блокируется роутерами

static std::atomic<bool> s_available{false}; // Результат последней проверки

/** @brief Проверяет, принимает ли сервер TCP-соединение. Данные не передаются. */
static bool can_connect(const char *ip) {
  int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); // Сокет TCP, меньше 0 - ошибка
  if (sock < 0)
    return false;
  // Неблокирующий режим: время ожидания задаем сами
  fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);

  sockaddr_in address = {}; // Адрес и порт сервера
  address.sin_family = AF_INET;
  address.sin_port = htons(CHECK_PORT);
  address.sin_addr.s_addr = inet_addr(ip);

  // true, если соединение установлено сразу
  bool connected = connect(sock, (sockaddr *)&address, sizeof(address)) == 0;
  if (!connected && errno == EINPROGRESS) {
    // Соединение устанавливается: ждем, когда сокет станет доступен для записи
    fd_set writable; // Набор сокетов, ожидающих готовности к записи
    FD_ZERO(&writable);
    FD_SET(sock, &writable);
    timeval timeout = {CONNECT_TIMEOUT_S, 0}; // Предел ожидания: секунды, микросекунды
    if (select(sock + 1, nullptr, &writable, nullptr, &timeout) > 0) {
      int error = 0;                  // Итог подключения: 0 - успешно
      socklen_t size = sizeof(error); // Размер результата
      connected = getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
    }
  }
  close(sock);
  return connected;
}

/** @brief Задача проверки. К LVGL не обращается: цвет индикатора меняет главный цикл. */
static void internet_check_task(void *) {
  bool checked = false;   // Была ли проверка после подключения к Wi-Fi
  int64_t last_check = 0; // Время последней проверки, мкс

  for (;;) {
    // Пауза зависит от прошлого результата
    int64_t interval = s_available ? CHECK_INTERVAL_US : RETRY_INTERVAL_US;
    if (!wifi_is_connected()) {
      // Без Wi-Fi интернета нет; после подключения проверка выполнится сразу
      s_available = false;
      checked = false;
    } else if (!checked || esp_timer_get_time() - last_check >= interval) {
      // Адреса Cloudflare и Google: результат не зависит от работы DNS
      s_available = can_connect("1.1.1.1") || can_connect("8.8.8.8");
      last_check = esp_timer_get_time();
      checked = true;
    }
    vTaskDelay(pdMS_TO_TICKS(500)); // Пауза между опросами: 500 мс
  }
}

/** @brief Создает задачу проверки, если она еще не создана. */
void internet_check_start() {
  static bool started = false; // Защита от повторного запуска
  if (!started) // Стек 4096 байт, приоритет 1, ядро 0
    started = xTaskCreatePinnedToCore(internet_check_task, "inet_check", 4096, nullptr, 1, nullptr, 0) == pdPASS;
}

/** @brief Возвращает результат последней проверки. */
bool internet_is_available() { return s_available; }
