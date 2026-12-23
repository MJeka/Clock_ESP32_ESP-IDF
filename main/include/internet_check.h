/**
 * @file internet_check.h
 * @brief Фоновая проверка доступности интернета.
 */
#ifndef INTERNET_CHECK_H
#define INTERNET_CHECK_H

/** @brief Запускает фоновую проверку. Повторный вызов ничего не делает. */
void internet_check_start();

/** @brief Доступен ли интернет по результату последней проверки. */
bool internet_is_available();

#endif // INTERNET_CHECK_H
