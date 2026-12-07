#!/usr/bin/env python3
"""Bake the approved S1000RR ribbon and its SQFace palette for the firmware."""

from itertools import groupby
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'components/esp_bms_lvgl_ui/ui_dashboard_speed_bar_asset.inc'
SAMPLES = 4
LANDSCAPE_TICKS = (37, 54, 70, 87, 104, 126, 148, 170, 191, 215, 239, 263,
                   286, 312, 338, 365, 391, 423, 454)
LANDSCAPE_MAJOR = (37, 104, 191, 286, 391, 454)

# RGB samples extracted from the SQFace draft used for the approved preview.
SQFACE_PALETTE = bytes.fromhex(
    '0330ff0031fe003bfd0040fd0044fe0048fe004cfd0051fd0055fd0059fd005efd'
    '0063fe0068fe006cfd0071fc0075fd007afd007efd0082fe0086fc008bfd0090fe'
    '0095fd009bfd00a0fd00a5fd00abfc00affd00b5fc00b9fd00befd00c4fe00c7fc'
    '00ccfd00d0fe00d5fd00d9fe00ddfd00e2fd00e7fe01eafe03eefe06f0fe0cf4fe'
    '12f4fe19f5fd20f6fd26f8fe2ff8ff37f9fd3ffafd45fafe4bfbfe54fbfe5afafd'
    '61fafd67fafc6dfafc73fbfc79fbfd7ffbfd85fcfd88fbfc92fbfd2c2c30d6282e'
)


def ease(value):
    return value * value * (3 - 2 * value)


def raster(name, screen, length, point, edges, ticks, danger, rail, slant):
    size = tuple(n * SAMPLES for n in screen)
    band = Image.new('L', size)
    highlights = Image.new('L', size)

    def pixel(u, v):
        return tuple(round(n * SAMPLES) for n in point(u, v))

    positions = [index / SAMPLES for index in range(length * SAMPLES + 1)]
    upper = [pixel(u, edges(u)[0]) for u in positions]
    lower = [pixel(u, edges(u)[1]) for u in positions]
    ImageDraw.Draw(band).polygon(upper + lower[::-1], fill=255)
    draw = ImageDraw.Draw(highlights)
    inner_rail = [pixel(u, edges(u)[0] + rail) for u in positions]
    draw.polygon(upper + inner_rail[::-1], fill=255)
    for u, major in ticks:
        first, last = edges(u)
        depth = (last - first) * (0.35 if major else 0.15)
        draw.line((pixel(u, first + 1), pixel(u - (2 if major else 1), first + depth)),
                  fill=255, width=round(SAMPLES * (1.15 if major else 0.75)))

    band = band.resize(screen, Image.Resampling.BOX).point(lambda n: round(n * 15 / 255))
    highlights = highlights.resize(screen, Image.Resampling.BOX).point(lambda n: round(n * 15 / 255))
    crop = band.getbbox()
    assert crop is not None
    width, height = crop[2] - crop[0], crop[3] - crop[1]
    # Each run stores its length and a packed coverage/highlight sample.
    rows = [0]
    runs = []
    for y in range(crop[1], crop[3]):
        codes = (band.getpixel((x, y)) * 16 + min(15, highlights.getpixel((x, y)))
                 if band.getpixel((x, y)) else 0 for x in range(crop[0], crop[2]))
        for code, same in groupby(codes):
            count = len(list(same))
            while count:
                run = min(count, 255)
                runs.extend((run, code))
                count -= run
        rows.append(len(runs))
        assert sum(runs[rows[-2]:rows[-1]:2]) == width
    assert len(runs) < 65536, (name, len(runs))
    starts = []
    slopes = []
    for u in range(length + 1):
        first, last = edges(u)
        starts.append(round(first))
        slopes.append(round(slant * 1024 / (last - first)))
    assert all(slope > 0 for slope in slopes)

    origin = point(0, 0)
    return (array('uint16_t', name + '_rows', rows) +
            array('uint8_t', name + '_runs', runs, hex) +
            array('uint16_t', name + '_starts', starts) +
            array('uint16_t', name + '_slopes', slopes) +
            f'static const speed_bar_mask_t {name} = {{\n'
            f'    .screen_width = {screen[0]}, .screen_height = {screen[1]},\n'
            f'    .x = {crop[0]}, .y = {crop[1]}, .width = {width}, .height = {height},\n'
            f'    .origin = {round(origin[1] if name == "portrait" else origin[0])}, '
            f'.length = {length}, .danger = {danger},\n'
            f'    .rows = {name}_rows, .runs = {name}_runs,\n'
            f'    .starts = {name}_starts, .slopes = {name}_slopes,\n'
            '};\n\n')


def array(kind, name, values, format_value=str):
    contents = ''.join('    ' + ', '.join(map(format_value, values[start:start + 16])) + ',\n'
                       for start in range(0, len(values), 16))
    return f'static const {kind} {name}[] = {{\n{contents}}};\n\n'


def main():
    swatches = [SQFACE_PALETTE[i:i + 3] for i in range(0, len(SQFACE_PALETTE), 3)]
    assert len(swatches) == 66
    palette = swatches[:64]
    colors = {'idle': swatches[64], 'danger_color': swatches[65],
              'tick': (239, 248, 255), 'danger_tick': (255, 92, 100)}

    def color(pixel):
        return 'LV_COLOR_MAKE(' + ', '.join(map(str, pixel)) + ')'

    def landscape_edges(u):
        sweep = ease(u / 439)
        return 246 - 117 * sweep, 295 - 102 * sweep

    def portrait_edges(u):
        sweep = ease(u / 228)
        return 28 + 180 * sweep, 86 + 126 * ease(min(u / 175, 1))

    artwork = raster('landscape', (480, 320), 439, lambda u, v: (21 + u, v),
                     landscape_edges, [(x - 21, x in LANDSCAPE_MAJOR) for x in LANDSCAPE_TICKS],
                     374, 2.1, 13)
    portrait_ticks = (0, 15, 30, 46, 61, 76, 91, 106, 122, 137, 152, 167, 183, 198, 213, 226)
    artwork += raster('portrait', (240, 320), 228, lambda u, v: (v, 292 - u),
                      portrait_edges, [(u, i % 4 == 0 or i == 15) for i, u in enumerate(portrait_ticks)],
                      200, 1.6, 10)
    text = '// Generated by scripts/generate-speed-dashboard-mask.py.\n\n'
    text += ''.join(f'static const lv_color_t speed_bar_{name} = {color(value)};\n'
                    for name, value in colors.items()) + '\n'
    text += array('lv_color_t', 'speed_bar_gradient', palette, color) + artwork
    OUTPUT.write_text(text.rstrip() + '
', encoding='ascii')


if __name__ == '__main__':
    main()
