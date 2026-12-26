/**
 * @file http_server.cpp
 * @brief Веб-сервер настройки устройства.
 */
#include "http_server.h"
#include "alerts.h"            // Состояние воздушной тревоги
#include "app_control.h"       // Запрос погоды у главного цикла
#include "clock_ui.h"          // Данные погоды и яркость
#include "display.h"           // Сообщения на экране и защита общих данных
#include "esp_http_server.h"   // HTTP-сервер ESP-IDF
#include "esp_log.h"           // Вывод в Serial
#include "esp_system.h"        // Перезагрузка
#include "freertos/FreeRTOS.h" // Ядро FreeRTOS
#include "freertos/task.h"     // Паузы
#include "lang.h"              // Тексты на выбранном языке
#include "ota_manager.h"       // Прием прошивки
#include "settings_manager.h"  // Настройки
#include "web_auth.h"          // Пароль страницы
#include "web_pages.h"         // Главная страница
#include "web_utils.h"         // Разбор форм
#include "wifi_manager.h"      // Поиск сетей
#include <string.h>            // strlcpy, strstr

static const char *TAG = "HTTP";          // Метка сообщений в Serial
static const size_t MAX_FORM_SIZE = 4096; // Предел тела формы: 4 КБ

/** @brief Отправляет текст на выбранном языке (UTF-8) с заданным статусом. */
static esp_err_t send_text(httpd_req_t *req, const char *status, lang_key_t key) {
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  return httpd_resp_sendstr(req, tr(key));
}

/** @brief Читает тело формы. При ошибке сам отправляет ответ. */
static bool read_form(httpd_req_t *req, std::string &body) {
  if (req->content_len > MAX_FORM_SIZE) {
    send_text(req, "400 Bad Request", L_err_form_large);
    return false;
  }
  body.resize(req->content_len); // Место под все тело сразу
  size_t received = 0; // Принято байт
  while (received < body.size()) {
    // Принято байт, 0 и меньше - соединение прервано
    int length = httpd_req_recv(req, &body[received], body.size() - received);
    if (length <= 0) {
      send_text(req, "408 Request Timeout", L_err_incomplete);
      return false;
    }
    received += (size_t)length;
  }
  return true;
}

/** @brief Перенаправляет браузер на другой адрес. */
static esp_err_t redirect(httpd_req_t *req, const char *status, const char *location) {
  httpd_resp_set_status(req, status);
  httpd_resp_set_hdr(req, "Location", location);
  return httpd_resp_send(req, nullptr, 0);
}

/** @brief Отправляет ответ и через секунду перезагружает устройство. */
static esp_err_t respond_and_restart(httpd_req_t *req, lang_key_t key) {
  send_text(req, "200 OK", key); // Ответ уходит до отключения Wi-Fi
  vTaskDelay(pdMS_TO_TICKS(1000));
  esp_restart();
  return ESP_OK;
}

/** @brief Главная страница настроек (GET /). */
static esp_err_t handle_root(httpd_req_t *req) {
  device_settings_t current; // Копия настроек: отправка страницы не задерживает часы
  {
    AppLock lock;
    current = settings;
  }
  std::string token = alerts_get_token(); // На страницу попадет только начало токена

  page_state_t state; // Состояние часов на момент запроса
  state.wmo_code = get_weather_code();
  state.last_update = get_weather_update_time();
  state.alerts = alerts_get();
  state.token_hint = token.empty() ? "" : mask_token(token);
  state.connected = wifi_is_connected();
  state.rssi = wifi_get_rssi();
  state.setup_mode = app_is_config_mode();
  state.saved = strstr(req->uri, "saved=1") != nullptr; // Адрес после сохранения: /?saved=1
  state.has_password = web_auth_is_enabled();
  state.mismatch = strstr(req->uri, "pass=mismatch") != nullptr; // Поля нового пароля не совпали

  httpd_resp_set_type(req, "text/html; charset=utf-8");
  PageWriter page(req);
  write_index_page(page, current, state);
  return page.finish();
}

/** @brief Запускает новый поиск сетей (GET /scan_trigger). */
static esp_err_t handle_scan_trigger(httpd_req_t *req) {
  wifi_scan_start();
  httpd_resp_set_type(req, "text/plain");
  return httpd_resp_sendstr(req, "OK");
}

/** @brief Состояние поиска и список сетей в JSON (GET /networks). */
static esp_err_t handle_networks(httpd_req_t *req) {
  std::string json = wifi_get_networks_json(); // Готовый ответ
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store"); // Браузер не должен брать старый список
  return httpd_resp_send(req, json.c_str(), json.size());
}

/**
 * @brief Тревога и погода в JSON для автообновления страницы (GET /status).
 * level: 0 - тревоги нет или нет данных, 1 - желтый уровень, 2 - красный.
 */
static esp_err_t handle_status(httpd_req_t *req) {
  alerts_info_t alerts = alerts_get(); // Состояние тревоги на момент запроса
  int level = 0;                       // Уровень для цвета и видимости красного блока
  if (alerts.state == ALERTS_OK && alerts.level != ALERT_NONE)
    level = alerts.level == ALERT_RED ? 2 : 1;

  std::string json = "{\"level\":" + std::to_string(level) + ",\"alert\":\"" + json_escape(alerts_describe(alerts)) +
                     "\",\"wmo\":" + std::to_string(get_weather_code()) + ",\"updated\":\"" +
                     json_escape(get_weather_update_time()) + "\",\"lang\":\"" +
                     json_escape(lang_code()) + "\"}"; // lang: открытая вкладка замечает смену языка
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store"); // Браузер не должен брать старые значения
  return httpd_resp_send(req, json.c_str(), json.size());
}

/** @brief Сохраняет имя и пароль Wi-Fi и перезагружает устройство (POST /save). */
static esp_err_t handle_save_wifi(httpd_req_t *req) {
  std::string body, ssid, password; // Тело формы, имя и пароль сети
  if (!read_form(req, body))
    return ESP_FAIL;

  // Выбор из списка на странице подставляется в это же поле
  form_get(body, "custom_ssid", ssid);
  form_get(body, "pass", password);

  // Пределы стандарта: имя 1-32 байта, пароль до 63 символов
  if (ssid.empty() || ssid.size() >= sizeof(settings.ssid) || password.size() >= sizeof(settings.password)) {
    send_text(req, "400 Bad Request", L_err_ssid);
    return ESP_FAIL;
  }
  if (!settings_save_wifi(ssid.c_str(), password.c_str())) {
    send_text(req, "500 Internal Server Error", L_err_save);
    return ESP_FAIL;
  }

  app_set_paused(true); // Отсчет режима настройки не должен перекрыть сообщение
  update_screen_statusf("%s\n%s", tr(L_scr_saved), tr(L_scr_restarting));
  return respond_and_restart(req, L_msg_rebooting);
}

/** @brief Сохраняет яркость, ночной режим, город и параметры тревоги (POST /save_settings). */
static esp_err_t handle_save_settings(httpd_req_t *req) {
  std::string body, city, token; // Тело формы, город и токен из нее
  if (!read_form(req, body))
    return ESP_FAIL;
  form_get(body, "city", city);
  city = trim(city);

  // Пустое поле токена допустимо: оно означает "без изменений"
  form_get(body, "al_token", token);
  token = trim(token);
  if (!token.empty() && !is_token_valid(token, sizeof(settings.alerts_token) - 1)) {
    send_text(req, "400 Bad Request", L_err_token);
    return ESP_FAIL;
  }

  bool location_changed = false; // Нужен ли новый запрос погоды
  bool saved;                    // Записаны ли настройки в память
  {
    AppLock lock; // Настройки читают главный цикл и опрос тревог
    // Допустимые диапазоны: яркость 0-255 (ШИМ 8 бит), часы 0-23
    settings.day_brightness = form_get_int(body, "d_br", settings.day_brightness, 0, 255);
    settings.night_brightness = form_get_int(body, "n_br", settings.night_brightness, 0, 255);
    settings.night_start_hour = form_get_int(body, "n_st", settings.night_start_hour, 0, 23);
    settings.night_end_hour = form_get_int(body, "n_en", settings.night_end_hour, 0, 23);
    // Значок тревоги: 1 - показывать, 0 - скрыть
    settings.show_alert_icon = form_get_int(body, "al_show", settings.show_alert_icon, 0, 1);
    if (!token.empty()) // Введен новый токен
      strlcpy(settings.alerts_token, token.c_str(), sizeof(settings.alerts_token));

    // Город принимается только из списка, вместе с координатами: иначе название
    // не совпадало бы с местом, для которого запрашивается погода.
    // Пустое поле - город на странице не меняли
    city_input_t place = parse_city(city); // Название и координаты
    if (place.has_coordinates) {
      // Название не длиннее поля настроек
      std::string name = utf8_truncate(place.name, sizeof(settings.city) - 1);
      location_changed = name != settings.city || place.lat != settings.lat || place.lon != settings.lon;
      strlcpy(settings.city, name.c_str(), sizeof(settings.city));
      settings.lat = place.lat;
      settings.lon = place.lon;
    }
    saved = settings_save_device();
    check_brightness(); // Новая яркость применяется сразу
  }
  if (!saved) {
    send_text(req, "500 Internal Server Error", L_err_save);
    return ESP_FAIL;
  }

  ESP_LOGI(TAG, "Device settings saved, location changed: %s", location_changed ? "yes" : "no");
  if (location_changed)
    app_request_weather_update(); // Страница откроется уже с новой погодой
  return redirect(req, "303 See Other", "/?saved=1"); // Страница покажет "сохранено"
}

/** @brief Удаляет настройки Wi-Fi (POST /reset). */
static esp_err_t handle_reset(httpd_req_t *req) {
  settings_clear_wifi();
  return respond_and_restart(req, L_msg_wifi_reset);
}

/** @brief Удаляет все настройки (POST /full_reset). */
static esp_err_t handle_full_reset(httpd_req_t *req) {
  settings_clear_all();
  return respond_and_restart(req, L_msg_full_reset);
}

/** @brief Перезагружает устройство (POST /reboot). */
static esp_err_t handle_reboot(httpd_req_t *req) { return respond_and_restart(req, L_msg_rebooting); }

/** @brief Задает, меняет или убирает (два пустых поля) пароль страницы (POST /save_password). */
static esp_err_t handle_save_password(httpd_req_t *req) {
  std::string body, password, repeat; // Тело формы, пароль и его повтор
  if (!read_form(req, body))
    return ESP_FAIL;
  form_get(body, "web_pass", password);
  form_get(body, "web_pass2", repeat);
  if (password != repeat) // Ничего не меняется, страница скажет об этом
    return redirect(req, "303 See Other", "/?pass=mismatch");
  if (password.empty()) { // Оба поля пустые: убрать пароль
    if (!web_auth_clear()) {
      send_text(req, "500 Internal Server Error", L_err_pass_remove);
      return ESP_FAIL;
    }
    return redirect(req, "303 See Other", "/?saved=1");
  }
  if (!web_auth_is_valid_password(password)) {
    send_text(req, "400 Bad Request", L_err_pass_rule);
    return ESP_FAIL;
  }
  if (!web_auth_set_password(password)) {
    send_text(req, "500 Internal Server Error", L_err_pass_save);
    return ESP_FAIL;
  }
  // Cookie с прежним ключом больше не действует: откроется страница входа
  return redirect(req, "303 See Other", "/?new=1");
}

/** @brief Убирает пароль страницы (POST /remove_password). */
static esp_err_t handle_remove_password(httpd_req_t *req) {
  if (!web_auth_clear()) {
    send_text(req, "500 Internal Server Error", L_err_pass_remove);
    return ESP_FAIL;
  }
  return redirect(req, "303 See Other", "/?saved=1");
}

/** @brief Выбирает язык веб-страницы и экрана (POST /set_language). */
static esp_err_t handle_set_language(httpd_req_t *req) {
  std::string body, code; // Тело формы и код языка
  if (!read_form(req, body))
    return ESP_FAIL;
  form_get(body, "code", code);
  lang_set(code); // Неизвестный код ничего не меняет
  return redirect(req, "303 See Other", "/");
}

/** @brief Отправляет страницу входа. */
static esp_err_t send_login_page(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store"); // Кнопка "назад" не должна показывать старую страницу
  PageWriter page(req);
  write_login_page(page, strstr(req->uri, "wrong=1") != nullptr, strstr(req->uri, "new=1") != nullptr);
  return page.finish();
}

/** @brief Проверяет пароль со страницы входа (POST /login). */
static esp_err_t handle_login(httpd_req_t *req) {
  std::string body, password; // Тело формы и введенный пароль
  if (!read_form(req, body))
    return ESP_FAIL;
  form_get(body, "pass", password);
  if (!web_auth_is_enabled() || web_auth_login(req, password))
    return redirect(req, "303 See Other", "/");
  vTaskDelay(pdMS_TO_TICKS(1000)); // Замедляет подбор пароля: 1 с на каждую ошибку
  return redirect(req, "303 See Other", "/?wrong=1");
}

/**
 * @brief Обертка обработчика: без входа он не вызывается.
 * Вместо главной страницы отправляется страница входа, на команды - переход на нее,
 * на запросы данных - ответ 401.
 * @tparam Handler Обработчик, который вызывается при разрешенном доступе.
 */
template <esp_err_t (*Handler)(httpd_req_t *)> static esp_err_t with_password(httpd_req_t *req) {
  if (web_auth_is_allowed(req))
    return Handler(req);
  if (req->method == HTTP_POST) {
    std::string body; // Тело команды читается и отбрасывается, чтобы браузер получил ответ
    if (!read_form(req, body))
      return ESP_FAIL;
    return redirect(req, "303 See Other", "/");
  }
  if (Handler == handle_root)
    return send_login_page(req);
  httpd_resp_set_status(req, "401 Unauthorized");
  return httpd_resp_sendstr(req, "Login required");
}

/**
 * @brief Неизвестный адрес: перенаправление на главную страницу.
 * В режиме настройки - по IP точки доступа (Captive Portal), в домашней сети - на "/".
 */
static esp_err_t handle_not_found(httpd_req_t *req, httpd_err_code_t) {
  return redirect(req, "302 Found", app_is_config_mode() ? "http://192.168.4.1" : "/");
}

/** @brief Запускает сервер и назначает обработчики адресов. */
bool http_server_start() {
  static httpd_handle_t server = nullptr; // Дескриптор запущенного сервера
  if (server != nullptr)
    return true; // Сервер уже работает

  // Адреса страниц: путь, метод, обработчик, дополнительные данные (не нужны).
  // Сброс и перезагрузка - только POST: простое открытие адреса их не запускает.
  // with_password: при заданном пароле страницы без него обработчик не вызывается
  static const httpd_uri_t routes[] = {
      {"/", HTTP_GET, with_password<handle_root>, nullptr},
      {"/scan_trigger", HTTP_GET, with_password<handle_scan_trigger>, nullptr},
      {"/networks", HTTP_GET, with_password<handle_networks>, nullptr},
      {"/status", HTTP_GET, with_password<handle_status>, nullptr},
      {"/save", HTTP_POST, with_password<handle_save_wifi>, nullptr},
      {"/save_settings", HTTP_POST, with_password<handle_save_settings>, nullptr},
      {"/reset", HTTP_POST, with_password<handle_reset>, nullptr},
      {"/full_reset", HTTP_POST, with_password<handle_full_reset>, nullptr},
      {"/reboot", HTTP_POST, with_password<handle_reboot>, nullptr},
      {"/save_password", HTTP_POST, with_password<handle_save_password>, nullptr},
      {"/remove_password", HTTP_POST, with_password<handle_remove_password>, nullptr},
      {"/set_language", HTTP_POST, with_password<handle_set_language>, nullptr},
      {"/login", HTTP_POST, handle_login, nullptr}, // Сам вход открыт всегда
      // Обновление защищено своим паролем OTA, пароль страницы здесь не нужен
      {"/ota", HTTP_GET, ota_get_handler, nullptr},   // Число для шифрования передачи
      {"/ota", HTTP_POST, ota_post_handler, nullptr}, // Зашифрованная прошивка
  };

  httpd_config_t config = HTTPD_DEFAULT_CONFIG(); // Порт 80 и остальные значения по умолчанию
  config.stack_size = 8192; // Стек 8 КБ: формирование страницы и вывод на экран
  config.max_uri_handlers = sizeof(routes) / sizeof(routes[0]);
  config.lru_purge_enable = true; // При нехватке соединений закрывается самое старое
  config.recv_wait_timeout = 10;  // Ожидание данных от браузера: 10 с
  config.send_wait_timeout = 10;  // Ожидание отправки: 10 с

  esp_err_t err = httpd_start(&server, &config);
  if (err != ESP_OK) {
    server = nullptr;
    ESP_LOGE(TAG, "Server start failed: %s", esp_err_to_name(err));
    return false;
  }
  // Обработчики страниц и перенаправление с неизвестных адресов
  for (const httpd_uri_t &route : routes)
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
  httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, handle_not_found);
  httpd_register_err_handler(server, HTTPD_405_METHOD_NOT_ALLOWED, handle_not_found);
  ESP_LOGI(TAG, "Server started");
  return true;
}
