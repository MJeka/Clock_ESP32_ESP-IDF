# -*- coding: utf-8 -*-
import os
import re
import shutil
from SCons.Script import Import

# Доступ к глобальной среде сборки PlatformIO
Import("env")

# --- 1. АВТОМАТИЗАЦИЯ ПАРОЛЯ OTA ---
def read_ota_password(env):
    # Читаем OTA_PASSWORD из include/secrets.h (файл не хранится в git)
    secrets_path = os.path.join(env.subst("$PROJECT_DIR"), "include", "secrets.h")
    try:
        with open(secrets_path, encoding="utf-8") as f:
            match = re.search(r'^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"', f.read(), re.MULTILINE)
    except OSError:
        return None
    return match.group(1) if match else None

def update_ota_flags(source, target, env, *args, **kwargs):
    # Проверяем, какой протокол загрузки используется в данный момент
    # Если протокол НЕ 'espota', просто выходим из функции без добавления флагов
    if env.get("UPLOAD_PROTOCOL") != "espota":
        print("\033[93m[SKIP] USB mode detected, skipping OTA auth flags.\033[0m")
        return

    # Берем тот же пароль, что в secrets.h
    ota_pass = read_ota_password(env)
    if not ota_pass:
        print("\033[91m[ERROR] OTA_PASSWORD not found in include/secrets.h\033[0m")
        return 1  # Ненулевой код останавливает загрузку

    # Сам пароль в консоль не выводим
    print("\033[92m[OTA] Auth password loaded from secrets.h\033[0m")
    
    # Добавляем флаг авторизации только для протокола OTA
    env.Append(UPLOADERFLAGS=[f"--auth={ota_pass}"])

# --- 2. КОПИРОВАНИЕ ПРОШИВКИ В КОРЕНЬ ---
def copy_firmware_to_root(source, target, env):
    # Получаем путь к директории проекта для копирования скомпилированного файла
    project_dir = env.get("PROJECT_DIR")
    destination = os.path.join(project_dir, "firmware.bin")
    # target[0] - собранный .bin, source[0] - исходный .elf (для прошивки не подходит)
    bin_path = str(target[0])
    
    try:
        # Пытаемся скопировать файл прошивки в корень проекта
        shutil.copyfile(bin_path, destination)
        print(f"\033[94m[POST-BUILD] Firmware exported to root: firmware.bin\033[0m")
    except Exception as e:
        # Выводим сообщение об ошибке в случае неудачи при копировании
        print(f"\033[91m[ERROR] Failed to export firmware: {str(e)}\033[0m")

# --- РЕГИСТРАЦИЯ ДЕЙСТВИЙ ---

# Регистрируем функцию проверки флагов перед выполнением загрузки
env.AddPreAction("upload", update_ota_flags)

# Регистрируем функцию копирования после успешной сборки бинарного файла
env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", copy_firmware_to_root)