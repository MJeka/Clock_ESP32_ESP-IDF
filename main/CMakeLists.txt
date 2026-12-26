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
        "wifi_icons.c"        # Значок сети
        "wifi_manager.cpp"    # Подключение к Wi-Fi, точка доступа, поиск сетей
        "dns_server.cpp"      # DNS для автоматического открытия страницы настройки
        "internet_check.cpp"  # Фоновая проверка доступности интернета
        "http_server.cpp"     # Веб-сервер и обработчики страниц
        "web_utils.cpp"       # Разбор форм и экранирование HTML
        "web_pages.cpp"       # Главная страница веб-интерфейса
        "web_auth.cpp"        # Пароль веб-интерфейса
        "ota_manager.cpp"     # Обновление прошивки по воздуху
        "settings_manager.cpp" # Хранение настроек в NVS
        ${UI_SOURCES}
    # Папки с заголовочными файлами
    INCLUDE_DIRS "." "include" "ui"
    # Компоненты ESP-IDF, которые использует прошивка
    PRIV_REQUIRES
        esp_driver_gpio   # Выводы микроконтроллера
        esp_driver_spi    # Шина SPI дисплея
        esp_driver_ledc   # ШИМ подсветки
        esp_lcd           # Драйвер ST7789
        esp_wifi          # Wi-Fi
        esp_netif         # Сетевые интерфейсы и SNTP
        esp_event         # События Wi-Fi и IP
        esp_timer         # Микросекундный таймер
        esp_http_server   # Веб-интерфейс
        esp_http_client   # Запросы погоды и тревог
        esp-tls           # Защищенные соединения
        mbedtls           # Шифрование и сертификаты
        lwip              # Сокеты TCP и UDP
        nvs_flash         # Хранение настроек
        app_update        # Запись новой прошивки
        esp_partition     # Метка прошивки по USB в разделе otadata
)

# Версия прошивки, вычисленная в корневом CMakeLists.txt
idf_build_get_property(APP_VERSION PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE BUILD_VERSION="${APP_VERSION}")

# Отключение предупреждения из заголовков LVGL 8.3 (GCC 14)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
