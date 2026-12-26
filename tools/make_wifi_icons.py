#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Рисует значок сети 14x11: main/wifi_icons.c для прошивки.

  python3 tools/make_wifi_icons.py

Значки хранят только прозрачность (1 байт на точку), цвет задает прошивка.
"""
import math  # Расстояния и углы
import os    # Пути к файлам

WIDTH, HEIGHT = 14, 11  # Размер значка, пикс.
STEP = 20 / WIDTH        # Фигуры заданы на сетке 20x16, это размер пикселя в ее единицах
SCALE = 8               # Сглаживание: точек по стороне на один пиксель
OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "main", "wifi_icons.c")


def wifi(x, y):
    # Точка внизу и три дуги над ней (сектор 90 градусов вверх)
    cx, cy = 10, 14.2  # Центр дуг
    r = math.hypot(x - cx, y - cy)  # Расстояние от точки до центра дуг
    if r <= 1.9:  # Радиус нижней точки
        return True
    upper = cy - y >= abs(x - cx)  # Внутри сектора
    # Толщина дуги 2.4, внешние радиусы трех дуг 13.5, 9 и 4.6
    return upper and any(outer - 2.4 <= r <= outer for outer in (13.5, 9, 4.6))


def slash(width):
    # Косая черта из левого верхнего угла в правый нижний
    def inside(x, y):
        # Черта идет из (3, 1) в (17, 15): по 14 единиц по x и по y. t: 0 - начало, 1 - конец
        t = max(0, min(1, ((x - 3) * 14 + (y - 1) * 14) / (14 * 14 * 2)))  # Ближайшая точка черты
        return math.hypot(x - 3 - 14 * t, y - 1 - 14 * t) <= width / 2
    return inside


def render(shape):
    # Прозрачность точек построчно: 0 - пусто, 255 - закрашено
    pixels = []
    for py in range(HEIGHT):
        for px in range(WIDTH):
            count = sum(shape((px + (i % SCALE + 0.5) / SCALE) * STEP,
                              (py + (i // SCALE + 0.5) / SCALE) * STEP) for i in range(SCALE * SCALE))
            pixels.append(count * 255 // (SCALE * SCALE))
    return pixels


def main():
    # Просвет под черту шириной 4.2, сама черта шириной 2
    icons = (("signal", wifi),                                        # Обычный значок
             ("cut", lambda x, y: wifi(x, y) and not slash(4.2)(x, y)),  # С просветом под черту
             ("slash", slash(2)))                                     # Сама черта
    text = ("/**\n * @file wifi_icons.c\n * @brief Значок сети. Создано скриптом tools/make_wifi_icons.py, "
            "вручную не править.\n */\n#include \"wifi_icons.h\"\n")
    for name, shape in icons:
        pixels = render(shape)
        text += f"\nstatic const uint8_t {name}_map[] = {{\n"
        for row in range(HEIGHT):
            text += "    " + ", ".join(f"0x{p:02X}" for p in pixels[row * WIDTH:(row + 1) * WIDTH]) + ",\n"
        text += (f"}};\n\nconst lv_img_dsc_t wifi_icon_{name} = {{\n"
                 f"    .header.cf = LV_IMG_CF_ALPHA_8BIT,\n    .header.w = {WIDTH},\n    .header.h = {HEIGHT},\n"
                 f"    .data_size = sizeof({name}_map),\n    .data = {name}_map,\n}};\n")
    with open(OUTPUT, "w", encoding="utf-8") as f:
        f.write(text)


if __name__ == "__main__":
    main()
