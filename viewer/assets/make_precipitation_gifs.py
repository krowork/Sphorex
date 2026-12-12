#!/usr/bin/env python3
"""Draws rain.gif and snow.gif: the animated textures of the faces of the
viewer's rain and snow (see renderer.cpp).

Each is a tile that repeats across and down a face, in white on a transparent
background (a GIF has only whole transparency: the viewer sets how opaque the
streaks are), and loops: every streak or flake falls a whole number of tiles
over the frames. Run it again to change them: python3 make_precipitation_gifs.py
"""
import math
import random

from PIL import Image

FRAMES = 24
SIZE = (64, 128)  # width, height of a tile


def tiles(draw, seed):
    """The frames of a tile, as RGBA images; draw(pixels, frame) puts the drops in."""
    random.seed(seed)
    frames = []
    for f in range(FRAMES):
        image = Image.new("RGBA", SIZE, (0, 0, 0, 0))
        draw(image.load(), f)
        frames.append(image)
    return frames


def rain(pixels, frame, drops=[]):
    w, h = SIZE
    if not drops:
        for _ in range(26):
            # x, y, length, speed (tiles per loop: they must be whole), slant
            drops.append((random.randrange(w), random.randrange(h), random.randint(8, 18),
                          random.choice((2, 3, 3, 4)), random.choice((0, 0, 1))))
    for x, y, length, speed, slant in drops:
        top = y + frame * speed * h / FRAMES
        for i in range(length):
            px = int(x + slant * i / length) % w
            pixels[px, int(top + i) % h] = (235, 242, 255, 255)


def snow(pixels, frame, flakes=[]):
    w, h = SIZE
    if not flakes:
        for _ in range(34):
            # x, y, size, speed (whole tiles per loop), sway
            flakes.append((random.randrange(w), random.randrange(h), random.choice((1, 1, 2)),
                           1, random.uniform(1.0, 3.0)))
    for x, y, size, speed, sway in flakes:
        cy = y + frame * speed * h / FRAMES
        cx = x + sway * math.sin(2.0 * math.pi * (frame / FRAMES + y / h))
        for dx in range(size):
            for dy in range(size):
                pixels[int(cx + dx) % w, int(cy + dy) % h] = (250, 252, 255, 255)


def save(frames, name):
    # One palette with a transparent index for all the frames.
    paletted = [f.convert("P", palette=Image.Palette.ADAPTIVE, colors=255) for f in frames]
    for f, rgba in zip(paletted, frames):
        alpha = rgba.getchannel("A").point(lambda a: 255 if a < 128 else 0)
        f.paste(255, mask=alpha)
        f.info["transparency"] = 255
    paletted[0].save(name, save_all=True, append_images=paletted[1:], duration=int(1000 / FRAMES),
                     loop=0, transparency=255, disposal=2, optimize=False)


if __name__ == "__main__":
    save(tiles(rain, 7), "rain.gif")
    save(tiles(snow, 11), "snow.gif")
