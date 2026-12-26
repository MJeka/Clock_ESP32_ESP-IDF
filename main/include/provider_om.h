/**
 * @file provider_om.h
 * @brief Источник погоды Open-Meteo.
 */
#ifndef PROVIDER_OM_H
#define PROVIDER_OM_H

#include "weather_provider.h" // Интерфейс погодного провайдера

/**
 * @brief Класс адаптера для сервиса Open-Meteo.
 */
class ProviderOM : public WeatherProvider {
public:
    /** @brief Запрашивает текущую погоду. @param lat Широта. @param lon Долгота. */
    weather_data fetch_current(float lat, float lon) override;
};

#endif // PROVIDER_OM_H
