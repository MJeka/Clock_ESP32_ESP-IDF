#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Выпуск новой версии: номер в version.json, коммит, слияние dev в main и тег.

  python3 release.py 0.1.7

Запускать в ветке dev, когда все изменения закоммичены и проверены на часах.
На GitHub скрипт ничего не отправляет: команда для отправки выводится в конце.
"""
import os          # Пути к файлам
import re          # Разбор номера версии
import subprocess  # Запуск git
import sys         # Аргументы и выход с ошибкой

PROJECT_DIR = os.path.dirname(os.path.abspath(__file__))  # Корень проекта
VERSION_PATH = os.path.join(PROJECT_DIR, "version.json")  # Файл с номером версии
SUFFIX = "-idf"  # Пометка тега, как в versioning.py


def git(*args, check=True):
    # Выполняет команду git и возвращает ее вывод, при ошибке останавливает выпуск
    result = subprocess.run(["git", *args], cwd=PROJECT_DIR, capture_output=True, text=True)
    if check and result.returncode != 0:
        sys.exit(f"[RELEASE] git {args[0]}: {result.stderr.strip()}")
    return result.stdout.strip() if result.returncode == 0 else None


def parse(number):
    # Номер X.Y.Z в виде чисел для сравнения, иначе None
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", number)
    return tuple(int(part) for part in match.groups()) if match else None


def main():
    # Единственный аргумент - номер новой версии
    if len(sys.argv) != 2 or not parse(sys.argv[1]):
        sys.exit("Usage: python3 release.py X.Y.Z")
    number = sys.argv[1]   # Номер X.Y.Z
    tag = number + SUFFIX  # Имя тега, например 0.1.7-idf

    # Все проверки выполняются до первого изменения
    if git("symbolic-ref", "--short", "HEAD", check=False) not in ("dev", "heads/dev"):
        sys.exit("[RELEASE] Switch to branch dev first")
    if git("status", "--porcelain"):
        sys.exit("[RELEASE] Commit your changes first")
    if git("rev-parse", "--verify", "--quiet", f"refs/tags/{tag}", check=False):
        sys.exit(f"[RELEASE] Tag {tag} already exists")
    if git("merge-base", "--is-ancestor", "refs/heads/main", "HEAD", check=False) is None:
        sys.exit("[RELEASE] main has commits that are missing in dev")

    # Номер должен быть больше записанного в version.json
    with open(VERSION_PATH, encoding="utf-8") as f:
        text = f.read()
    field = re.search(r'("version"\s*:\s*")([^"]*)(")', text)
    if not field:
        sys.exit("[RELEASE] No version field in version.json")
    if parse(field.group(2)) and parse(number) <= parse(field.group(2)):
        sys.exit(f"[RELEASE] {number} is not newer than {field.group(2)}")

    # Выпуск: номер, коммит, перенос в main, тег
    with open(VERSION_PATH, "w", encoding="utf-8") as f:
        f.write(text[:field.start(2)] + number + text[field.end(2):])
    git("commit", "-m", f"Версия {number}", "--", "version.json")
    git("fetch", ".", "refs/heads/dev:refs/heads/main")  # Переносит main на dev без переключения ветки
    git("tag", "-a", tag, "-m", f"Версия {number} на ESP-IDF")

    print(f"[RELEASE] {tag} is ready. Build and flash it, then push:")
    print(f"git push origin refs/heads/main refs/heads/dev refs/tags/{tag}")


if __name__ == "__main__":
    main()
