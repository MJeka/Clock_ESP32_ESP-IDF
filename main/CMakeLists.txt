# Сбор файлов графического интерфейса SquareLine Studio
file(GLOB UI_SOURCES "ui/*.c")

# Регистрация основного компонента приложения
idf_component_register(
    SRCS
        "main.cpp"            # Запуск, рабочий режим и главный цикл
        "display.cpp"         # Дисплей ST7789, подсветка, LVGL, заставка
        "clock_ui.cpp"        # Время, дата, погода, индикатор сети, яркость
        "ui_weather.cpp"      # Соответствие кодов погоды и иконок
        "provider_om.cpp"     # Запрос погоды Open-Meteo
        "https_client.cpp"    # Запросы HTTPS
        "alerts.cpp"          # Опрос сервиса воздушных тревог
        "alerts_parser.cpp"   # Разбор ответов сервиса тревог
        "alert_icons.c"       # Значки тревоги
        "wifi_manager.cpp"    # Подключение к Wi-Fi, точка доступа, поиск сетей
        "dns_server.cpp"      # DNS для автоматического открытия страницы настройки
        "internet_check.cpp"  # Фоновая проверка доступности интернета
        "http_server.cpp"     # Веб-сервер и обработчики страниц
        "web_utils.cpp"       # Разбор форм и экранирование HTML
        "web_pages.cpp"       # Главная страница веб-интерфейса
        "ota_manager.cpp"     # Обновление прошивки по воздуху
        "settings_manager.cpp" # Хранение настроек в NVS
        ${UI_SOURCES}
    INCLUDE_DIRS "." "include" "ui"
    PRIV_REQUIRES
        esp_driver_gpio
        esp_driver_spi
        esp_driver_ledc
        esp_lcd
        esp_wifi
        esp_netif
        esp_event
        esp_timer
        esp_http_server
        esp_http_client
        esp-tls
        mbedtls
        lwip
        nvs_flash
        app_update
)

# Версия прошивки, вычисленная в корневом CMakeLists.txt
idf_build_get_property(APP_VERSION PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE BUILD_VERSION="${APP_VERSION}")

# Отключение предупреждения из заголовков LVGL 8.3 (GCC 14)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
