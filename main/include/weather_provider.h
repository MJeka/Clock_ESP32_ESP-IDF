/**
 * @file weather_provider.h
 * @brief Интерфейс источника погоды.
 */
#ifndef WEATHER_PROVIDER_H
#define WEATHER_PROVIDER_H

#include "weather_types.h" // Структура погодных данных
#include <ArduinoJson.h> // Десериализация JSON-структур (обработка ответов погодного API)

/**
 * @brief Абстрактный базовый класс (интерфейс) для погодных провайдеров.
 */
class WeatherProvider {
public:
    virtual ~WeatherProvider() {} // Виртуальный деструктор: удаление через указатель на интерфейс
    
    // Метод получения актуальных данных о погоде
    virtual weather_data fetch_current(float lat, float lon) = 0;
};

#endif // WEATHER_PROVIDER_H
