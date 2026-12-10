"""生成 Inno Setup 安装向导用的图片素材。

产出：
  assets/wizard-large.bmp/.png  左侧横幅 164x314（仅 classic 风格使用）
  assets/wizard-small.png       右上角标 159x159（透明底，256 级 alpha）

小图必须是带 alpha 的 PNG —— 之前的实现把它 convert("RGB") 存成 bmp，
透明区域被压成黑色，安装向导右上角就出现了一块黑方框。
"""
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "installer", "assets")
os.makedirs(OUT, exist_ok=True)

# 版本号单一真源：根目录 VERSION.txt
with open(os.path.join(ROOT, "VERSION.txt"), "r", encoding="utf-8") as fh:
    VERSION = fh.read().strip()

LOGO = os.path.join(ROOT, "leap.png")
FONT_BD = "C:/Windows/Fonts/msyhbd.ttc"
FONT_RG = "C:/Windows/Fonts/msyh.ttc"

# 品牌色（与 .tmp_mockup/pages.html 一致）
ORANGE_HI = (255, 176, 32)   # #FFB020
ORANGE_LO = (255, 138, 0)    # #FF8A00


# --------------------------------------------------------------------------
# 右上角小图：直接用 leap.png（品牌原图）缩放，只把四角裁成圆角。
#
# 早先这里是按设计稿重画了一遍「橙色渐变方块 + 白色对勾」，虽然看着像，
# 但和真正发布出去的图标并不是同一张图 —— 用户一眼就能看出对勾的角度、
# 渐变方向、边缘光晕都不一样。品牌图标只有一个真源：根目录 leap.png。
# --------------------------------------------------------------------------
def make_small_image(path):
    # 250% DPI 时图像区正好 159x159，用这个尺寸最清晰
    S = 159
    SS = 4                       # 超采样
    PX = S * SS
    radius = PX * 11 / 56        # 与设计稿一致：56px 方块对应 11px 圆角

    if not os.path.exists(LOGO):
        raise SystemExit("缺少品牌图标：%s" % LOGO)

    # leap.png 是不透明的满幅橙色方块，缩放后按圆角裁切，
    # 让四角透出安装向导背景（与设计稿的圆角卡片一致）。
    tile = Image.open(LOGO).convert("RGBA").resize((PX, PX), Image.LANCZOS)

    mask = Image.new("L", (PX, PX), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, PX - 1, PX - 1], radius=radius, fill=255)
    tile.putalpha(mask)

    tile = tile.resize((S, S), Image.LANCZOS)
    tile.save(path)
    print(os.path.basename(path), tile.size, tile.mode, os.path.getsize(path))


# --------------------------------------------------------------------------
# 左侧横幅（classic 风格回退用；modern 风格不显示）
# --------------------------------------------------------------------------
def make_large_image(bmp_path, png_path):
    W, H = 164, 314
    SS = 4
    BW, BH = W * SS, H * SS
    TOP = (9, 14, 28)
    BOT = (26, 43, 96)

    banner = Image.new("RGB", (BW, BH), TOP)
    d = ImageDraw.Draw(banner, "RGBA")

    for y in range(BH):
        t = (y / (BH - 1)) ** 1.8
        c = tuple(int(TOP[i] + (BOT[i] - TOP[i]) * t) for i in range(3))
        d.line([(0, y), (BW, y)], fill=c)

    for (x1, y1), (x2, y2) in [
        ((0.08, 0.05), (0.52, 0.13)), ((0.52, 0.13), (0.94, 0.07)),
        ((0.52, 0.13), (0.26, 0.20)), ((0.52, 0.13), (0.82, 0.19)),
    ]:
        d.line([(x1 * BW, y1 * BH), (x2 * BW, y2 * BH)], fill=(147, 197, 253, 45), width=3 * SS)
    for (x, y) in [(0.08, 0.05), (0.52, 0.13), (0.94, 0.07), (0.26, 0.20), (0.82, 0.19)]:
        r = 2.6 * SS
        d.ellipse([x * BW - r, y * BH - r, x * BW + r, y * BH + r], fill=(147, 197, 253, 110))

    CARD = 92 * SS
    cx = (BW - CARD) // 2
    cy = 30 * SS
    d.rounded_rectangle([cx, cy, cx + CARD, cy + CARD], radius=20 * SS, fill=(255, 255, 255, 255))
    if os.path.exists(LOGO):
        pad = 10 * SS
        logo = Image.open(LOGO).convert("RGBA").resize((CARD - 2 * pad, CARD - 2 * pad), Image.LANCZOS)
        banner.paste(logo, (cx + pad, cy + pad), logo)

    f_leap = ImageFont.truetype(FONT_BD, 46 * SS)
    f_sub = ImageFont.truetype(FONT_RG, 19 * SS)
    f_ver = ImageFont.truetype(FONT_RG, 12 * SS)
    f_foot = ImageFont.truetype(FONT_RG, 10 * SS)

    def center(text, font, y, fill):
        box = d.textbbox((0, 0), text, font=font)
        d.text(((BW - (box[2] - box[0])) / 2 - box[0], y), text, font=font, fill=fill)

    center("leap", f_leap, 146 * SS, (255, 255, 255, 255))
    center("思维导图", f_sub, 208 * SS, (191, 219, 254, 255))
    d.line([(48 * SS, 244 * SS), (116 * SS, 244 * SS)], fill=(96, 132, 200, 140), width=1 * SS)
    center("v" + VERSION, f_ver, 252 * SS, (147, 197, 253, 255))
    center("GPL-3.0 · 开源", f_foot, 276 * SS, (120, 148, 190, 255))

    banner = banner.resize((W, H), Image.LANCZOS).convert("RGB")
    banner.save(bmp_path)
    banner.save(png_path)
    print(os.path.basename(bmp_path), banner.size, os.path.getsize(bmp_path))


make_large_image(os.path.join(OUT, "wizard-large.bmp"), os.path.join(OUT, "wizard-large.png"))
make_small_image(os.path.join(OUT, "wizard-small.png"))

# 清掉会误导的旧产物（黑底小图）
stale = os.path.join(OUT, "wizard-small.bmp")
if os.path.exists(stale):
    os.remove(stale)
    print("removed stale wizard-small.bmp")
