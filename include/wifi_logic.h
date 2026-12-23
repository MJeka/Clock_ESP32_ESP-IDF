#ifndef WIFI_LOGIC_H
#define WIFI_LOGIC_H

#include "cities_db.h" // Локальная база городов Украины и мира (PROGMEM)
#include "web_pages.h" // Шаблоны веб-интерфейса (HTML/CSS компоненты)
#include <Arduino.h>
#include <ArduinoOTA.h> // Протокол беспроводной прошивки (обновление кода через Wi-Fi без USB)
#include <DNSServer.h> // DNS-сервер для Captive Portal (перенаправление на страницу настроек)
#include <FS.h> // Абстрактный слой файловой системы (интерфейс доступа к Flash-памяти)
#include <Preferences.h> // Работа с NVS-памятью (энергонезависимое хранение конфигурации)
#include <WebServer.h> // Реализация HTTP-сервера (обработка GET/POST запросов веб-интерфейса)
#include <WiFi.h> // Сетевой стек 802.11 (управление радиомодулем, режимы STA и AP)
#include <lvgl.h>     // Движок графического интерфейса пользователя (UI Engine)
#include <pgmspace.h> // Макросы для размещения данных в Flash-памяти (PROGMEM)
#include <string.h> // Стандартные функции работы со строками (strlen, strcpy, strcat и т.д.)

// =============================================================================
// ВНЕШНИЕ ССЫЛКИ (EXTERN)
// =============================================================================
extern WebServer server;
extern DNSServer dnsServer;
extern Preferences preferences;
extern char ssid[33];
extern char password[64];
extern char weather_city[64];
extern float weather_lat;
extern float weather_lon;
extern int current_wmo_code;
extern String last_weather_update;
extern String apName;
extern lv_obj_t *load_label;

extern int dayBrightness;
extern int nightBrightness;
extern int nightStartHour;
extern int nightEndHour;
extern void check_brightness(struct tm *timeinfo = nullptr);
extern void fetch_weather();
extern void start_online_mode(bool register_handlers = true);
extern void update_ui_elements(bool force = false);
extern uint32_t configTimeout;
extern bool isConfigMode;
extern uint32_t configStartTime;
extern uint32_t lastDisplayUpdate;
extern uint32_t lastReconnectAttempt;
extern const uint32_t reconnectInterval;

/**
 * Предел ожидания системного времени (мс). По умолчанию getLocalTime() ждет до
 * 5000 мс, что блокирует loop(), пока время не синхронизировано.
 */
const uint32_t TIME_WAIT_MS = 10;

// =============================================================================
// ЛОГИРОВАНИЕ И ИНТЕРФЕЙС
// =============================================================================

/**
 * @brief Выводит форматированное сообщение в Serial с временной меткой.
 * @param format Строка формата (как в printf)
 */
void logInfo(const char *format, ...) {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, TIME_WAIT_MS)) {
    char timeStamp[20];
    strftime(timeStamp, sizeof(timeStamp), "%H:%M:%S", &timeinfo);
    Serial.printf("[%s] ", timeStamp);
  }
  char loc_res[128];
  va_list arg;
  va_start(arg, format);
  vsnprintf(loc_res, sizeof(loc_res), format, arg);
  va_end(arg);
  Serial.println(loc_res);
}

/**
 * @brief Обновляет текстовое сообщение на сервисном экране загрузки (LVGL).
 */
void update_screen_status(const char *txt) {
  if (load_label != nullptr) {
    lv_label_set_text(load_label, txt);
    lv_obj_invalidate(load_label);
    lv_timer_handler();
    lv_refr_now(NULL);
  }
}

// =============================================================================
// ОБНОВЛЕНИЕ ПО ВОЗДУХУ (OTA)
// =============================================================================

/**
 * @brief Активирует верхний графический слой ("занавес") для отображения
 * системных процессов. Используется при загрузке и OTA-обновлении, чтобы
 * перекрыть основной интерфейс.
 */
void show_ota_layer() {
  lv_obj_t *top_layer = lv_layer_top();

  // Делаем слой видимым и непрозрачным
  lv_obj_clear_flag(top_layer, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_bg_opa(top_layer, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(top_layer, lv_color_hex(0x000000), 0);

  // Воссоздаем текстовую метку, если она была удалена после инициализации
  if (load_label == nullptr) {
    load_label = lv_label_create(top_layer);
    lv_obj_set_style_text_color(load_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(load_label, &ui_font_roboto20, 0);
    lv_obj_set_style_text_align(load_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(load_label, LV_ALIGN_CENTER, 0, 0);
  }
}

/**
 * @brief Обновляет текстовую информацию о прогрессе на верхнем слое.
 * @param message Основное сообщение (статус)
 * @param percent Процент выполнения (0-100)
 */
void update_ota_status(const char *message, int percent) {
  if (load_label != nullptr) {
    lv_label_set_text_fmt(load_label, "%s\n%d%%", message, percent);
    lv_obj_invalidate(load_label); // Помечаем объект как требующий перерисовки
  }
  // Принудительный вызов обработчика для немедленного обновления экрана
  lv_timer_handler();
  lv_refr_now(NULL); // Принудительно отрисовываем экран ПРЯМО СЕЙЧАС
}

/**
 * @brief Настраивает параметры и обработчики событий для прошивки через Wi-Fi.
 * Обеспечивает визуализацию процесса на дисплее через верхний графический слой.
 */
void setupOTA() {
  // 1. Установка сетевого имени устройства (будет отображаться в списке портов
  // IDE)
  ArduinoOTA.setHostname(OTA_HOSTNAME);

  // 2. Установка пароля доступа (защита от несанкционированной прошивки)
  ArduinoOTA.setPassword(OTA_PASSWORD);

  // 3. Обработчик события: Начало процесса обновления
  ArduinoOTA.onStart([]() {
    String type;
    if (ArduinoOTA.getCommand() == U_FLASH)
      type = "sketch"; // Обновление программы (кода)
    else
      type = "filesystem"; // Обновление файловой системы (SPIFFS/LittleFS)

    show_ota_layer(); // Активация черного экрана заставки
    update_ota_status("Обновление...", 0);
    logInfo("OTA: Начало загрузки %s", type.c_str());
  });

  // 4. Обработчик события: Завершение прошивки
  ArduinoOTA.onEnd([]() {
    update_ota_status("Готово!\nПерезагрузка", 100);
    logInfo("OTA: Обновление успешно завершено");
  });

  // 5. Обработчик события: Визуализация прогресса (вывод % на дисплей и в
  // Serial)
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    int percent = (progress / (total / 100));
    update_ota_status("Обновление прошивки...", percent);
    Serial.printf("OTA Прогресс: %u%%\r", percent);
  });

  // 6. Обработчик события: Возникновение критической ошибки
  ArduinoOTA.onError([](ota_error_t error) {
    char err_buf[64];
    const char *err_desc = "Ошибка";

    if (error == OTA_AUTH_ERROR)
      err_desc = "Отказ в авторизации";
    else if (error == OTA_BEGIN_ERROR)
      err_desc = "Сбой инициализации";
    else if (error == OTA_CONNECT_ERROR)
      err_desc = "Сбой соединения";
    else if (error == OTA_RECEIVE_ERROR)
      err_desc = "Ошибка приема данных";
    else if (error == OTA_END_ERROR)
      err_desc = "Сбой завершения";

    snprintf(err_buf, sizeof(err_buf), "OTA %s\n[%u]", err_desc, error);
    update_ota_status(err_buf, 0);
    logInfo("OTA: %s [%u]", err_desc, error);

    // Пауза перед скрытием слоя ошибки, чтобы пользователь успел прочитать
    // текст
    delay(3000);
    lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
  });

  // 7. Запуск фоновой службы прослушивания порта OTA
  ArduinoOTA.begin();
  logInfo("OTA: Служба запущена и готова к работе");
}

// =============================================================================
// СЕРВИСНЫЕ ФУНКЦИИ WIFI
// =============================================================================

/**
 * @brief Генерирует уникальное имя точки доступа на основе MAC-адреса чипа.
 */
void generateAPName() {
  uint64_t chipId = ESP.getEfuseMac();
  uint16_t shortId = (uint16_t)(chipId >> 32);
  char buf[25];
  sprintf(buf, "ESP-CLOCK-%04X", shortId);
  apName = String(buf);
  logInfo("Static AP Name: %s", apName.c_str());
}

/**
 * @brief Вспомогательная функция для сборки HTML-списка из результатов
 * сканирования.
 * @param n Количество найденных сетей.
 */
String buildNetworkList(int n) {
  if (n <= 0)
    return "<option value=''>Сети не найдены</option>";

  String list = "";
  for (int i = 0; i < n; ++i) {
    /**
     * Формируем строку выбора: SSID и уровень сигнала в дБм.
     * Используем локальные переменные для ускорения сборки строки.
     */
    list += "<option value='" + WiFi.SSID(i) + "'>" + WiFi.SSID(i) + " (" +
            String(WiFi.RSSI(i)) + " dBm)</option>";
  }
  return list;
}

/**
 * @brief Формирует список HTML-опций на основе последнего сканирования
 * (асинхронно). Исключает блокировку основного цикла (loop).
 */
String getCachedNetworks() {
  // Проверяем текущий статус сканера
  int n = WiFi.scanComplete();

  if (n == -2) {
    /**
     * Сканирование еще не инициировано. Запускаем в фоновом режиме (async =
     * true). Это не остановит выполнение кода и часов.
     */
    WiFi.scanNetworks(true);
    return "<option>Сканирование начато...</option>";
  }

  if (n == -1) {
    // Сканирование в процессе выполнения
    return "<option>Поиск сетей (подождите)...</option>";
  }

  // Если n >= 0, значит данные в кэше готовы. Мы их отдаем, но НЕ удаляем,
  // чтобы список был доступен до ручного запроса на обновление.
  return buildNetworkList(n);
}

/**
 * @brief Старая версия для совместимости (если нужна блокирующая работа).
 */
String scanNetworks() {
  // Выполняем синхронное сканирование (блокирует loop до завершения)
  int n = WiFi.scanNetworks();
  String list = buildNetworkList(n);
  WiFi.scanDelete();
  return list;
}

// =============================================================================
// ОБРАБОТЧИКИ WEB-СЕРВЕРА
// =============================================================================

/**
 * @brief Читает целочисленный параметр запроса с проверкой значения.
 * @param name Имя параметра формы.
 * @param current Текущее значение (возвращается, если поле пустое или не число).
 * @param min_value Минимально допустимое значение.
 * @param max_value Максимально допустимое значение.
 * @return Проверенное значение в пределах [min_value, max_value].
 */
int getIntArg(const char *name, int current, int min_value, int max_value) {
  String value = server.arg(name);
  value.trim();

  char *end = nullptr; // Указатель на первый неразобранный символ
  long parsed = strtol(value.c_str(), &end, 10); // 10 - десятичная система

  // Пустая строка или посторонние символы: сохраняем текущее значение
  if (value.length() == 0 || *end != '\0')
    return current;

  return (int)constrain(parsed, (long)min_value, (long)max_value);
}

/**
 * @brief Обработчик сохранения настроек через веб-интерфейс.
 * Выполняет сохранение параметров в NVS и инициирует обновление состояния
 * системы.
 */
void handleSaveSettings() {
  if (server.hasArg("d_br")) {
    String oldCity = String(weather_city);
    preferences.begin("wifi-config", false);

    // Настройки яркости и времени
    // Допустимые диапазоны: яркость 0-255 (ШИМ 8 бит), часы 0-23
    dayBrightness = getIntArg("d_br", dayBrightness, 0, 255);
    nightBrightness = getIntArg("n_br", nightBrightness, 0, 255);
    nightStartHour = getIntArg("n_st", nightStartHour, 0, 23);
    nightEndHour = getIntArg("n_en", nightEndHour, 0, 23);

    preferences.putInt("day_br", dayBrightness);
    preferences.putInt("night_br", nightBrightness);
    preferences.putInt("n_start", nightStartHour);
    preferences.putInt("n_end", nightEndHour);

    /**
     * @section CITY_SAVE_LOGIC
     * Сохранение выбранного города. Теперь данные приходят из локальной базы,
     * поэтому дополнительная сложная валидация (проверка запятых) не требуется.
     */
    if (server.hasArg("city")) {
      String cityData = server.arg("city");
      cityData.trim();
      logInfo("RAW CITY DATA RECEIVED: '%s'", cityData.c_str());
      if (cityData.length() > 0) {
        float oldLat = weather_lat;
        float oldLon = weather_lon;

        // Парсинг формата Имя,Страна,Lat,Lon
        int firstComma = cityData.indexOf(',');
        int secondComma = cityData.indexOf(',', firstComma + 1);
        int thirdComma = cityData.indexOf(',', secondComma + 1);

        if (firstComma > 0 && secondComma > 0 && thirdComma > 0) {
          String cityName =
              cityData.substring(0, secondComma); // Сохраняем "Имя,Страна"
          String latStr = cityData.substring(secondComma + 1, thirdComma);
          String lonStr = cityData.substring(thirdComma + 1);

          weather_lat = latStr.toFloat();
          weather_lon = lonStr.toFloat();
          strlcpy(weather_city, cityName.c_str(), sizeof(weather_city));

          preferences.putString("city", cityName);
          preferences.putFloat("lat", weather_lat);
          preferences.putFloat("lon", weather_lon);
        } else {
          // Выпадающий список не использовался или формат старый
          strlcpy(weather_city, cityData.c_str(), sizeof(weather_city));
          preferences.putString("city", cityData);
          // Координаты при ручном вводе не меняем, чтобы не сбросить на 0
        }

        // Если город или координаты изменились — немедленный запрос новых
        // метеоданных
        if (oldCity != String(weather_city) || oldLat != weather_lat ||
            oldLon != weather_lon) {
          logInfo("Location changed to %s (%.4f, %.4f). Updating weather...",
                  weather_city, weather_lat, weather_lon);
          fetch_weather();
          update_ui_elements(true); // Принудительно обновляем экран
        }
      }
    }

    preferences.end();
    check_brightness(); // Обновление яркости

    logInfo("Device settings saved. City: %s", weather_city);
    server.sendHeader("Location", "/");
    server.send(303);
  }
}

/**
 * @brief Инициализация веб-обработчиков.
 * Настраивает маршруты для главной страницы, сохранения Wi-Fi и сброса
 * настроек.
 */
void setupWebHandlers() {
  /**
   * @brief Главная страница настроек.
   * Передает локальный JSON городов из PROGMEM для работы автодополнения.
   */
  server.on("/", HTTP_GET, []() {
    server.send(200, "text/html",
                getIndexPage(getCachedNetworks(), ssid, dayBrightness,
                             nightBrightness, nightStartHour, nightEndHour,
                             String(weather_city), getCitiesJson(),
                             BUILD_VERSION, current_wmo_code, last_weather_update));
  });

  /**
   * @brief Инициирует принудительное пересканирование сетей.
   * Очищает кэш и запускает новый фоновый поиск.
   */
  server.on("/scan_trigger", HTTP_GET, []() {
    WiFi.scanDelete();       // Удаление старого результата
    WiFi.scanNetworks(true); // Запуск нового асинхронного поиска
    server.send(200, "text/plain", "OK");
  });

  /**
   * @brief Сохранение учетных данных Wi-Fi.
   */
  server.on("/save", HTTP_POST, []() {
    String s = server.arg("custom_ssid");
    if (s == "")
      s = server.arg("ssid_select");
    String p = server.arg("pass");
    if (s.length() > 0) {
      preferences.begin("wifi-config", false);
      preferences.putString("ssid", s);
      preferences.putString("pass", p);
      preferences.end();
      update_screen_status("Настройки сохранены\nПерезагрузка...");
      // Ответ отправляется до отключения Wi-Fi, иначе браузер его не получит
      server.send(200, "text/html", "OK. Rebooting...");
      delay(1000);
      WiFi.disconnect(true, true);
      ESP.restart();
    }
  });

  /**
   * @brief Сброс настроек WiFi.
   */
  server.on("/reset", HTTP_GET, []() {
    preferences.begin("wifi-config", false);

    // Удаляем только ключи, отвечающие за Wi-Fi
    preferences.remove("ssid");
    preferences.remove("pass");

    // preferences.clear();
    preferences.end();
    server.send(200, "text/plain", "Reset WiFi OK");
    delay(1000);
    ESP.restart();
  });

  /**
   * @brief Полный сброс настроек устройства.
   */
  server.on("/full_reset", HTTP_GET, []() {
    preferences.begin("wifi-config", false);

    preferences.clear();
    preferences.end();
    server.send(200, "text/plain", "Full Reset OK");
    delay(1000);
    ESP.restart();
  });

  /**
   * @brief Обработка настроек яркости и выбора города.
   */
  server.on("/save_settings", HTTP_POST, handleSaveSettings);

  /**
   * @brief Возвращает статус сканирования для JS-скрипта.
   * -1: в процессе, -2: не начиналось, >=0: количество найденных сетей.
   */
  server.on("/scan_status", HTTP_GET, []() {
    server.send(200, "text/plain", String(WiFi.scanComplete()));
  });

  /**
   * @brief Принудительная перезагрузка контроллера.
   */
  server.on("/reboot", HTTP_GET, []() {
    server.send(200, "text/plain", "Rebooting...");
    delay(1000);
    ESP.restart();
  });

  /**
   * @brief Перенаправление для Captive Portal.
   */
  server.onNotFound([]() {
    server.sendHeader("Location", String("http://192.168.4.1"), true);
    server.send(302, "text/plain", "");
  });
}

// =============================================================================
// УПРАВЛЕНИЕ РЕЖИМАМИ
// =============================================================================

/**
 * @brief Запуск точки доступа и цикл обработки запросов (режим настройки).
 */
void startConfigMode() {
  /**
   * Если сеть уже настроена, включаем AP+STA: точка доступа работает, а
   * подключение к сохраненной сети повторяется в фоне (handleConfigReconnect).
   * Автопереподключение ядра отключаем, чтобы оно не мешало клиентам AP.
   */
  WiFi.setAutoReconnect(false);
  WiFi.mode(strlen(ssid) > 0 ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(apName.c_str());

  // Сразу инициируем первое сканирование, чтобы к открытию страницы был кэш
  WiFi.scanNetworks(true);

  dnsServer.start(53, "*", WiFi.softAPIP());
  server.begin();

  configStartTime = millis(); // Засекаем время старта
  lastReconnectAttempt = configStartTime; // Первая фоновая попытка через reconnectInterval
  isConfigMode = true;        // Активируем флаг режима настройки

  logInfo("Config mode initialized via AP: %s", apName.c_str());
}

/**
 * @brief Фоновое подключение к сохраненной сети в режиме настройки.
 * Нужно, если роутер загружается дольше часов (например, после отключения света).
 * Пока к точке доступа подключен клиент, попытки не выполняются: они меняют
 * радиоканал и могут прервать настройку.
 */
void handleConfigReconnect() {
  static bool attemptActive = false; // Флаг незавершенной попытки подключения

  // Сеть не настроена - подключаться не к чему
  if (strlen(ssid) == 0)
    return;

  bool hasClients = WiFi.softAPgetStationNum() > 0;

  if (WiFi.status() == WL_CONNECTED) {
    // Сеть появилась: закрываем точку доступа и запускаем рабочий режим без перезагрузки
    if (!hasClients) {
      logInfo("Saved WiFi is available. Leaving config mode");
      attemptActive = false;
      isConfigMode = false;
      dnsServer.stop();
      WiFi.softAPdisconnect(true); // true - выключить интерфейс точки доступа
      WiFi.setAutoReconnect(true);
      start_online_mode(false); // Обработчики уже зарегистрированы при запуске AP
    }
    return;
  }

  if (hasClients) {
    // Клиент открыл настройку: прерываем начатую попытку
    if (attemptActive) {
      WiFi.disconnect();
      attemptActive = false;
    }
    return;
  }

  // Неблокирующий повтор по таймеру
  if (millis() - lastReconnectAttempt >= reconnectInterval) {
    logInfo("Config mode: trying saved WiFi %s", ssid);
    WiFi.begin(ssid, password);
    attemptActive = true;
    lastReconnectAttempt = millis();
  }
}

/**
 * @brief Обработка логики конфигурирования и таймера перезагрузки.
 */
void handleConfigMode() {
  if (!isConfigMode)
    return; // Если мы не в режиме настройки — выходим

  uint32_t currentMillis = millis();
  uint32_t elapsed = currentMillis - configStartTime;

  // Проверка таймаута
  if (elapsed >= configTimeout) {
    logInfo("Timeout. Restarting...");
    update_screen_status("Время вышло!\nПерезагрузка...");
    delay(2000);
    ESP.restart();
  }

  // Обновление экрана раз в секунду
  if (currentMillis - lastDisplayUpdate >= 1000) {
    lastDisplayUpdate = currentMillis;

    uint32_t remaining = (configTimeout - elapsed) / 1000;
    uint32_t m = remaining / 60;
    uint32_t s = remaining % 60;

    char msg[128];
    snprintf(
        msg, sizeof(msg),
        "НАСТРОЙКА\nСеть: %s\nIP: 192.168.4.1\n\nПерезагрузка через\n%u:%02u",
        apName.c_str(), m, s);
    update_screen_status(msg);
  }

  // Фоновые попытки подключения к сохраненной сети
  handleConfigReconnect();
  if (!isConfigMode)
    return; // Режим настройки завершен: сеть найдена

  // 3. Обслуживание сетевых сервисов
  dnsServer.processNextRequest();
  server.handleClient();
}

#endif // WIFI_LOGIC_H