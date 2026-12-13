# Writes layered character PSDs with psd-tools (MIT), drawn from shapes only.
#   python -I make_psd.py sample <out.psd>   the PSD-import sample (由紀, 2 outfits x 3 faces)
#   python -I make_psd.py fixture <out.psd>  a tiny test document (groups, hidden, clipping, unicode)
import sys
from PIL import Image, ImageDraw
from psd_tools import PSDImage
from psd_tools.api.layers import PixelLayer, Group
from psd_tools.constants import Compression

S = 2  # supersampling

def canvas(w, h):
    return Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))

def done(img, w, h):
    out = img.resize((w, h), Image.LANCZOS)
    # Transparent pixels keep no colour, as a painting program leaves them.
    pixels = out.load()
    for y in range(h):
        for x in range(w):
            if pixels[x, y][3] == 0:
                pixels[x, y] = (0, 0, 0, 0)
    return out

def crop(img):
    box = img.getbbox()
    if box is None:
        return img.crop((0, 0, 1, 1)), 0, 0
    return img.crop(box), box[1], box[0]

def add(parent, psd, name, img, visible=True, opacity=255, clip=False, compression=Compression.RLE):
    part, top, left = crop(img)
    layer = PixelLayer.frompil(part, psd, "Layer", top, left, compression)
    layer.name = name  # the Unicode name (luni), an ASCII fallback in the record
    layer.visible = visible
    layer.opacity = opacity
    if clip:
        layer.clipping = True
    parent.append(layer)
    return layer

def group(parent, psd, name, visible=True):
    g = Group.new(psd, "Group", open_folder=True)
    g.name = name
    # Group.new appends to psd; move it under parent when nested
    if parent is not psd:
        psd.remove(g)
        parent.append(g)
    g.visible = visible
    return g

def save(psd, path):
    # The merged image (what viewers without layers show), RLE-compressed.
    record = psd._record
    raw = record.image_data.get_data(record.header, split=True)
    record.image_data.compression = Compression.RLE
    record.image_data.set_data(raw, record.header)
    psd.save(path)

def sample(path):
    W, H = 360, 840
    psd = PSDImage.new("RGBA", (W, H))
    def draw(fn):
        img = canvas(W, H); d = ImageDraw.Draw(img); fn(d, lambda v: int(v * S)); return done(img, W, H)
    skin = (247, 226, 214, 255); hair = (52, 40, 58, 255); hair2 = (78, 60, 86, 255)
    navy = (34, 44, 74, 255); white = (240, 242, 248, 255); red = (196, 58, 70, 255)
    hoodie = (232, 150, 120, 255); jeans = (70, 96, 140, 255)
    add(psd, psd, "hair back", draw(lambda d, p: d.rounded_rectangle((p(95), p(75), p(265), p(380)), radius=p(75), fill=hair)))
    def body(d, p):
        d.rounded_rectangle((p(142), p(590), p(172), p(800)), radius=p(13), fill=skin)
        d.rounded_rectangle((p(187), p(590), p(217), p(800)), radius=p(13), fill=skin)
        d.rounded_rectangle((p(90), p(300), p(125), p(500)), radius=p(17), fill=skin)
        d.rounded_rectangle((p(235), p(300), p(270), p(500)), radius=p(17), fill=skin)
        d.rounded_rectangle((p(165), p(240), p(195), p(300)), radius=p(10), fill=skin)
        d.ellipse((p(117), p(100), p(243), p(260)), fill=skin)
    add(psd, psd, "body", draw(body), compression=Compression.ZIP)
    outfit = group(psd, psd, "*outfit")
    def school(d, p):
        d.polygon([(p(115), p(480)), (p(245), p(480)), (p(280), p(620)), (p(80), p(620))], fill=navy)
        d.rounded_rectangle((p(117), p(280), p(243), p(500)), radius=p(35), fill=white)
        d.rounded_rectangle((p(90), p(295), p(125), p(480)), radius=p(17), fill=white)
        d.rounded_rectangle((p(235), p(295), p(270), p(480)), radius=p(17), fill=white)
        d.polygon([(p(125), p(292)), (p(235), p(292)), (p(215), p(350)), (p(180), p(380)), (p(145), p(350))], fill=navy)
        d.polygon([(p(160), p(345)), (p(200), p(345)), (p(215), p(380)), (p(180), p(365)), (p(145), p(380))], fill=red)
        d.rounded_rectangle((p(135), p(760), p(175), p(820)), radius=p(10), fill=(30, 30, 36, 255))
        d.rounded_rectangle((p(185), p(760), p(225), p(820)), radius=p(10), fill=(30, 30, 36, 255))
    def casual(d, p):
        d.rounded_rectangle((p(130), p(470), p(178), p(800)), radius=p(14), fill=jeans)
        d.rounded_rectangle((p(182), p(470), p(230), p(800)), radius=p(14), fill=jeans)
        d.rounded_rectangle((p(110), p(280), p(250), p(520)), radius=p(40), fill=hoodie)
        d.rounded_rectangle((p(86), p(295), p(128), p(500)), radius=p(19), fill=hoodie)
        d.rounded_rectangle((p(232), p(295), p(274), p(500)), radius=p(19), fill=hoodie)
        d.line([(p(165), p(300)), (p(160), p(360))], fill=(255, 255, 255, 255), width=p(3))
        d.line([(p(195), p(300)), (p(200), p(360))], fill=(255, 255, 255, 255), width=p(3))
        d.rounded_rectangle((p(130), p(770), p(180), p(820)), radius=p(12), fill=(240, 240, 240, 255))
        d.rounded_rectangle((p(180), p(770), p(230), p(820)), radius=p(12), fill=(240, 240, 240, 255))
    add(outfit, psd, "school", draw(school), compression=Compression.ZIP)
    add(outfit, psd, "casual", draw(casual), visible=False, compression=Compression.ZIP)
    face = group(psd, psd, "*face")
    eye = (64, 84, 132, 255)
    def eyes_open(d, p):
        for ex in (152, 208):
            d.ellipse((p(ex - 11), p(190), p(ex + 11), p(210)), fill=eye)
            d.ellipse((p(ex - 4), p(193), p(ex + 2), p(199)), fill=(255, 255, 255, 230))
    def mouth_smile(d, p):
        d.arc((p(170), p(220), p(190), p(233)), 20, 160, fill=(190, 110, 110, 255), width=p(2))
    def cheeks(d, p):
        d.ellipse((p(135), p(210), p(150), p(218)), fill=(240, 170, 170, 140))
        d.ellipse((p(210), p(210), p(225), p(218)), fill=(240, 170, 170, 140))
    normal = group(face, psd, "normal")
    add(normal, psd, "eyes", draw(eyes_open))
    add(normal, psd, "mouth", draw(mouth_smile))
    add(normal, psd, "cheeks", draw(cheeks), opacity=200)
    blink = group(normal, psd, "blink", visible=False)
    add(blink, psd, "half", draw(lambda d, p: [d.chord((p(ex - 11), p(193), p(ex + 11), p(213)), 0, 180, fill=eye) for ex in (152, 208)]))
    add(blink, psd, "closed", draw(lambda d, p: [d.arc((p(ex - 11), p(192), p(ex + 11), p(208)), 20, 160, fill=eye, width=p(3)) for ex in (152, 208)]))
    mouth = group(normal, psd, "mouth", visible=False)
    add(mouth, psd, "ajar", draw(lambda d, p: d.ellipse((p(174), p(222), p(186), p(230)), fill=(170, 80, 90, 255))))
    add(mouth, psd, "open", draw(lambda d, p: d.ellipse((p(172), p(220), p(188), p(234)), fill=(170, 80, 90, 255))))
    smile = group(face, psd, "smile", visible=False)
    add(smile, psd, "eyes", draw(lambda d, p: [d.arc((p(ex - 11), p(192), p(ex + 11), p(212)), 200, 340, fill=eye, width=p(3)) for ex in (152, 208)]))
    add(smile, psd, "mouth", draw(lambda d, p: d.chord((p(168), p(216), p(192), p(236)), 0, 180, fill=(190, 90, 100, 255))))
    add(smile, psd, "cheeks", draw(cheeks), opacity=230)
    surprised = group(face, psd, "surprised", visible=False)
    add(surprised, psd, "eyes", draw(lambda d, p: [d.ellipse((p(ex - 12), p(186), p(ex + 12), p(212)), fill=eye, outline=(40, 50, 80, 255), width=p(1)) for ex in (152, 208)]))
    add(surprised, psd, "mouth", draw(lambda d, p: d.ellipse((p(174), p(220), p(186), p(236)), fill=(170, 80, 90, 255))))
    def front(d, p):
        d.pieslice((p(107), p(75), p(253), p(235)), 180, 360, fill=hair2)
        for x in (150, 172, 195, 215):
            d.polygon([(p(x - 13), p(145)), (p(x + 13), p(145)), (p(x), p(180))], fill=hair2)
        d.rounded_rectangle((p(102), p(150), p(127), p(320)), radius=p(12), fill=hair2)
        d.rounded_rectangle((p(233), p(150), p(258), p(320)), radius=p(12), fill=hair2)
        d.rounded_rectangle((p(210), p(125), p(235), p(133)), radius=p(3), fill=(140, 190, 240, 255))
    add(psd, psd, "hair front", draw(front), compression=Compression.ZIP)
    add(psd, psd, "#sketch", draw(lambda d, p: d.rectangle((p(0), p(0), p(360), p(840)), outline=(255, 0, 0, 255), width=p(2))), visible=False, compression=Compression.ZIP_WITH_PREDICTION)
    save(psd, path)

def fixture(path):
    W, H = 64, 96
    psd = PSDImage.new("RGBA", (W, H))
    def solid(box, color):
        img = Image.new("RGBA", (W, H), (0, 0, 0, 0)); ImageDraw.Draw(img).rectangle(box, fill=color); return img
    add(psd, psd, "base", solid((8, 8, 55, 87), (200, 200, 200, 255)))
    add(psd, psd, "shade", solid((0, 40, 63, 95), (0, 0, 255, 255)), clip=True, opacity=128)
    sets = group(psd, psd, "*表情")
    add(sets, psd, "笑顔", solid((20, 20, 43, 30), (255, 0, 0, 255)))
    add(sets, psd, "怒り", solid((20, 20, 43, 30), (0, 255, 0, 255)), visible=False)
    add(psd, psd, "hidden note", solid((0, 0, 10, 10), (255, 255, 0, 255)), visible=False)
    save(psd, path)

{"sample": sample, "fixture": fixture}[sys.argv[1]](sys.argv[2])
