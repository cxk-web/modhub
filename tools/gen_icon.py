#!/usr/bin/env python3
"""Generate crisp multi-resolution Dark-Glass ModHub icon (assets/modhub.ico & preview PNG)."""
import math
import os
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS_DIR = os.path.join(ROOT, "assets")
ICO_PATH = os.path.join(ASSETS_DIR, "modhub.ico")
PREVIEW_PATH = os.path.join(ASSETS_DIR, "modhub_preview.png")

S = 1024


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_rgb(c1, c2, t):
    t = max(0.0, min(1.0, t))
    return (
        int(lerp(c1[0], c2[0], t)),
        int(lerp(c1[1], c2[1], t)),
        int(lerp(c1[2], c2[2], t)),
    )


def make_diag_gradient(size, c_tl, c_br, alpha=255):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    px = img.load()
    denom = float(2 * (size - 1))
    for y in range(size):
        for x in range(size):
            t = (x + y) / denom
            r, g, b = lerp_rgb(c_tl, c_br, t)
            px[x, y] = (r, g, b, alpha)
    return img


def make_radial_glow(size, cx, cy, radius, rgb, max_alpha):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    px = img.load()
    r2 = float(radius * radius)
    x0 = max(0, int(cx - radius))
    x1 = min(size, int(cx + radius) + 1)
    y0 = max(0, int(cy - radius))
    y1 = min(size, int(cy + radius) + 1)
    for y in range(y0, y1):
        dy2 = (y - cy) * (y - cy)
        for x in range(x0, x1):
            d2 = (x - cx) * (x - cx) + dy2
            if d2 < r2:
                k = 1.0 - math.sqrt(d2) / radius
                a = int(max_alpha * (k * k))
                if a > 0:
                    px[x, y] = (rgb[0], rgb[1], rgb[2], a)
    return img


def draw_capsule(d, p1, p2, r):
    """Draw a mathematically seamless rounded-cap thick segment between p1 and p2."""
    x1, y1 = p1
    x2, y2 = p2
    dx, dy = x2 - x1, y2 - y1
    dist = math.hypot(dx, dy)
    if dist > 0:
        nx, ny = -dy / dist * r, dx / dist * r
        d.polygon([
            (x1 + nx, y1 + ny),
            (x2 + nx, y2 + ny),
            (x2 - nx, y2 - ny),
            (x1 - nx, y1 - ny),
        ], fill=255)
    d.ellipse([x1 - r, y1 - r, x1 + r, y1 + r], fill=255)
    d.ellipse([x2 - r, y2 - r, x2 + r, y2 + r], fill=255)


def draw_m_emblem_mask(size):
    """Draw seamless geometric 'M' monogram using continuous rounded capsules."""
    mask = Image.new("L", (size, size), 0)
    d = ImageDraw.Draw(mask)

    r = 52
    lx = 274
    rx = S - 274
    top_y = 310
    bot_y = 718
    cx = S // 2
    mid_y = 576

    draw_capsule(d, (lx, bot_y), (lx, top_y), r)
    draw_capsule(d, (lx, top_y), (cx, mid_y), r)
    draw_capsule(d, (cx, mid_y), (rx, top_y), r)
    draw_capsule(d, (rx, top_y), (rx, bot_y), r)
    return mask


def build_icon():
    os.makedirs(ASSETS_DIR, exist_ok=True)
    canvas = Image.new("RGBA", (S, S), (0, 0, 0, 0))

    # 1. Rounded squircle base mask
    pad = 40
    rad = 228
    base_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(base_mask).rounded_rectangle([pad, pad, S - pad, S - pad], radius=rad, fill=255)

    # Dark-glass background gradient
    bg = make_diag_gradient(S, (28, 31, 48), (13, 15, 24), alpha=255)
    # Ambient purple (top-left) & cyan (bottom-right) glass glows
    glow_tl = make_radial_glow(S, 240, 210, 480, (139, 108, 255), 115)
    glow_br = make_radial_glow(S, 790, 810, 460, (118, 235, 255), 85)
    bg = Image.alpha_composite(bg, glow_tl)
    bg = Image.alpha_composite(bg, glow_br)

    # Top glass specular sheen
    sheen = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(sheen).ellipse([pad - 120, pad - 240, S - pad + 120, 420], fill=(255, 255, 255, 22))
    bg = Image.alpha_composite(bg, sheen)

    # Composite clipped dark-glass body onto canvas
    bg.putalpha(base_mask)
    canvas = Image.alpha_composite(canvas, bg)

    # 2. Luminous purple-to-cyan border ring
    outer_mask = base_mask
    inner_mask = Image.new("L", (S, S), 0)
    b_w = 24
    ImageDraw.Draw(inner_mask).rounded_rectangle(
        [pad + b_w, pad + b_w, S - pad - b_w, S - pad - b_w],
        radius=rad - b_w + 4,
        fill=255,
    )
    ring_mask = Image.new("L", (S, S), 0)
    om_px, im_px, rm_px = outer_mask.load(), inner_mask.load(), ring_mask.load()
    for y in range(S):
        for x in range(S):
            v = om_px[x, y] - im_px[x, y]
            if v > 0:
                rm_px[x, y] = v

    border_grad = make_diag_gradient(S, (158, 122, 255), (118, 235, 255), alpha=255)
    border_grad.putalpha(ring_mask)
    canvas = Image.alpha_composite(canvas, border_grad)

    # 3. Bold 'M' Monogram with neon glow
    m_mask = draw_m_emblem_mask(S)

    # Glow behind 'M'
    m_glow = Image.new("RGBA", (S, S), (139, 108, 255, 0))
    glow_fill = make_diag_gradient(S, (150, 112, 255), (118, 235, 255), alpha=185)
    glow_fill.putalpha(m_mask.point(lambda p: int(p * 0.72)))
    m_glow = glow_fill.filter(ImageFilter.GaussianBlur(radius=30))
    canvas = Image.alpha_composite(canvas, m_glow)

    # Crisp gradient 'M' foreground (top-left vivid purple -> bottom-right vivid cyan)
    m_fg = make_diag_gradient(S, (176, 134, 255), (102, 236, 255), alpha=255)
    m_fg.putalpha(m_mask)
    canvas = Image.alpha_composite(canvas, m_fg)

    # 4. Central Hub Core Diamond below the V-apex (represents unified multi-game core)
    cx = S // 2
    dy = 730
    dr = 54
    core_layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    cd = ImageDraw.Draw(core_layer)
    # Soft cyan halo
    halo = make_radial_glow(S, cx, dy, 120, (118, 235, 255), 145)
    canvas = Image.alpha_composite(canvas, halo)

    # Outer cyan diamond
    cd.polygon([(cx, dy - dr), (cx + dr, dy), (cx, dy + dr), (cx - dr, dy)], fill=(118, 235, 255, 255))
    # Bright inner white-cyan core
    ir = 24
    cd.polygon([(cx, dy - ir), (cx + ir, dy), (cx, dy + ir), (cx - ir, dy)], fill=(235, 252, 255, 255))
    canvas = Image.alpha_composite(canvas, core_layer)

    # Save 256x256 preview PNG
    preview = canvas.resize((256, 256), Image.Resampling.LANCZOS)
    preview.save(PREVIEW_PATH, format="PNG")

    # Save multi-size Windows ICO (256 down to 16)
    sizes = [(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (24, 24), (16, 16)]
    canvas.save(ICO_PATH, format="ICO", sizes=sizes)
    print(f"[icon] Generated {ICO_PATH} ({os.path.getsize(ICO_PATH):,} B) & {PREVIEW_PATH}")


if __name__ == "__main__":
    build_icon()
