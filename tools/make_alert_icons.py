#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Рисует значки тревоги 32x32: main/alert_icons.c для прошивки и PNG для SquareLine Studio.

  python3 tools/make_alert_icons.py

Значки хранят только прозрачность (1 байт на точку), цвет задает прошивка.
Чтобы изменить рисунок, поправьте фигуры ниже и запустите скрипт снова.
"""
import math    # Расстояния и поворот фигур
import os      # Пути к файлам
import struct  # Числа в заголовках PNG
import zlib    # Сжатие и контрольные суммы PNG

SIZE = 32   # Размер значка, пикс.
GRID = 40   # Сетка, в координатах которой заданы фигуры
SCALE = 8   # Сглаживание: точек по стороне на один пиксель
PROJECT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")  # Корень проекта
OUTPUT = os.path.join(PROJECT_DIR, "main", "alert_icons.c")                  # Значки для прошивки
ASSETS = os.path.join(PROJECT_DIR, "ui_project", "assets")                  # Картинки для SquareLine Studio


def polygon(*points):
    # Многоугольник: точка внутри, если луч вправо пересекает границу нечетное число раз
    def inside(x, y):
        result = False  # Четность числа пересечений
        for (x1, y1), (x2, y2) in zip(points, points[1:] + points[:1]):
            if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
                result = not result
        return result
    return inside


def ring(cx, cy, outer, inner=0.0):
    # Кольцо, при inner = 0 - круг
    return lambda x, y: inner <= math.hypot(x - cx, y - cy) <= outer


def line(x1, y1, x2, y2, width):
    # Линия с закругленными концами
    def inside(x, y):
        length = (x2 - x1) ** 2 + (y2 - y1) ** 2  # Квадрат длины линии
        # Положение ближайшей точки линии: 0 - начало, 1 - конец
        t = max(0, min(1, ((x - x1) * (x2 - x1) + (y - y1) * (y2 - y1)) / length))
        return math.hypot(x - x1 - t * (x2 - x1), y - y1 - t * (y2 - y1)) <= width / 2
    return inside


def rotated(shapes, degrees):
    # Поворот фигур по часовой стрелке вокруг центра значка
    # Поворачивается не фигура, а проверяемая точка, поэтому угол со знаком минус
    a, c = math.radians(-degrees), GRID / 2  # Угол в радианах и центр сетки
    return [lambda x, y, s=s: s(c + (x - c) * math.cos(a) - (y - c) * math.sin(a),
                                c + (x - c) * math.sin(a) + (y - c) * math.cos(a)) for s in shapes]


# Дрон с четырьмя винтами, вид сверху: (фигуры, вырезы)
DRONE = ([shape for x in (9, 31) for y in (9, 31) for shape in (
    ring(x, y, 8.5, 6.2),                                            # Защита винта
    ring(x, y, 2.4),                                                 # Мотор
    line(20, 20, x, y, 3.4),                                         # Луч
)] + [
    polygon((15, 12), (25, 12), (27, 16), (27, 25), (24, 29), (16, 29), (13, 25), (13, 16)),  # Корпус
], [ring(20, 18, 2.8)])                                              # Камера

# Ракета носом вверх и вправо
MISSILE = (rotated([
    polygon((20, -5), (23, -1), (25, 5), (25, 30), (15, 30), (15, 5), (17, -1)),  # Корпус
    polygon((25, 20), (32, 28), (32, 34), (25, 30)),                 # Правый стабилизатор
    polygon((15, 20), (8, 28), (8, 34), (15, 30)),                   # Левый стабилизатор
    polygon((16.5, 32), (23.5, 32), (20, 43)),                       # Пламя
], 45), rotated([ring(20, 9, 2.4)], 45))

# Нет данных: знак вопроса в круге
UNKNOWN = ([
    ring(20, 20, 18, 15),
    lambda x, y: ring(20, 16, 6.5, 3.2)(x, y) and not (x < 20 and y > 16),
    line(20, 21, 20, 24, 3.3),
    ring(20, 29.5, 2.1),
], [])


def render(icon):
    # Возвращает прозрачность точек значка построчно: 0 - пусто, 255 - закрашено
    shapes, holes = icon  # Фигуры рисунка и вырезы в них
    pixels = []
    for py in range(SIZE):
        for px in range(SIZE):
            count = 0  # Закрашено точек внутри пикселя
            for i in range(SCALE * SCALE):
                # Координаты точки, пересчитанные из пикселей в сетку
                x = (px + (i % SCALE + 0.5) / SCALE) * GRID / SIZE
                y = (py + (i // SCALE + 0.5) / SCALE) * GRID / SIZE
                count += any(s(x, y) for s in shapes) and not any(h(x, y) for h in holes)
            pixels.append(count * 255 // (SCALE * SCALE))
    return pixels


def save_png(path, pixels):
    # Белый рисунок на прозрачном фоне, цвет задается стилем Image reColor
    def chunk(kind, data):
        # Блок PNG: длина, тип, данные, контрольная сумма
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    # Строки изображения: нулевой байт (без фильтра) и точки RGBA
    rows = b"".join(b"\0" + b"".join(bytes((255, 255, 255, p)) for p in pixels[y * SIZE:(y + 1) * SIZE])
                    for y in range(SIZE))
    # 8 - бит на канал, 6 - формат RGBA
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def main():
    # Файл для прошивки: шапка, затем данные и описание каждого значка
    text = ("/**\n * @file alert_icons.c\n * @brief Значки тревоги. Создано скриптом tools/make_alert_icons.py, "
            "вручную не править.\n */\n#include \"alert_icons.h\"\n")
    for name, icon in (("drone", DRONE), ("missile", MISSILE), ("unknown", UNKNOWN)):
        pixels = render(icon)  # Прозрачность точек
        save_png(os.path.join(ASSETS, f"alert_{name}_{SIZE}.png"), pixels)
        text += f"\nstatic const uint8_t {name}_map[] = {{\n"
        for row in range(SIZE):
            text += "    " + ", ".join(f"0x{p:02X}" for p in pixels[row * SIZE:(row + 1) * SIZE]) + ",\n"
        text += (f"}};\n\nconst lv_img_dsc_t alert_icon_{name} = {{\n"
                 f"    .header.cf = LV_IMG_CF_ALPHA_8BIT,\n    .header.w = {SIZE},\n    .header.h = {SIZE},\n"
                 f"    .data_size = sizeof({name}_map),\n    .data = {name}_map,\n}};\n")
    with open(OUTPUT, "w", encoding="utf-8") as f:
        f.write(text)


if __name__ == "__main__":
    main()
