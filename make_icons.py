# Draws the provisional YaSimsim icon (sesame drop with a keyhole on the brand gradient) at 1024 px
# and writes icon.png / icon.ico / 32x32.png / 128x128.png for Tauri.
import os
from PIL import Image, ImageDraw
HERE = os.path.dirname(os.path.abspath(__file__))
S = 1024
def grad():
    im = Image.new("RGB", (S, S))
    a, b, c = (0x6C, 0x3B, 0xEF), (0x3B, 0x82, 0xF6), (0x19, 0xC9, 0xEB)
    px = im.load()
    for y in range(S):
        for x in range(S):
            t = (x + y) / (2 * S)
            if t < .55: u = t / .55; col = tuple(int(a[i] + (b[i] - a[i]) * u) for i in range(3))
            else: u = (t - .55) / .45; col = tuple(int(b[i] + (c[i] - b[i]) * u) for i in range(3))
            px[x, y] = col
    return im
bg = grad().convert("RGBA")
mask = Image.new("L", (S, S), 0); ImageDraw.Draw(mask).rounded_rectangle((0, 0, S - 1, S - 1), 230, fill=255)
icon = Image.new("RGBA", (S, S), (0, 0, 0, 0)); icon.paste(bg, (0, 0), mask)
d = ImageDraw.Draw(icon)
# drop
pts = []
import math
cx, cy, r = 512, 600, 250
for i in range(181):
    t = math.radians(i * 2)
    x = cx + r * math.sin(t); y = cy - r * math.cos(t)
    pts.append((x, y))
d.polygon([(512, 150)] + [p for p in pts if p[1] > cy - r * .55], fill=(255, 255, 255, 90))
d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(255, 255, 255, 90))
# keyhole
d.ellipse((512 - 72, 540 - 72, 512 + 72, 540 + 72), fill="white")
d.polygon([(512 - 46, 590), (512 + 46, 590), (512 + 72, 760), (512 - 72, 760)], fill="white")
out = os.path.join(HERE, "app", "icons")
icon.save(os.path.join(out, "icon.png"))
icon.resize((32, 32), Image.LANCZOS).save(os.path.join(out, "32x32.png"))
icon.resize((128, 128), Image.LANCZOS).save(os.path.join(out, "128x128.png"))
icon.resize((256, 256), Image.LANCZOS).save(os.path.join(out, "128x128@2x.png"))
icon.save(os.path.join(out, "icon.ico"), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
print("icons ok")
