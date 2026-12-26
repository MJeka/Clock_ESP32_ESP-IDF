#!/usr/bin/env python3
"""Создает main/font_extra20.c: буквы, которых нет в шрифте Roboto 20 из SquareLine.

Нужны для сообщений на экране часов: украинские і, ї, є, ґ и латиница с
диакритикой для других языков. Берутся из того же ui_project/assets/Roboto-Bold.ttf.
Работает без сторонних библиотек: сам читает контуры TrueType и закрашивает их.
Запуск из корня проекта: python3 tools/make_extra_font.py
"""
import bisect
import pathlib
import struct

ROOT = pathlib.Path(__file__).resolve().parent.parent  # Корень проекта
SIZE = 20          # Размер шрифта, пикселей на кегль (как у ui_font_roboto20)
LINE_HEIGHT = 24   # Высота строки и базовая линия - те же, что у основного шрифта
BASE_LINE = 5
SAMPLES = 8        # Сглаживание: 8 x 8 точек на пиксель

# Украинские буквы, кавычки, тире и апостроф, латиница с диакритикой
CODES = sorted({0x404, 0x406, 0x407, 0x454, 0x456, 0x457, 0x490, 0x491, 0x2013, 0x2014, 0x2019, 0xAB, 0xBB,
                *range(0xC0, 0x180)})


class TrueType:
    """Минимальное чтение файла TTF: таблица символов, ширины и контуры."""

    def __init__(self, path):
        self.data = path.read_bytes()
        count = struct.unpack_from(">H", self.data, 4)[0]  # Число таблиц
        self.tables = {}
        for i in range(count):
            tag, _, offset, length = struct.unpack_from(">4sIII", self.data, 12 + 16 * i)
            self.tables[tag.decode()] = (offset, length)
        head = self.tables["head"][0]
        self.units = struct.unpack_from(">H", self.data, head + 18)[0]       # Единиц в кегле
        self.long_loca = struct.unpack_from(">h", self.data, head + 50)[0]   # Формат таблицы loca
        self.metrics = struct.unpack_from(">H", self.data, self.tables["hhea"][0] + 34)[0]
        self.cmap = self._read_cmap()

    def _read_cmap(self):
        """Соответствие "код символа - номер глифа" (формат 4, символы до U+FFFF)."""
        start = self.tables["cmap"][0]
        for i in range(struct.unpack_from(">H", self.data, start + 2)[0]):
            platform, _, offset = struct.unpack_from(">HHI", self.data, start + 4 + 8 * i)
            table = start + offset
            if platform in (0, 3) and struct.unpack_from(">H", self.data, table)[0] == 4:
                break
        segments = struct.unpack_from(">H", self.data, table + 6)[0] // 2
        arrays = [table + 14, table + 16 + 2 * segments, table + 16 + 4 * segments, table + 16 + 6 * segments]
        ends, starts, deltas, ranges = (struct.unpack_from(f">{segments}H", self.data, a) for a in arrays)
        result = {}
        for code in CODES:
            k = bisect.bisect_left(ends, code)  # Первый отрезок, конец которого не меньше кода
            if k >= segments or starts[k] > code:
                continue
            if ranges[k] == 0:
                glyph = (code + deltas[k]) & 0xFFFF
            else:
                address = arrays[3] + 2 * k + ranges[k] + 2 * (code - starts[k])
                glyph = struct.unpack_from(">H", self.data, address)[0]
                glyph = (glyph + deltas[k]) & 0xFFFF if glyph else 0
            if glyph:
                result[code] = glyph
        return result

    def advance(self, glyph):
        """Ширина знакоместа в единицах шрифта."""
        return struct.unpack_from(">H", self.data, self.tables["hmtx"][0] + 4 * min(glyph, self.metrics - 1))[0]

    def contours(self, glyph):
        """Контуры глифа: списки точек (x, y, на_контуре). Составные глифы разворачиваются."""
        loca = self.tables["loca"][0]
        if self.long_loca:
            begin, end = struct.unpack_from(">II", self.data, loca + 4 * glyph)
        else:
            begin, end = (2 * v for v in struct.unpack_from(">HH", self.data, loca + 2 * glyph))
        if begin == end:
            return []  # Пустой глиф
        p = self.tables["glyf"][0] + begin
        number = struct.unpack_from(">h", self.data, p)[0]  # Число контуров, -1 - составной
        p += 10
        if number < 0:
            return self._compound(p)
        ends = struct.unpack_from(f">{number}H", self.data, p)
        p += 2 * number
        p += 2 + struct.unpack_from(">H", self.data, p)[0]  # Инструкции хинтинга пропускаются
        flags = []
        while len(flags) <= ends[-1]:
            flag = self.data[p]
            p += 1
            flags.append(flag)
            if flag & 8:  # Повтор флага
                flags += [flag] * self.data[p]
                p += 1
        coordinates = []
        for short, same in ((2, 16), (4, 32)):  # Сначала все X, потом все Y
            value, column = 0, []
            for flag in flags:
                if flag & short:
                    value += self.data[p] if flag & same else -self.data[p]
                    p += 1
                elif not flag & same:
                    value += struct.unpack_from(">h", self.data, p)[0]
                    p += 2
                column.append(value)
            coordinates.append(column)
        points = [(x, y, flag & 1) for x, y, flag in zip(*coordinates, flags)]
        first, result = 0, []
        for last in ends:
            result.append(points[first:last + 1])
            first = last + 1
        return result

    def _compound(self, p):
        """Составной глиф: части со смещением и масштабом."""
        result = []
        while True:
            flags, glyph = struct.unpack_from(">HH", self.data, p)
            p += 4
            if flags & 1:  # Смещения по 16 бит
                dx, dy = struct.unpack_from(">hh", self.data, p)
                p += 4
            else:
                dx, dy = struct.unpack_from(">bb", self.data, p)
                p += 2
            a, b, c, d = 1.0, 0.0, 0.0, 1.0  # Матрица преобразования
            if flags & 8:
                a = d = struct.unpack_from(">h", self.data, p)[0] / 16384
                p += 2
            elif flags & 64:
                a, d = (v / 16384 for v in struct.unpack_from(">hh", self.data, p))
                p += 4
            elif flags & 128:
                a, b, c, d = (v / 16384 for v in struct.unpack_from(">hhhh", self.data, p))
                p += 8
            for contour in self.contours(glyph):
                result.append([(a * x + c * y + dx, b * x + d * y + dy, on) for x, y, on in contour])
            if not flags & 32:  # Больше частей нет
                return result


def flatten(contour, scale):
    """Превращает контур с квадратичными кривыми в многоугольник в пикселях."""
    points = [(x * scale, y * scale, on) for x, y, on in contour]
    full = []  # Между двумя управляющими точками добавляется средняя точка на контуре
    for i, point in enumerate(points):
        following = points[(i + 1) % len(points)]
        full.append(point)
        if not point[2] and not following[2]:
            full.append(((point[0] + following[0]) / 2, (point[1] + following[1]) / 2, 1))
    start = next(i for i, point in enumerate(full) if point[2])
    full = full[start:] + full[:start]
    polygon, i = [full[0][:2]], 1
    while i <= len(full):
        point = full[i % len(full)]
        if point[2]:
            polygon.append(point[:2])
            i += 1
            continue
        x0, y0 = polygon[-1]
        x1, y1 = full[(i + 1) % len(full)][:2]
        for step in range(1, 9):  # Кривая заменяется восемью отрезками
            t = step / 8
            polygon.append(((1 - t) ** 2 * x0 + 2 * (1 - t) * t * point[0] + t * t * x1,
                            (1 - t) ** 2 * y0 + 2 * (1 - t) * t * point[1] + t * t * y1))
        i += 2
    return polygon


def render(font, glyph, size):
    """Рисует глиф. Возвращает (ширина*16, ширина, высота, смещение X, смещение Y, пиксели 0..15)."""
    scale = size / font.units
    advance = round(font.advance(glyph) * scale * 16)
    polygons = [flatten(c, scale) for c in font.contours(glyph) if len(c) > 1]
    if not polygons:
        return advance, 0, 0, 0, 0, []
    xs = [x for polygon in polygons for x, _ in polygon]
    ys = [y for polygon in polygons for _, y in polygon]
    left, bottom = int(min(xs) // 1), int(min(ys) // 1)
    width, height = -int(-max(xs) // 1) - left, -int(-max(ys) // 1) - bottom
    edges = [(p[i], p[(i + 1) % len(p)]) for p in polygons for i in range(len(p))]
    pixels = [0] * (width * height)
    for row in range(height * SAMPLES):  # Построчная закраска по правилу "ненулевого обхода"
        y = bottom + height - (row + 0.5) / SAMPLES
        crossings = sorted((x0 + (y - y0) * (x1 - x0) / (y1 - y0), 1 if y1 > y0 else -1)
                           for (x0, y0), (x1, y1) in edges if (y0 <= y < y1) or (y1 <= y < y0))
        winding = 0
        for (x, direction), following in zip(crossings, crossings[1:]):
            winding += direction
            if winding:
                first = max(0, int((x - left) * SAMPLES + 0.5))
                last = min(width * SAMPLES, int((following[0] - left) * SAMPLES + 0.5))
                for sample in range(first, last):
                    pixels[(row // SAMPLES) * width + sample // SAMPLES] += 1
    levels = [min(15, round(v * 15 / (SAMPLES * SAMPLES))) for v in pixels]
    return advance, width, height, left, bottom, levels


def main():
    """Рисует все буквы и записывает файл шрифта в формате LVGL 8."""
    font = TrueType(ROOT / "ui_project" / "assets" / "Roboto-Bold.ttf")
    codes = [code for code in CODES if code in font.cmap]  # Только буквы, которые есть в файле
    bitmap, glyphs = [], ["    {0},"]  # Глиф 0 зарезервирован
    for code in codes:
        advance, width, height, x, y, levels = render(font, font.cmap[code], SIZE)
        glyphs.append(f"    {{.bitmap_index = {len(bitmap)}, .adv_w = {advance}, .box_w = {width}, "
                      f".box_h = {height}, .ofs_x = {x}, .ofs_y = {y}}}, /* U+{code:04X} */")
        levels += [0] * (len(levels) % 2)  # 4 бита на пиксель, подряд, глиф с начала байта
        bitmap += [(levels[i] << 4) | levels[i + 1] for i in range(0, len(levels), 2)]
    rows = "\n".join("    " + " ".join(f"0x{b:02x}," for b in bitmap[i:i + 16]) for i in range(0, len(bitmap), 16))
    offsets = ", ".join(f"0x{code - codes[0]:x}" for code in codes)
    text = f"""/* Создан tools/make_extra_font.py из Roboto-Bold.ttf. Не редактировать.
 * Буквы, которых нет в ui_font_roboto20: украинские, латиница с диакритикой, кавычки. */
#include "lvgl.h"

static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {{
{rows}
}};

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {{
{chr(10).join(glyphs)}
}};

static const uint16_t unicode_list[] = {{{offsets}}};

static const lv_font_fmt_txt_cmap_t cmaps[] = {{
    {{.range_start = {codes[0]}, .range_length = {codes[-1] - codes[0] + 1}, .glyph_id_start = 1, .unicode_list = unicode_list,
     .glyph_id_ofs_list = NULL, .list_length = {len(codes)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}}}};

static lv_font_fmt_txt_glyph_cache_t cache;
static const lv_font_fmt_txt_dsc_t font_dsc = {{.glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc, .cmaps = cmaps,
    .kern_dsc = NULL, .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0, .cache = &cache}};

const lv_font_t font_extra20 = {{.get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt, .line_height = {LINE_HEIGHT}, .base_line = {BASE_LINE},
    .subpx = LV_FONT_SUBPX_NONE, .dsc = &font_dsc}};
"""
    (ROOT / "main" / "font_extra20.c").write_text(text, encoding="utf-8")
    print(f"font_extra20.c: {len(codes)} glyphs, {len(bitmap)} bytes of bitmaps")


if __name__ == "__main__":
    main()
