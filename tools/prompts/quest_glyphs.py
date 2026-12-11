# Draw Quest-style replacements for the game's XBOX360_Prompts_* icons (32x32 cells in the Substitution atlases).
import json, os, sys, numpy as np
from PIL import Image, ImageDraw, ImageFont

SS = 4                      # supersampling
N = 32 * SS
# A bold sans font, found on the machine that runs this. Set BOVR_FONT to pick one yourself; the letters are small, so a
# different font gives slightly different letters (the surrounding shapes and every coordinate stay the same).
FONTS = [os.environ.get('BOVR_FONT', ''),
         '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf',
         '/usr/share/fonts/liberation/LiberationSans-Bold.ttf',
         'C:/Windows/Fonts/arialbd.ttf',
         '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf']
BOLD = next((p for p in FONTS if p and os.path.exists(p)), '')
TEAL = (86, 196, 214)       # the game's own outline colour for sticks / pads (sampled by eye from AnalogR / LB)
DARK = (22, 26, 30)
RIM = (200, 205, 212)
WHITE = (245, 245, 245)

def font(px):
    if not BOLD: raise SystemExit('No bold font found. Set BOVR_FONT to the path of a bold .ttf file.')
    return ImageFont.truetype(BOLD, px * SS)

def canvas(): return Image.new('RGBA', (N, N), (0, 0, 0, 0))

def centered_text(d, txt, f, cy, fill=WHITE, cx=N / 2):
    b = d.textbbox((0, 0), txt, font=f)
    d.text((cx - (b[0] + b[2]) / 2, cy - (b[1] + b[3]) / 2), txt, font=f, fill=fill)

def face(letter):
    # Quest face button: dark button, light rim, white letter
    im = canvas(); d = ImageDraw.Draw(im)
    d.ellipse((1 * SS, 1 * SS, 31 * SS, 31 * SS), fill=RIM)
    d.ellipse((3 * SS, 3 * SS, 29 * SS, 29 * SS), fill=DARK)
    centered_text(d, letter, font(19), N / 2 + 0.5 * SS)
    return im

def grip(side):
    # Quest grip (the side button the middle finger squeezes): a handle shape in the game's teal style
    im = canvas(); d = ImageDraw.Draw(im)
    d.rounded_rectangle((3 * SS, 2 * SS, 29 * SS, 30 * SS), radius=7 * SS, fill=DARK, outline=TEAL, width=2 * SS)
    centered_text(d, side, font(15), 11 * SS)
    centered_text(d, 'GRIP', font(8), 23 * SS, fill=TEAL)
    return im

def trigger(side):
    im = canvas(); d = ImageDraw.Draw(im)
    # index-finger trigger: a curved hook shape
    d.rounded_rectangle((3 * SS, 2 * SS, 29 * SS, 30 * SS), radius=7 * SS, fill=DARK, outline=TEAL, width=2 * SS)
    centered_text(d, side, font(15), 11 * SS)
    centered_text(d, 'TRIG', font(8), 23 * SS, fill=TEAL)
    return im

def menu(hold):
    # the left controller's menu button (three lines); Back = HOLD it
    im = canvas(); d = ImageDraw.Draw(im)
    d.ellipse((1 * SS, 1 * SS, 31 * SS, 31 * SS), fill=RIM)
    d.ellipse((3 * SS, 3 * SS, 29 * SS, 29 * SS), fill=DARK)
    top = 9 if not hold else 6
    for k in range(3):
        y = (top + k * (5 if not hold else 4.5)) * SS
        d.rounded_rectangle((9 * SS, y, 23 * SS, y + 2 * SS), radius=SS, fill=WHITE)
    if hold: centered_text(d, 'HOLD', font(6), 25.5 * SS, fill=TEAL)
    return im

def arrows(base, dirs):
    # the right stick (gadget select: hold the stick click / rest the left thumb, then flick) with direction arrows
    im = base.resize((N, N), Image.NEAREST).copy(); d = ImageDraw.Draw(im)
    s = 4.5 * SS
    tri = {'U': [(16, 0.5), (16 - 4.5, 6), (16 + 4.5, 6)], 'D': [(16, 31.5), (16 - 4.5, 26), (16 + 4.5, 26)],
           'L': [(0.5, 16), (6, 16 - 4.5), (6, 16 + 4.5)], 'R': [(31.5, 16), (26, 16 - 4.5), (26, 16 + 4.5)]}
    for k in dirs:
        d.polygon([(x * SS, y * SS) for x, y in tri[k]], fill=(255, 214, 64), outline=DARK)
    return im

def down(im): return im.resize((32, 32), Image.LANCZOS)

def brightness(crop):
    a = np.asarray(crop.convert('RGBA')).astype(float)
    lum = (a[..., :3].max(axis=2)) * (a[..., 3] / 255.0)
    return np.percentile(lum, 98)

def build(atlas_dir, rects):
    atlases = {}
    def crop(name):
        a, x1, y1, x2, y2 = rects[name]
        if a not in atlases: atlases[a] = Image.open(f'{atlas_dir}/{a}_raw.png').convert('RGBA')
        return atlases[a].crop((x1, y1, x2, y2))
    out = {}
    base = {'A': face('A'), 'B': face('B'), 'X': face('X'), 'Y': face('Y')}
    for L in 'ABXY':
        full = brightness(crop(f'XBOX360_Prompts_{L}'))
        icon = down(base[L])
        out[f'XBOX360_Prompts_{L}'] = icon
        for k in range(7):
            n = f'XBOX360_Prompts_{L}_Blink_{k}'
            f = min(1.0, brightness(crop(n)) / full)
            a = np.asarray(icon).astype(float); a[..., :3] *= f
            out[n] = Image.fromarray(a.clip(0, 255).astype('uint8'), 'RGBA')
    out['XBOX360_Prompts_LB'] = down(grip('L')); out['XBOX360_Prompts_RB'] = down(grip('R'))
    out['XBOX360_Prompts_LT'] = down(trigger('L')); out['XBOX360_Prompts_RT'] = down(trigger('R'))
    out['XBOX360_Prompts_Start'] = down(menu(False)); out['XBOX360_Prompts_Select'] = down(menu(True))
    rs = crop('XBOX360_Prompts_AnalogR')
    for n, dirs in {'Dpad': 'UDLR', 'Dpad_Up': 'U', 'Dpad_Down': 'D', 'Dpad_Left': 'L', 'Dpad_Right': 'R',
                    'Dpad_UpDown': 'UD', 'Dpad_RightLeft': 'LR'}.items():
        out[f'XBOX360_Prompts_{n}'] = down(arrows(rs, dirs))
    return out

if __name__ == '__main__':
    rects = json.load(open(sys.argv[1]))
    out = build(sys.argv[2], rects)
    S = 3; cols = 8; keys = sorted(out)
    W = Image.new('RGB', (cols * 110, ((len(keys) + cols - 1) // cols) * 120), (60, 60, 60)); dr = ImageDraw.Draw(W)
    for i, k in enumerate(keys):
        X = (i % cols) * 110; Y = (i // cols) * 120
        W.paste(out[k].resize((96, 96), Image.NEAREST), (X + 7, Y), out[k].resize((96, 96), Image.NEAREST))
        dr.text((X + 2, Y + 100), k.replace('XBOX360_Prompts_', ''), fill=(255, 255, 0))
    W.save(sys.argv[3])
