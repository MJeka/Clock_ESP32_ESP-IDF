#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Прошивка часов по Wi-Fi.

  python3 ota_upload.py                   залить собранную прошивку
  python3 ota_upload.py --file FILE.bin   залить другой файл
  python3 ota_upload.py --password OLD    на часах еще другой пароль (после смены)

Прошивка передается зашифрованной (AES-256-GCM), пароль по сети не уходит.
Формат передачи описан в main/ota_manager.cpp. Нужна библиотека cryptography:
она есть в окружении ESP-IDF, отдельно ставится "pip install cryptography".

Прошивка 0.2.1 и старее шифрования не умеет. Перейти с нее нужно один раз
старым скриптом (из папки проекта):
  git show 0.2.1:ota_upload.py > ota_old.py
  python3 ota_old.py

Пароль и имя часов берутся из main/include/secrets.h. Если OTA_PASSWORD там
не задан, используется стандартный пароль (тот же, что в прошивке).
"""
import argparse    # Параметры командной строки
import hashlib     # Ключ из пароля (PBKDF2)
import http.client # Передача файла по HTTP
import os          # Пути к файлам
import re          # Поиск текста по шаблону
import select      # Проверка, не ответили ли часы раньше конца файла
import struct      # Числа в байты
import sys         # Вывод и завершение с ошибкой

PROJECT_DIR = os.path.dirname(os.path.abspath(__file__))  # Корень проекта
SECRETS_PATH = os.path.join(PROJECT_DIR, "main", "include", "secrets.h")  # Пароль и имя часов
FIRMWARE_PATH = os.path.join(PROJECT_DIR, "build", "Clock_ESP32.bin")        # Готовая прошивка

MAX_SIZE = 0x330000    # Размер раздела прошивки, байт (partitions_8mb.csv)
IMAGE_MAGIC = 0xE9     # Первый байт прошивки ESP32
CHUNK_SIZE = 4096      # Часть файла, байт
TIMEOUT = 30           # Ожидание ответа часов, секунд
DEFAULT_PASSWORD = "clockota"  # Стандартный пароль OTA, как OTA_DEFAULT_PASSWORD в ota_manager.h
MAGIC = b"CLK1"        # Метка формата передачи, как в ota_manager.cpp
ITERATIONS = 10000     # Повторов PBKDF2, как в ota_manager.cpp
NONCE_SIZE = 16        # Случайное число часов и компьютера, байт


def read_secret(name, text, default=None):
    # Возвращает строковое значение #define из secrets.h. Если его там нет или
    # оно пустое, возвращает default, а без default завершает работу с ошибкой
    match = re.search(r'^\s*#define\s+' + name + r'\s+"([^"]*)"', text, re.MULTILINE)
    if default is not None and not (match and match.group(1)):
        return default
    if not match:
        sys.exit(f"[OTA] {name} not found in {SECRETS_PATH}")
    return match.group(1)


def get_nonce(host):
    # Спрашивает у часов одноразовое число для шифрования этой передачи
    connection = http.client.HTTPConnection(host, 80, timeout=TIMEOUT)
    try:
        connection.request("GET", "/ota")
        response = connection.getresponse()
        text = response.read(100).decode("ascii", "replace")  # "CLK1 <32 hex>"
    except (OSError, http.client.HTTPException) as error:
        sys.exit(f"[OTA] Failed: {error or type(error).__name__}")
    finally:
        connection.close()
    match = re.fullmatch(MAGIC.decode() + r" ([0-9a-f]{32})", text)
    if response.status == 200 and match:
        return bytes.fromhex(match.group(1))
    # Прошивка без GET /ota перенаправляет на главную страницу или отдает ее
    if response.status == 302 or (response.status == 200 and text.lstrip().startswith("<")):
        sys.exit("[OTA] The clock has old firmware without encryption (0.2.1 or older). Run once:\n"
                 "      git show 0.2.1:ota_upload.py > ota_old.py\n"
                 "      python3 ota_old.py")
    sys.exit(f"[OTA] Unexpected answer from {host}: {response.status}")


def encrypt(firmware, password, nonce):
    # Возвращает заголовок и список зашифрованных записей
    try:
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM  # AES-256-GCM
    except ImportError:
        sys.exit("[OTA] Python module 'cryptography' is missing: activate the ESP-IDF "
                 "environment or run: pip install cryptography")
    salt = os.urandom(NONCE_SIZE)  # Случайное число компьютера
    header = MAGIC + nonce + salt + struct.pack(">I", len(firmware))
    key = hashlib.pbkdf2_hmac("sha256", password.encode(), nonce + salt, ITERATIONS, 32)
    cipher = AESGCM(key)
    records = []  # Зашифрованные части, каждая с меткой в конце
    for number, start in enumerate(range(0, len(firmware), CHUNK_SIZE)):
        iv = struct.pack(">QI", 0, number)  # Вектор 12 байт: номер записи в конце
        records.append(cipher.encrypt(iv, firmware[start:start + CHUNK_SIZE], header))
    return header, records


def send(host, parts):
    # Отправляет части запросом POST /ota. Возвращает 0 при успехе, 1 при ошибке
    size = sum(len(part) for part in parts)  # Размер запроса, байт
    connection = http.client.HTTPConnection(host, 80, timeout=TIMEOUT)
    try:
        connection.putrequest("POST", "/ota")
        connection.putheader("Content-Type", "application/octet-stream")
        connection.putheader("Content-Length", str(size))
        connection.endheaders()

        sent = 0  # Отправлено байт
        try:
            for part in parts:
                connection.send(part)
                if (sent + len(part)) * 100 // size != sent * 100 // size:  # Вывод раз в 1 %
                    print(f"\r[OTA] Uploading: {(sent + len(part)) * 100 // size}%", end="", flush=True)
                sent += len(part)
                if select.select([connection.sock], [], [], 0)[0]:
                    break  # Часы ответили раньше конца файла: это отказ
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


def upload(host, path, password):
    # Шифрует прошивку и отправляет ее часам
    with open(path, "rb") as f:
        firmware = f.read()
    header, records = encrypt(firmware, password, get_nonce(host))
    return send(host, [header] + records)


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
    parser.add_argument("--password", help="password the clock expects now, if it differs from secrets.h")
    args = parser.parse_args()

    # Проверка файла до отправки
    if not os.path.exists(args.file):
        sys.exit(f"[OTA] File not found: {args.file}\n[OTA] Build the project first: idf.py build")
    with open(args.file, "rb") as f:
        magic = f.read(1)  # Первый байт файла
    if magic != bytes([IMAGE_MAGIC]) or os.path.getsize(args.file) > MAX_SIZE:
        sys.exit(f"[OTA] Not a valid ESP32 firmware: {args.file}")

    print(f"[OTA] {args.file} -> {args.host}")
    # Часы проверяют пароль своей текущей прошивки: после смены он задается вручную
    password = args.password or read_secret("OTA_PASSWORD", secrets, DEFAULT_PASSWORD)
    sys.exit(upload(args.host, args.file, password))


if __name__ == "__main__":
    main()
