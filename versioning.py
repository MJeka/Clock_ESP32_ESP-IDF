import os
import re
import subprocess
Import("env")

def get_git_version():
    try:
        # Пытаемся получить последний тег или хеш коммита
        return subprocess.check_output(["git", "describe", "--tags", "--always"]).decode().strip()
    except:
        return "v0.0.0"

# Передаем версию в макрос C++
version = get_git_version()
env.Append(CPPDEFINES=[("BUILD_VERSION", f'\\"{version}\\"')])

# --- АВТООБНОВЛЕНИЕ version.json ---
def git_output(*args):
    # Возвращает вывод команды git или пустую строку при ошибке
    try:
        return subprocess.check_output(["git", *args], stderr=subprocess.DEVNULL).decode().strip()
    except (OSError, subprocess.CalledProcessError):
        return ""

def parse_release(text):
    # Извлекает номер выпуска X.Y.Z (допускается префикс v), иначе None
    match = re.fullmatch(r"v?(\d+)\.(\d+)\.(\d+)", text)
    return tuple(int(part) for part in match.groups()) if match else None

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

    # Ветка выпуска (например, 0.1.6) однозначно задает номер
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
    print(f"[VERSION] version.json updated: {field.group(2)} -> {number}")

update_version_file(os.path.join(env.subst("$PROJECT_DIR"), "version.json"))
