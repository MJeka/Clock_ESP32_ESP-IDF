#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Прошивка часов по Wi-Fi.

  python3 ota_upload.py                   на часах уже прошивка ESP-IDF
  python3 ota_upload.py --from-arduino    на часах еще Arduino-версия
  python3 ota_upload.py --file FILE.bin   другой файл, например firmware.bin
                                          Arduino-версии для возврата к ней
  python3 ota_upload.py --password OLD    на часах еще другой пароль (после смены)

Пароль и имя часов берутся из main/include/secrets.h. Если OTA_PASSWORD там
не задан, используется стандартный пароль (тот же, что в прошивке).
"""
import argparse    # Параметры командной строки
import http.client # Передача файла по HTTP
import os          # Пути к файлам
import re          # Поиск текста по шаблону
import subprocess  # Запуск внешних программ
import sys         # Вывод и завершение с ошибкой

PROJECT_DIR = os.path.dirname(os.path.abspath(__file__))  # Корень проекта
SECRETS_PATH = os.path.join(PROJECT_DIR, "main", "include", "secrets.h")  # Пароль и имя часов
FIRMWARE_PATH = os.path.join(PROJECT_DIR, "build", "Clock_ESP32.bin")        # Готовая прошивка
# Загрузчик протокола ArduinoOTA из установленного PlatformIO
ESPOTA_PATH = os.path.expanduser("~/.platformio/packages/framework-arduinoespressif32/tools/espota.py")

MAX_SIZE = 0x330000    # Размер раздела прошивки, байт (partitions_8mb.csv)
IMAGE_MAGIC = 0xE9     # Первый байт прошивки ESP32
CHUNK_SIZE = 4096      # Часть файла, байт
TIMEOUT = 30           # Ожидание ответа часов, секунд
DEFAULT_PASSWORD = "clockota"  # Стандартный пароль OTA, как OTA_DEFAULT_PASSWORD в ota_manager.h


def read_secret(name, text, default=None):
    # Возвращает строковое значение #define из secrets.h. Если его там нет или
    # оно пустое, возвращает default, а без default завершает работу с ошибкой
    match = re.search(r'^\s*#define\s+' + name + r'\s+"([^"]*)"', text, re.MULTILINE)
    if default is not None and not (match and match.group(1)):
        return default
    if not match:
        sys.exit(f"[OTA] {name} not found in {SECRETS_PATH}")
    return match.group(1)


def upload_arduino(host, path, password):
    # Первый переход: Arduino-версия принимает прошивку по протоколу ArduinoOTA
    if not os.path.exists(ESPOTA_PATH):
        sys.exit(f"[OTA] espota.py not found: {ESPOTA_PATH}")
    return subprocess.call([sys.executable, ESPOTA_PATH, "-i", host, "-p", "3232", f"--auth={password}", "-r", "-f", path])


def upload_http(host, path, password):
    # Отправляет прошивку на адрес /ota. Возвращает 0 при успехе, 1 при ошибке
    size = os.path.getsize(path)  # Размер файла, байт
    connection = http.client.HTTPConnection(host, 80, timeout=TIMEOUT)
    try:
        # Заголовки запроса, пароль передается отдельным полем
        connection.putrequest("POST", "/ota")
        connection.putheader("Content-Type", "application/octet-stream")
        connection.putheader("Content-Length", str(size))
        connection.putheader("x-ota-password", password)
        connection.endheaders()

        sent = 0  # Отправлено байт
        with open(path, "rb") as f:
            try:
                while chunk := f.read(CHUNK_SIZE):
                    connection.send(chunk)
                    if (sent + len(chunk)) * 100 // size != sent * 100 // size:  # Вывод раз в 1 %
                        print(f"\r[OTA] Uploading: {(sent + len(chunk)) * 100 // size}%", end="", flush=True)
                    sent += len(chunk)
            except (BrokenPipeError, ConnectionResetError):
                pass  # Часы отклонили файл: причина в ответе ниже
        print()
        response = connection.getresponse()  # Ответ часов: код и пояснение
        print(f"[OTA] {response.status}: {response.read().decode('utf-8', 'replace')}")
        return 0 if response.status == 200 else 1
    except (OSError, http.client.HTTPException) as error:
        print(f"\n[OTA] Failed: {error or type(error).__name__}", file=sys.stderr)
        return 1
    finally:
        connection.close()


def main():
    # Пароль и имя часов
    try:
        with open(SECRETS_PATH, encoding="utf-8") as f:
            secrets = f.read()
    except OSError:
        sys.exit(f"[OTA] File not found: {SECRETS_PATH}")

    # Параметры командной строки
    parser = argparse.ArgumentParser(description="Clock_ESP32 Wi-Fi firmware upload")
    parser.add_argument("--host", default=read_secret("OTA_HOSTNAME", secrets) + ".local", help="clock IP address or name")
    parser.add_argument("--file", default=FIRMWARE_PATH, help="firmware .bin file")
    parser.add_argument("--from-arduino", action="store_true", help="the clock still runs the Arduino firmware")
    parser.add_argument("--password", help="password the clock expects now, if it differs from secrets.h")
    args = parser.parse_args()

    # Проверка файла до отправки
    if not os.path.exists(args.file):
        sys.exit(f"[OTA] File not found: {args.file}\n[OTA] Build the project first: idf.py build")
    with open(args.file, "rb") as f:
        magic = f.read(1)  # Первый байт файла
    if magic != bytes([IMAGE_MAGIC]) or os.path.getsize(args.file) > MAX_SIZE:
        sys.exit(f"[OTA] Not a valid ESP32 firmware: {args.file}")

    # Способ передачи зависит от прошивки, которая сейчас на часах
    print(f"[OTA] {args.file} -> {args.host}")
    upload = upload_arduino if args.from_arduino else upload_http
    # Часы проверяют пароль своей текущей прошивки: после смены он задается вручную
    password = args.password or read_secret("OTA_PASSWORD", secrets, DEFAULT_PASSWORD)
    sys.exit(upload(args.host, args.file, password))


if __name__ == "__main__":
    main()
