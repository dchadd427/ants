"""Lay out the nine unretouched Cycles views as a single review board."""

import sys

from PIL import Image, ImageDraw, ImageFont

panels = [None] + [Image.open(f"p{i}.png").convert("RGB") for i in range(1, 10)]
w = panels[1].width
h = panels[1].height
gap = 16
left = 48
width = left * 2 + w * 5 + gap * 4
board = Image.new("RGB", (width, h + w + 360), (16, 19, 23))
draw = ImageDraw.Draw(board)


def label(x, y, caption, size, color="#f6f1e9"):
    draw.text(
        (x, y),
        caption,
        font=ImageFont.truetype(sys.argv[2], size),
        fill=color,
        anchor="lm",
    )


gold = "#ffbf54"
label(left, 62, "STATE FAIR    /    CORN DOG", 48)
label(width - 490, 64, "CYCLES    /    OPTIX      +      32 SPP", 27, "#b5bdc3")
for j, caption in enumerate(
    ["Whole", "First bite", "Half eaten", "Last bite", "Bare skewer"]
):
    x = left + j * (w + gap)
    board.paste(panels[j + 1], (x, 117))
    label(x, 165 + h, f"S{j + 1}", 32, gold)
    label(x + 70, 165 + h, caption, 32)
draw.line((left, 214 + h, width - left, 214 + h), fill="#474d52", width=2)
label(left, h + 275, "MOLDED VINYL    /    SHOULDER SWIVELS", 43)
y = h + 329
for j in range(2):
    x = left + j * (w * 5 + gap * 5) // 2
    board.paste(panels[6 + j], (x, y))
    size = (width - left * 2 - gap) // 2 - 2 * w - gap
    board.paste(
        panels[8 + j].resize((size, size), Image.Resampling.LANCZOS),
        (x + 2 * w + gap, y),
    )
    label(x + 2 * w + gap, y + size + 78, f"ARM  0{j + 1}", 33, gold)
    label(x + 2 * w + gap, y + size + 135, "Swivel detail", 31)
board.save(sys.argv[1])
board.thumbnail((1450, 1000))
board.save("review.png")
