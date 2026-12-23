/**
 * @file alerts.h
 * @brief Воздушные тревоги alerts.in.ua для города из настроек.
 */
#ifndef ALERTS_H
#define ALERTS_H

#include "alerts_parser.h" // Уровни и виды угроз
#include <string>          // Токен

/** @brief Состояние связи с сервисом. */
enum alerts_state_t : uint8_t {
  ALERTS_OFF,       // Токен не задан
  ALERTS_NO_REGION, // Города нет в базе
  ALERTS_NO_DATA,   // Свежих данных нет
  ALERTS_REJECTED,  // Сервис не принял токен
  ALERTS_OK         // Данные актуальны
};

/** @brief Сведения о тревоге. Размер 4 байта: читаются и меняются за одну операцию. */
struct alignas(4) alerts_info_t {
  alerts_state_t state;  // Состояние связи с сервисом
  alert_level_t level;   // Уровень тревоги
  alert_threat_t threat; // Вид угрозы
};

/** @brief Запускает фоновый опрос сервиса. Повторный вызов безопасен. */
void alerts_start();

/** @brief Последние полученные сведения. */
alerts_info_t alerts_get();

/**
 * @brief Действующий токен: из веб-интерфейса, а если он не введен - из secrets.h.
 * @return Пустая строка, если токена нет.
 */
std::string alerts_get_token();

/**
 * @brief Описание состояния для веб-интерфейса.
 * @param info Сведения о тревоге.
 * @return Текст на русском языке, например "красный уровень, дроны".
 */
const char *alerts_describe(const alerts_info_t &info);

#endif // ALERTS_H
