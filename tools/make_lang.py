#!/usr/bin/env python3
"""Собирает файлы переводов main/lang (файлы .txt) в код прошивки.

Запускается сборкой (main/CMakeLists.txt): make_lang.py ПАПКА_ПЕРЕВОДОВ ПАПКА_РЕЗУЛЬТАТА.
Получаются два файла:
  lang_keys.h   - перечисление ключей строк (по файлу en.txt);
  lang_data.cpp - таблицы строк всех языков.
Имя файла перевода - код языка (de.txt - немецкий), в нем обязательна строка lang_name.
"""
import pathlib
import re
import sys

BASE = "en"  # Основной язык: задает список ключей и заменяет недостающие строки


def read_language(path):
    """Читает файл перевода, возвращает словарь {ключ: текст}. При ошибке останавливает сборку."""
    strings = {}  # Прочитанные строки
    # utf-8-sig: метка BOM в начале файла (ее добавляют некоторые редакторы) не мешает
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):  # Пустая строка или комментарий
            continue
        key, separator, text = line.partition("=")
        key, text = key.strip(), text.strip()
        where = f"{path.name}:{number}"  # Место ошибки для сообщения
        if not separator or not re.fullmatch(r"[a-z0-9_]+", key):
            sys.exit(f"{where}: expected key=text")
        if key in strings:
            sys.exit(f"{where}: key '{key}' is repeated")
        if "<" in text:  # Защита разметки страницы и скрипта
            sys.exit(f"{where}: character '<' is not allowed")
        if text:
            strings[key] = text
    return strings


def c_string(text):
    """Строка языка C в кавычках. Кириллица остается как есть (файл в UTF-8)."""
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_if_changed(path, text):
    """Перезаписывает файл, только если он изменился: лишней пересборки не будет."""
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


def main():
    """Читает все переводы и создает lang_keys.h и lang_data.cpp."""
    source, output = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    base = read_language(source / f"{BASE}.txt")  # Ключи и запасные тексты
    keys = [key for key in base if key != "lang_name"]

    # Основной язык первым, остальные по алфавиту
    paths = sorted(source.glob("*.txt"), key=lambda p: (p.stem != BASE, p.stem))
    tables = []  # Текст таблицы для каждого языка
    for path in paths:
        code = path.stem  # Код языка
        if not re.fullmatch(r"[a-z]{2,3}", code):
            sys.exit(f"{path.name}: file name must be a language code, for example de.txt")
        strings = read_language(path)
        if "lang_name" not in strings:
            sys.exit(f"{path.name}: line lang_name=... is required")
        for key in strings:
            if key != "lang_name" and key not in base:
                sys.exit(f"{path.name}: unknown key '{key}'")
        missing = [key for key in keys if key not in strings]
        if missing:  # Не ошибка: вместо них будет английский текст
            print(f"warning: {path.name}: {len(missing)} strings missing, English is used: {', '.join(missing)}")
        rows = "".join(f"      {c_string(strings.get(key, base[key]))}, // {key}\n" for key in keys)
        tables.append(f"    {{{c_string(code)}, {c_string(strings['lang_name'])},\n     {{\n{rows}     }}}},\n")

    output.mkdir(parents=True, exist_ok=True)
    enum = "".join(f"  L_{key},\n" for key in keys)
    write_if_changed(output / "lang_keys.h",
                     "// Создан tools/make_lang.py из main/lang/en.txt. Не редактировать.\n"
                     f"#pragma once\n\n/** Ключи строк веб-интерфейса */\nenum lang_key_t {{\n{enum}  L_COUNT\n}};\n")
    write_if_changed(output / "lang_data.cpp",
                     "// Создан tools/make_lang.py из main/lang (файлы .txt). Не редактировать.\n"
                     '#include "lang.h"\n\nconst language_t LANGUAGES[] = {\n' + "".join(tables) +
                     f"}};\nconst int LANGUAGE_COUNT = {len(tables)};\n")


if __name__ == "__main__":
    main()
