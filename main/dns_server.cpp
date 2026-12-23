/**
 * @file dns_server.cpp
 * @brief DNS-сервер режима настройки: на любое имя отвечает адресом часов.
 */
#include "dns_server.h"
#include "esp_log.h"           // Вывод в Serial
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Задачи
#include "lwip/sockets.h"      // Сокеты UDP
#include <atomic>              // Флаг остановки
#include <string.h>            // memcpy

static const char *TAG = "DNS";      // Метка сообщений в Serial
static const int DNS_PORT = 53;      // Стандартный порт DNS
static const int HEADER_SIZE = 12;   // Заголовок DNS-сообщения, байт
static const int MAX_MESSAGE = 512;  // Предел сообщения DNS по UDP, байт
static const int ANSWER_SIZE = 16;   // Запись типа A: 2+2+2+4+2+4 байта

static std::atomic<bool> s_running{false}; // Работает ли сервер, false останавливает задачу

/**
 * @brief Превращает запрос DNS в ответ прямо в буфере.
 * @param message Буфер размером не меньше length + ANSWER_SIZE.
 * @param length Длина запроса.
 * @return Длина ответа или 0, если запрос некорректен.
 */
static int build_answer(uint8_t *message, int length) {
  // Короткое сообщение, ответ вместо запроса (бит QR) или не один вопрос
  if (length < HEADER_SIZE || (message[2] & 0x80) || message[4] != 0 || message[5] != 1)
    return 0;

  // Имя состоит из частей с байтом длины впереди и заканчивается нулем
  int pos = HEADER_SIZE;
  while (pos < length && message[pos] != 0)
    pos += message[pos] + 1;
  pos++; // Завершающий ноль
  if (pos + 4 > length)
    return 0; // Нет типа и класса запроса (по 2 байта)

  bool is_ipv4 = message[pos] == 0 && message[pos + 1] == 1; // Тип 1: запись A
  pos += 4;

  message[2] = 0x84 | (message[2] & 0x01); // Ответ, полномочный сервер, флаг RD из запроса
  message[3] = 0;                          // Без ошибок
  message[6] = 0;
  message[7] = is_ipv4 ? 1 : 0;       // Число ответов: IPv6 у точки доступа нет
  memset(&message[8], 0, 4);          // Дополнительных записей нет
  if (!is_ipv4)
    return pos; // Ответ без записей: адреса такого типа нет

  // Готовая запись с адресом часов в режиме точки доступа
  static const uint8_t answer[ANSWER_SIZE] = {
      0xC0, 0x0C,       // Ссылка на имя из вопроса (смещение 12)
      0x00, 0x01,       // Тип A
      0x00, 0x01,       // Класс IN
      0x00, 0x00, 0x00, 0x00, // Время жизни 0 с: телефон не запомнит адрес
      0x00, 0x04,       // Длина адреса
      192,  168,  4,    1}; // Адрес 192.168.4.1
  memcpy(&message[pos], answer, sizeof(answer));
  return pos + ANSWER_SIZE;
}

/** @brief Задача DNS-сервера. Завершается после dns_server_stop(). */
static void dns_task(void *) {
  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); // Сокет UDP, меньше 0 - ошибка
  sockaddr_in address = {};                            // Порт 53 на всех интерфейсах
  address.sin_family = AF_INET;
  address.sin_port = htons(DNS_PORT);
  address.sin_addr.s_addr = htonl(INADDR_ANY);

  if (sock < 0 || bind(sock, (sockaddr *)&address, sizeof(address)) != 0) {
    ESP_LOGE(TAG, "Failed to open port %d", DNS_PORT);
    s_running = false;
  } else {
    // Ожидание запроса не дольше 500 мс, чтобы вовремя заметить остановку
    timeval timeout = {0, 500 * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  }

  static uint8_t message[MAX_MESSAGE + ANSWER_SIZE]; // Запрос и место для ответа
  while (s_running) {
    sockaddr_in client;                     // Адрес отправителя запроса
    socklen_t client_size = sizeof(client); // Размер адреса
    // Длина запроса, 0 и меньше - запроса нет
    int length = recvfrom(sock, message, MAX_MESSAGE, 0, (sockaddr *)&client, &client_size);
    if (length <= 0)
      continue; // Время ожидания истекло
    int answer_length = build_answer(message, length); // 0 - отвечать не нужно
    if (answer_length > 0)
      sendto(sock, message, answer_length, 0, (sockaddr *)&client, client_size);
  }

  // Сервер остановлен: освобождаем порт и удаляем задачу
  if (sock >= 0)
    close(sock);
  vTaskDelete(nullptr);
}

/** @brief Создает задачу DNS-сервера. */
void dns_server_start() {
  if (s_running.exchange(true))
    return; // Сервер уже работает
  // Стек 3072 байта, приоритет 2
  if (xTaskCreate(dns_task, "dns_server", 3072, nullptr, 2, nullptr) != pdPASS)
    s_running = false;
}

/** @brief Просит задачу завершиться, это занимает до 500 мс. */
void dns_server_stop() { s_running = false; }
