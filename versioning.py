#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Версия прошивки для сборки ESP-IDF. Вызывается из корневого CMakeLists.txt.

Печатает версию в stdout (она выводится на заставке и в веб-интерфейсе) и
обновляет номер в version.json. Окончание -dirty означает, что сборка сделана из
незакоммиченных изменений. Версия вычисляется при конфигурации CMake, поэтому
перед выпуском надежнее выполнить: idf.py reconfigure build.
"""
import os          # Пути к файлам
import re          # Поиск текста по шаблону
import subprocess  # Запуск внешних программ
import sys         # Вывод и завершение с ошибкой

PROJECT_DIR = os.path.dirname(os.path.abspath(__file__))  # Корень проекта
OLD_SUFFIX = "-idf"  # Пометка тегов до 0.2.0 включительно: в версии прошивки не показывается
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
    # Последний тег (или хеш коммита, если тегов нет). У старых тегов пометка убирается:
    # 0.2.0-idf -> 0.2.0, 0.2.0-idf-3-gabc1234 -> 0.2.0-3-gabc1234.
    # Незакоммиченные изменения добавляют в конец -dirty
    version = git_output("describe", "--tags", "--always", "--dirty") or "v0.0.0"
    version = version.replace(OLD_SUFFIX, "", 1)
    # Слишком длинная версия укорачивается в середине: пометка -dirty не теряется
    mark = "-dirty" if version.endswith("-dirty") else ""  # Есть незакоммиченные изменения
    return version.removesuffix(mark)[:MAX_LENGTH - len(mark)] + mark


def update_version_file(path):
    # Записывает в version.json номер последнего выпуска, если он изменился
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError:
        return  # Файла нет - обновлять нечего

    # Номер версии вместе с текстом до и после него
    field = re.search(r'("version"\s*:\s*")([^"]*)(")', text)
    if not field:
        return  # Поля version нет
    current = parse_release(field.group(2))  # Записанный номер или None

    # Ветка выпуска (например, 0.1.6) однозначно задает номер
    release = parse_release(git_output("symbolic-ref", "--short", "HEAD").removeprefix("heads/"))
    if release is None:
        # В остальных ветках берем последний тег, но не понижаем записанный номер
        tag = parse_release(git_output("describe", "--tags", "--abbrev=0").removeprefix("tags/"))
        release = max((v for v in (tag, current) if v), default=None)

    if release is None or release == current:
        return  # Номер неизвестен или уже актуален: файл не трогаем

    # Меняется только номер, остальное содержимое файла сохраняется
    number = ".".join(str(part) for part in release)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text[:field.start(2)] + number + text[field.end(2):])
    # Сообщение идет в stderr: stdout занят версией для CMake
    print(f"[VERSION] version.json updated: {field.group(2)} -> {number}", file=sys.stderr)


if __name__ == "__main__":
    update_version_file(os.path.join(PROJECT_DIR, "version.json"))
    print(get_build_version())
