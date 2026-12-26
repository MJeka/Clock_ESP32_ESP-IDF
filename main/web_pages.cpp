/**
 * @file web_pages.cpp
 * @brief Главная страница веб-интерфейса.
 */
#include "web_pages.h"
#include "cities_db.h" // Локальная база городов
#include "web_utils.h" // Экранирование HTML
#include <stdio.h>     // snprintf
#include <string.h>    // strlen

static const size_t CHUNK_SIZE = 1024; // Размер части страницы, байт

/** @brief Добавляет текст к странице, заполненная часть отправляется. */
PageWriter &PageWriter::operator+=(const char *text) {
  size_t length = strlen(text); // Длина добавляемого текста, байт
  // Текст не помещается: сначала отправляем накопленное
  if (buffer.size() + length > CHUNK_SIZE)
    flush();
  if (length > CHUNK_SIZE)
    send(text, length); // Большой блок (стили) отправляется прямо из Flash
  else
    buffer.append(text, length);
  return *this;
}

/** @brief Отправляет накопленную часть и очищает буфер. */
void PageWriter::flush() {
  if (!buffer.empty())
    send(buffer.data(), buffer.size());
  buffer.clear();
}

/** @brief Отправляет данные браузеру одной частью. */
void PageWriter::send(const char *data, size_t length) {
  // После первой ошибки (браузер закрыл соединение) отправку прекращаем
  if (result == ESP_OK)
    result = httpd_resp_send_chunk(request, data, (ssize_t)length);
}

/** @brief Отправляет остаток страницы и завершает ответ. */
esp_err_t PageWriter::finish() {
  flush();
  if (result == ESP_OK)
    result = httpd_resp_send_chunk(request, nullptr, 0); // Пустая часть завершает ответ
  return result;
}

/**
 * @brief CSS-стили веб-интерфейса: темная тема и карточки разделов.
 * На узком экране блоки идут друг под другом, на широком - в две колонки.
 * Системные выпадающие списки не используются: на разных устройствах они выглядят по-разному.
 */
static const char WEB_STYLE[] = R"=====(
<style>
  /* Основные параметры страницы. color-scheme: системные элементы тоже темные */
  :root { color-scheme: dark; }
  * { box-sizing: border-box; }
  body { margin: 0; padding: 16px 12px; background: #141414; color: #eee; font: 15px sans-serif; }
  .wrap { max-width: 390px; margin: 0 auto; }
  [hidden] { display: none !important; }

  /* Карточки разделов и сообщения */
  .c { background: #232323; border: 1px solid #383838; border-radius: 14px; padding: 16px; margin-bottom: 12px; }
  h3 { margin: 0 0 12px; font-size: 17px; }
  .red { background: #4a1518; border-color: #b3323b; }
  .yellow { background: #46380f; border-color: #b8962b; }
  .ok { background: #153b22; border: 1px solid #28a745; border-radius: 9px; padding: 11px; text-align: center; margin-bottom: 12px; }
  .row { display: flex; justify-content: space-between; align-items: center; gap: 10px; }
  .m { color: #999; font-size: 13px; }
  .hint { color: #888; font-size: 12px; margin-top: 5px; }
  .warn { color: #ffb347; }

  /* Поля ввода и подписи. 16px - чтобы телефон не увеличивал страницу при наборе */
  label { display: block; color: #aaa; font-size: 13px; margin-top: 14px; }
  .f { width: 100%; background: #303030; color: #fff; border: 0; border-radius: 9px; padding: 12px; margin-top: 6px; font-size: 16px; }
  input[type=range] { width: 100%; accent-color: #3b8cff; margin: 8px 0 0; }

  /* Кнопки */
  button { font: inherit; color: #fff; cursor: pointer; }
  .btn { width: 100%; background: #28a745; border: 0; border-radius: 9px; padding: 14px; font-weight: bold; margin-bottom: 12px; }
  .blue { background: #3b8cff; margin: 16px 0 0; }
  .btn:disabled { opacity: 0.6; }
  .b2 { width: 100%; background: none; border: 1px solid #555; border-radius: 9px; padding: 13px; font-weight: bold; margin-top: 10px; }
  .orange { background: #b8620f; border: 0; }
  .danger { color: #ff8b8b; border-color: #8c3a3a; }
  .danger.full { color: #ff5a5a; border-color: #dc3545; }
  .a { background: none; border: 0; color: #6aa9ff; padding: 0; }

  /* Переключатель: сам флажок прозрачный, рисуется соседний элемент */
  .sw-row { margin: 0; color: #eee; font-size: 15px; cursor: pointer; }
  .sw-row input { position: absolute; opacity: 0; }
  .sw { width: 46px; height: 26px; border-radius: 13px; background: #555; position: relative; flex: none; }
  .sw:after { content: ''; position: absolute; width: 22px; height: 22px; border-radius: 11px; background: #fff; left: 2px; top: 2px; transition: left 0.15s; }
  input:checked + .sw { background: #28a745; }
  input:checked + .sw:after { left: 22px; }
  input:focus-visible + .sw { outline: 2px solid #6aa9ff; }

  /* Свои списки: города и сети */
  .list { background: #303030; border-radius: 9px; margin-top: 6px; overflow: hidden; }
  .list:empty { display: none; }
  .item { display: flex; align-items: center; gap: 10px; width: 100%; text-align: left; background: none; border: 0; border-top: 1px solid #3a3a3a; padding: 11px 12px; }
  .item:first-child { border-top: 0; }
  .item b { flex: 1; font-weight: normal; overflow: hidden; text-overflow: ellipsis; }
  .item.sel { background: #173a63; }

  /* Выбор часа ночного режима: кнопка и сетка 6 x 4 */
  .hours { display: grid; grid-template-columns: repeat(6, 1fr); gap: 4px; margin-top: 6px; }
  .hours button { background: #303030; border: 0; border-radius: 7px; padding: 9px 0; }
  .hours button.sel { background: #3b8cff; }
  .half { flex: 1; text-align: left; }

  /* Сворачиваемые разделы */
  summary { display: flex; justify-content: space-between; font-weight: bold; cursor: pointer; list-style: none; }
  summary::-webkit-details-marker { display: none; }
  summary:after { content: '\203A'; }
  details[open] summary:after { content: '\2304'; }

  /* Широкий экран: две колонки, карточки не разрываются */
  @media (min-width: 800px) {
    .wrap { max-width: 796px; columns: 2; column-gap: 16px; }
    .c, .ok, .btn { break-inside: avoid; }
  }
</style>
)=====";

/**
 * @brief Скрипт страницы. Перед ним объявляются: cities - база городов,
 * connected - подключены ли часы к домашней сети.
 * Названия сетей и городов выводятся только через textContent: разметка в них не выполняется.
 */
static const char WEB_SCRIPT[] = R"=====(
  const $ = id => document.getElementById(id);

  /* Создает элемент с классом и текстом */
  function el(tag, cls, text) {
    const e = document.createElement(tag);
    e.className = cls || '';
    if (text !== undefined) e.textContent = text;
    return e;
  }

  /* --- Город: поиск по базе на трех языках --- */
  function searchCity() {
    const q = $('cityInput').value.trim().toLowerCase();
    const list = $('cityList');
    list.textContent = '';
    $('cityValue').value = '';  /* Пока город не выбран из списка, он не меняется */
    $('cityHint').classList.toggle('warn', q !== '');
    if (q.length < 2) return;
    cities.filter(c => [c.ru, c.ua, c.en].some(n => n.toLowerCase().includes(q))).slice(0, 8).forEach(c => {
      /* Латиница - английское название, иначе украинское или русское, смотря что совпало */
      const name = /[a-z]/.test(q) ? c.en : c.ua.toLowerCase().includes(q) ? c.ua : c.ru;
      const b = el('button', 'item');
      b.type = 'button';
      b.append(el('b', '', name), el('span', 'm', c.c));
      b.onclick = () => {
        $('cityInput').value = name;
        $('cityValue').value = [name, c.c, c.lat, c.lon].join(',');  /* Название, страна, координаты */
        $('cityHint').classList.remove('warn');
        list.textContent = '';
      };
      list.append(b);
    });
  }

  /* Не дает сохранить набранный, но не выбранный город */
  function checkForm() {
    if (!$('cityHint').classList.contains('warn')) return true;
    $('cityInput').focus();
    alert('Выберите город из списка под полем (или очистите поле, чтобы оставить прежний)');
    return false;
  }

  /* --- Яркость: в часы уходит 0-255, на странице проценты --- */
  function showPercent(input) {
    $(input.name + '_p').textContent = Math.round(input.value * 100 / 255) + '%';
  }

  /* --- Часы ночного режима: кнопка открывает сетку 0..23 --- */
  function hourText(h) { return String(h).padStart(2, '0') + ':00'; }
  function pickHour(name) {
    const grid = $('hours');
    if (!grid.hidden && grid.dataset.name === name) { grid.hidden = true; return; }  /* Повторное нажатие */
    grid.dataset.name = name;
    grid.textContent = '';
    for (let h = 0; h < 24; h++) {
      const b = el('button', +$(name).value === h ? 'sel' : '', h);
      b.type = 'button';
      b.onclick = () => { $(name).value = h; $(name + '_t').textContent = hourText(h); grid.hidden = true; };
      grid.append(b);
    }
    grid.hidden = false;
  }

  /* --- Тревога: выключенный переключатель прячет красный блок и поле токена --- */
  let alertLevel = +$('alertBanner').dataset.level;  /* 0 - нет, 1 - желтый, 2 - красный */

  /* Красный блок виден, если тревога объявлена и переключатель включен */
  function showBanner() {
    const banner = $('alertBanner');
    banner.className = 'c ' + (alertLevel === 2 ? 'red' : 'yellow');
    banner.hidden = !alertLevel || !document.querySelector('input[type=checkbox][name=al_show]').checked;
  }

  function toggleAlert(on) {
    $('tokenBlock').hidden = !on;
    showBanner();
  }

  /* Пишет внизу, в "Обновлено", когда страница получила свежие данные (часы браузера) */
  function showPageTime() {
    const now = new Date();
    const two = n => String(n).padStart(2, '0');  /* Две цифры: 7 -> "07" */
    $('updated').textContent = two(now.getDate()) + '.' + two(now.getMonth() + 1) + '.' + now.getFullYear() + ' ' +
      two(now.getHours()) + ':' + two(now.getMinutes()) + ':' + two(now.getSeconds());  /* ДД.ММ.ГГГГ ЧЧ:ММ:СС */
  }
  showPageTime();  /* Только что открытая страница свежая */

  /* --- Автообновление тревоги и погоды ---
     Меняется только текст и видимость блоков: поля формы не трогаются */
  function updateStatus() {
    fetch('/status', { cache: 'no-store' }).then(r => {
      if (r.status === 401) location.reload();  /* Нужно войти заново: появится страница входа */
      return r.ok ? r.json() : Promise.reject();
    }).then(d => {
      alertLevel = d.level;
      $('alertText').textContent = d.alert;
      $('alertLine').textContent = d.alert;
      showBanner();
      $('wmo').textContent = d.wmo;
      showPageTime();  /* Только после удачного ответа: без связи время не меняется */
      const time = d.updated.split(' ')[1];  /* Из "ДД.ММ.ГГГГ ЧЧ:ММ:СС" */
      $('weatherLine').hidden = !time;
      $('weatherTime').textContent = time ? time.slice(0, 5) : '';
    }).catch(() => {});  /* Часы не ответили: остаются прежние значения, повторим позже */
  }

  /* Раз в 30 с, пока вкладка видна, и сразу при возвращении на нее */
  setInterval(() => { if (!document.hidden) updateStatus(); }, 30000);
  document.addEventListener('visibilitychange', () => { if (!document.hidden) updateStatus(); });

  /* --- Пароль страницы: два поля должны совпадать, два пустых - убрать пароль --- */
  function checkPassword(hasPassword) {
    const first = $('webPass').value;
    if (first !== $('webPass2').value) { alert('Пароли не совпадают, ничего не изменено'); return false; }
    if (first !== '') return true;
    if (hasPassword) return confirm('Убрать пароль со страницы?');
    alert('Введите новый пароль в оба поля');
    return false;
  }

  /* --- Пароль Wi-Fi --- */
  function togglePass() {
    const p = $('pass'), show = p.type === 'password';
    p.type = show ? 'text' : 'password';
    $('eye').textContent = show ? 'скрыть' : 'показать';
  }

  /* --- Список сетей --- */
  const current = $('ssid').value;  /* Сеть, сохраненная в часах */

  /* Четыре полоски сигнала */
  function bars(rssi) {
    const n = rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -80 ? 2 : 1;
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', 18);
    svg.setAttribute('height', 14);
    for (let i = 0; i < 4; i++) {
      const r = document.createElementNS(ns, 'rect');
      const a = { x: i * 5, y: 10 - i * 3, width: 3, height: 4 + i * 3, fill: i < n ? '#eee' : '#555' };
      for (const k in a) r.setAttribute(k, a[k]);
      svg.append(r);
    }
    return svg;
  }

  /* Рисует список найденных сетей: сигнал, имя, отметки "подключено" и "с паролем".
     Нажатие на сеть подставляет ее имя в поле формы */
  function drawNetworks(data) {
    const list = $('netList');
    list.textContent = '';
    data.list.forEach(net => {
      const b = el('button', 'item' + (net.s === $('ssid').value ? ' sel' : ''));
      b.type = 'button';
      b.title = net.r + ' dBm';
      b.append(bars(net.r), el('b', '', net.s));
      if (connected && net.s === current) b.append(el('span', 'm', 'подключено ✓'));
      if (net.l) b.append(el('span', 'm', '🔒'));
      b.onclick = () => {
        $('ssid').value = net.s;
        list.querySelectorAll('.sel').forEach(x => x.classList.remove('sel'));
        b.classList.add('sel');
        $('pass').focus();
      };
      list.append(b);
    });
    $('netInfo').textContent = data.status > 0 ? 'Найдено сетей: ' + data.list.length : 'Сети не найдены';
  }

  /* Опрашивает часы, пока поиск не закончится (не дольше 20 попыток) */
  function loadNetworks(tries) {
    $('netInfo').textContent = 'Поиск сетей...';
    fetch('/networks').then(r => r.json()).then(data => {
      if (data.status >= 0) drawNetworks(data);
      else if (tries < 20) setTimeout(() => loadNetworks(tries + 1), 1500);
      else $('netInfo').textContent = 'Поиск не завершился, нажмите «Обновить»';
    }).catch(() => { $('netInfo').textContent = 'Часы не отвечают, нажмите «Обновить»'; });
  }

  /* Новый поиск без перезагрузки страницы: введенные значения остаются */
  function refreshNetworks() {
    $('netInfo').textContent = 'Поиск сетей...';
    $('netList').textContent = '';
    fetch('/scan_trigger').then(() => loadNetworks(0))
      .catch(() => { $('netInfo').textContent = 'Часы не отвечают'; });
  }

  /* Убираем ?saved=1 из адреса: при обновлении страницы сообщение не повторится */
  if (location.search) history.replaceState(null, '', '/');
  loadNetworks(0);
)=====";

/** @brief Ползунок яркости с подписью в процентах. */
static void write_slider(PageWriter &s, const char *title, const char *name, int value) {
  std::string percent = std::to_string((value * 100 + 127) / 255) + "%"; // 127 - округление к ближайшему
  s += std::string("<label class='row'><span>") + title + "</span><span id='" + name + "_p'>" + percent + "</span></label>";
  s += std::string("<input type='range' name='") + name + "' min='0' max='255' value='" + std::to_string(value) +
       "' oninput='showPercent(this)'>";
}

/** @brief Кнопка выбора часа и скрытое поле с его значением. */
static void write_hour(PageWriter &s, const char *prefix, const char *name, int hour) {
  char text[8]; // "ЧЧ:00" и завершающий ноль
  snprintf(text, sizeof(text), "%02d:00", hour % 24);
  s += std::string("<input type='hidden' name='") + name + "' id='" + name + "' value='" + std::to_string(hour) + "'>";
  s += std::string("<button type='button' class='f half' onclick='pickHour(\"") + name + "\")'>" + prefix +
       " <span id='" + name + "_t'>" + text + "</span></button>";
}

/** @brief Кнопка обслуживания: своя форма POST с подтверждением. */
static void write_action(PageWriter &s, const char *path, const char *css, const char *title, const char *question) {
  s += std::string("<form action='") + path + "' method='POST' onsubmit='return confirm(\"" + question + "\")'>";
  s += std::string("<button class='b2 ") + css + "'>" + title + "</button></form>";
}

/** @brief Формирует страницу по частям: состояние, настройки, Wi-Fi, обслуживание, сведения и скрипт. */
void write_index_page(PageWriter &s, const device_settings_t &settings, const page_state_t &state) {
  const bool show_alert = settings.show_alert_icon != 0; // Положение переключателя тревоги
  // Город хранится как "Название,Страна", на странице показывается только название
  const std::string city_name = std::string(settings.city).substr(0, std::string(settings.city).find(','));
  const char *alert_text = alerts_describe(state.alerts); // Состояние тревоги словами

  // --- ЗАГОЛОВОК СТРАНИЦЫ ---
  // Кодировка, значок вкладки, масштаб для телефона и стили
  s += "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'><title>Часы</title>";
  s += "<link rel='icon' href='data:image/svg+xml,<svg "
       "xmlns=%22http://www.w3.org/2000/svg%22 viewBox=%220 0 100 100%22><text "
       "y=%22.9em%22 font-size=%2290%22>🕔</text></svg>'>";
  s += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  s += WEB_STYLE;
  s += "</head><body><div class='wrap'>";

  // --- СООБЩЕНИЕ О СОХРАНЕНИИ ---
  if (state.saved)
    s += "<div class='ok'>✓ Настройки сохранены</div>";
  if (state.mismatch)
    s += "<div class='c red'>Пароли не совпали, пароль не изменен</div>";

  // --- АКТИВНАЯ ТРЕВОГА ---
  // Блок выводится всегда и скрыт, пока тревоги нет или значок выключен.
  // data-level: 0 - нет, 1 - желтый, 2 - красный (дальше его обновляет скрипт)
  const int level = state.alerts.state == ALERTS_OK ? (state.alerts.level == ALERT_NONE ? 0 : state.alerts.level == ALERT_RED ? 2 : 1) : 0;
  s += std::string("<div id='alertBanner' data-level='") + std::to_string(level) + "' class='c " +
       (level == 2 ? "red" : "yellow") + "'" + (level && show_alert ? "" : " hidden") +
       "><b>Воздушная тревога</b><div id='alertText'>" + alert_text + "</div></div>";

  // --- КРАТКОЕ СОСТОЯНИЕ ---
  s += "<div class='c'><div class='row'><b>" + html_escape(city_name) + "</b><span class='m'>";
  if (state.connected) {
    const char *quality = state.rssi > -55 ? "отличный" : state.rssi > -67 ? "хороший" : state.rssi > -80 ? "средний" : "слабый";
    s += html_escape(settings.ssid) + " · сигнал " + quality;
  } else {
    s += "Wi-Fi не подключен";
  }
  s += "</span></div>";
  // Из даты "ДД.ММ.ГГГГ ЧЧ:ММ:СС" берутся часы и минуты. Без пробела - данных еще не было, строка скрыта
  size_t space = state.last_update.find(' ');
  const bool has_time = space != std::string::npos; // Погода получена хотя бы раз
  s += std::string("<div class='m' style='margin-top:6px' id='weatherLine'") + (has_time ? "" : " hidden") +
       ">Погода обновлена в <span id='weatherTime'>" + (has_time ? state.last_update.substr(space + 1, 5) : "") +
       "</span></div></div>";

  // --- НАСТРОЙКИ ЧАСОВ ---
  s += "<form action='/save_settings' method='POST' onsubmit='return checkForm()'>";
  s += "<div class='c'><h3>Часы</h3><label style='margin:0'>Город</label>";
  // Видимое поле служит для поиска, в часы уходит скрытое поле city с координатами
  s += "<input class='f' id='cityInput' autocomplete='off' placeholder='Начните вводить название' "
       "oninput='searchCity()' value='" + html_escape(city_name) + "'>";
  s += "<input type='hidden' name='city' id='cityValue'><div class='list' id='cityList'></div>";
  s += "<div class='hint' id='cityHint'>Город выбирается только из списка</div>";

  // Яркость днем и ночью
  write_slider(s, "Яркость днём", "d_br", settings.day_brightness);
  write_slider(s, "Яркость ночью", "n_br", settings.night_brightness);

  // Начало и конец ночного режима
  s += "<label>Ночной режим</label><div class='row'>";
  write_hour(s, "с", "n_st", settings.night_start_hour);
  write_hour(s, "до", "n_en", settings.night_end_hour);
  s += "</div><div class='hours' id='hours' hidden></div></div>";

  // --- ВОЗДУШНАЯ ТРЕВОГА ---
  s += "<div class='c'><h3>Воздушная тревога</h3><label class='row sw-row'><span>Значок на экране</span>";
  // Снятый флажок браузер не передает, поэтому следом идет скрытое al_show=0.
  // Часы берут первое значение: 1 при включенном флажке, иначе 0
  s += std::string("<input type='checkbox' name='al_show' value='1' onchange='toggleAlert(this.checked)'") +
       (show_alert ? " checked" : "") + "><span class='sw'></span></label><input type='hidden' name='al_show' value='0'>";
  // Сам токен на страницу не передается, пустое поле оставляет прежний
  s += std::string("<div id='tokenBlock'") + (show_alert ? "" : " hidden") + "><label>Токен alerts.in.ua</label>";
  s += "<input class='f' type='password' name='al_token' maxlength='128' autocomplete='new-password' placeholder='" +
       (state.token_hint.empty() ? std::string("Не задан") : html_escape(state.token_hint) + " (пусто = не менять)") + "'>";
  s += "</div></div><button class='btn'>СОХРАНИТЬ</button></form>";

  // --- WI-FI ---
  // В режиме настройки раздел открыт сразу: ради него страницу и открыли
  s += std::string("<details class='c'") + (state.setup_mode ? " open" : "") + "><summary>Wi-Fi";
  if (state.connected)
    s += ": " + html_escape(settings.ssid);
  s += "</summary><div class='row' style='margin-top:12px'><span class='m' id='netInfo'></span>"
       "<button type='button' class='a' onclick='refreshNetworks()'>⟳ Обновить</button></div>";
  s += "<div class='list' id='netList'></div>";
  s += "<form action='/save' method='POST'><label>Имя сети (выберите выше или введите)</label>";
  s += "<input class='f' name='custom_ssid' id='ssid' maxlength='32' required placeholder='Имя сети (SSID)' value='" +
       html_escape(settings.ssid) + "'>";
  s += "<label>Пароль</label><div class='row'><input class='f' type='password' name='pass' id='pass' maxlength='63' "
       "placeholder='Пароль'><button type='button' class='a' id='eye' onclick='togglePass()'>показать</button></div>";
  s += "<button class='btn blue'>ПОДКЛЮЧИТЬ</button>";
  s += "<div class='hint'>Часы перезагрузятся и подключатся к выбранной сети</div></form></details>";

  // --- ПАРОЛЬ СТРАНИЦЫ ---
  s += std::string("<details class='c'><summary>Пароль страницы: ") + (state.has_password ? "задан" : "нет") + "</summary>";
  s += std::string("<form action='/save_password' method='POST' onsubmit='return checkPassword(") +
       (state.has_password ? "true" : "false") + ")'>";
  s += "<label>Новый пароль (4–32 символа: латиница, цифры, знаки)</label>"
       "<input class='f' type='password' name='web_pass' id='webPass' minlength='4' maxlength='32' "
       "pattern='[ -~]+' autocomplete='new-password'>";
  s += "<label>Повторите пароль</label>"
       "<input class='f' type='password' id='webPass2' name='web_pass2' maxlength='32' autocomplete='new-password'>";
  s += std::string("<button class='btn blue'>") + (state.has_password ? "СМЕНИТЬ ПАРОЛЬ" : "ЗАДАТЬ ПАРОЛЬ") + "</button>";
  s += std::string("<div class='hint'>") + (state.has_password ? "Чтобы убрать пароль, сохраните оба поля пустыми. " : "") +
       "Пароль сбрасывается после прошивки часов по USB</div></form>";
  if (state.has_password)
    write_action(s, "/remove_password", "danger", "Убрать пароль", "Убрать пароль со страницы?");
  s += "</details>";

  // --- ОБСЛУЖИВАНИЕ ---
  s += "<details class='c'><summary>Обслуживание</summary>";
  write_action(s, "/reboot", "orange", "ПЕРЕЗАГРУЗИТЬ ЧАСЫ", "Перезагрузить часы?");
  write_action(s, "/reset", "danger", "Сбросить Wi-Fi", "Сбросить настройки Wi-Fi?");
  write_action(s, "/full_reset", "danger full", "Полный сброс (заводские настройки)",
               "ВНИМАНИЕ! Это удалит ВСЕ настройки (Wi-Fi, город, яркость, токен). Продолжить?");
  s += "</details>";

  // --- СЛУЖЕБНАЯ ИНФОРМАЦИЯ (нужна для отладки) ---
  s += "<div class='c'><h3>Служебная информация</h3><div class='m' style='line-height:1.8'>";
  s += "Код погоды (WMO): <span id='wmo'>" + std::to_string(state.wmo_code) + "</span><br>";
  // Когда обновилась страница (не погода): время ставит скрипт по часам браузера
  s += "Обновлено: <span id='updated'></span><br>";
  s += std::string("Воздушная тревога: <span id='alertLine'>") + alert_text + "</span><br>";
  s += "Версия прошивки: " BUILD_VERSION "</div></div></div>";

  // --- JAVASCRIPT ---
  s += "<script>";
  s += std::string("const connected = ") + (state.connected ? "true" : "false") + ";";
  // Локальная база городов, переданная с ESP
  s += "const cities = [";
  for (int i = 0; i < CITIES_COUNT; i++) {
    s += i > 0 ? "," : "";
    s += getCityJson(i);
  }
  s += "];";
  s += WEB_SCRIPT;
  s += "</script></body></html>";
}

/** @brief Страница входа: одно поле "Пароль". Настроек и сведений о часах на ней нет. */
void write_login_page(PageWriter &s, bool wrong, bool changed) {
  s += "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'><title>Часы</title>";
  s += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  s += WEB_STYLE;
  s += "</head><body><div class='wrap' style='max-width:390px;columns:1'>";
  if (wrong)
    s += "<div class='c red'>Неверный пароль</div>";
  if (changed)
    s += "<div class='ok'>Пароль сохранен. Введите его для входа</div>";
  s += "<form class='c' action='/login' method='POST'><h3>Часы</h3><label style='margin:0'>Пароль</label>";
  s += "<input class='f' type='password' name='pass' required maxlength='32' autofocus autocomplete='current-password'>";
  s += "<button class='btn blue'>ВОЙТИ</button>";
  s += "<div class='hint'>Забытый пароль сбрасывается прошивкой часов по USB</div></form></div>";
  // Убирает ?wrong=1 из адреса: при обновлении страницы сообщение не повторится
  s += "<script>if (location.search) history.replaceState(null, '', '/');</script></body></html>";
}
