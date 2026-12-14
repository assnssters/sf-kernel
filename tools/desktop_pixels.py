"""Readiness checks shared by the VGA and WinMNG QEMU tests."""


def has_color(image, area, color, minimum):
    crop = image.crop(area)
    return any(rgb == color and n >= minimum for n, rgb in crop.getcolors(crop.width * crop.height))


def desktop_visible(image):
    # Require actual client content, since decoration and buffer arrival are asynchronous.
    return (image.size == (1024, 768) and
            has_color(image, (113, 130, 243, 260), (86, 64, 199), 9500) and
            has_color(image, (96, 375, 218, 497), (10, 148, 132), 90) and
            has_color(image, (855, 187, 928, 222), (255, 196, 79), 1200))


def launcher_visible(image):
    # Both the category and the selected app must have arrived on VGA.
    return (image.size == (1024, 768) and
            has_color(image, (26, 324, 162, 364), (220, 236, 255), 4100) and
            has_color(image, (174, 323, 280, 413), (220, 236, 255), 7000))


def terminal_prompt(image, origin, line, path='/'):
    # Wait for both the ANSI prompt and the caret at its end. A command's
    # own echo can arrive well before its output under TCG.
    x, y = origin
    y += 19*line
    col = x+9*(11+len(path))
    color = (131, 240, 210)
    return (has_color(image, (col, y+1, col+2, y+18), color, 34) and
            has_color(image, (x, y, x+64, y+19), color, 20))
