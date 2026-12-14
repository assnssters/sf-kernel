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
    # Check the selection background across the row, clear of any single icon edge.
    return (image.size == (1024, 768) and
            has_color(image, (42, 338, 378, 382), (236, 233, 255), 10000))
