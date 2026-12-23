#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Версия прошивки для сборки ESP-IDF. Вызывается из корневого CMakeLists.txt.

Печатает версию в stdout (она выводится на заставке и в веб-интерфейсе) и
обновляет номер в version.json.
"""
import os
import re
import subprocess
import sys

PROJECT_DIR = os.path.dirname(os.path.abspath(__file__))
SUFFIX = "-idf"  # Отличает эту прошивку от Arduino-версии с тем же номером
MAX_LENGTH = 31  # Предел длины версии в описании приложения ESP-IDF (32 байта с нулем)


def git_output(*args):
    # Возвращает вывод команды git или пустую строку при ошибке
    try:
        return subprocess.check_output(["git", *args], cwd=PROJECT_DIR, stderr=subprocess.DEVNULL).decode().strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def parse_release(text):
    # Извлекает номер выпуска X.Y.Z (допускаются v0.1.6, idf-0.1.6, 0.1.6-idf), иначе None
    match = re.fullmatch(r"(?:v|idf-)?(\d+)\.(\d+)\.(\d+)(?:-idf)?", text)
    return tuple(int(part) for part in match.groups()) if match else None


def get_build_version():
    # Последний тег или хеш коммита с пометкой ESP-IDF
    version = git_output("describe", "--tags", "--always") or "v0.0.0"
    if SUFFIX not in version:
        version += SUFFIX
    return version[:MAX_LENGTH]


def update_version_file(path):
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError:
        return  # Файла нет - обновлять нечего

    field = re.search(r'("version"\s*:\s*")([^"]*)(")', text)
    if not field:
        return
    current = parse_release(field.group(2))

    # Ветка выпуска (например, idf-0.1.6) однозначно задает номер
    release = parse_release(git_output("symbolic-ref", "--short", "HEAD").removeprefix("heads/"))
    if release is None:
        # В остальных ветках берем последний тег, но не понижаем записанный номер
        tag = parse_release(git_output("describe", "--tags", "--abbrev=0").removeprefix("tags/"))
        release = max((v for v in (tag, current) if v), default=None)

    if release is None or release == current:
        return  # Номер неизвестен или уже актуален: файл не трогаем

    number = ".".join(str(part) for part in release)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text[:field.start(2)] + number + text[field.end(2):])
    # Сообщение идет в stderr: stdout занят версией для CMake
    print(f"[VERSION] version.json updated: {field.group(2)} -> {number}", file=sys.stderr)


if __name__ == "__main__":
    update_version_file(os.path.join(PROJECT_DIR, "version.json"))
    print(get_build_version())
