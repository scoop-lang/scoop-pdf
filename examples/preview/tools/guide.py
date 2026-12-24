"""Regenerate the bundled PDF fixture with Python 3 and reportlab 4.4.10."""

from math import cos, pi
from pathlib import Path

from reportlab.lib.colors import HexColor
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.cidfonts import UnicodeCIDFont
from reportlab.pdfgen.canvas import Canvas


OUTPUT = Path(__file__).parents[1] / "src" / "guide.pdf"
INK, BLUE, LIGHT, RED = "#17354A", "#166585", "#82C7C7", "#DF633D"
WHITE, RULE, MUTED = "#FFFFFF", "#CEDDDD", "#526D7B"
SANS, BOLD, SONG = "Helvetica", "Helvetica-Bold", "STSong-Light"


def text(x, y, s, size=13, ink=INK, font=SONG):
    paper.setFillColor(HexColor(ink))
    paper.setFont(font, size)
    paper.drawString(x, y, s)


def box(x, y, w, h, ink):
    paper.setFillColor(HexColor(ink))
    paper.rect(x, y, w, h, fill=1, stroke=0)


def dot(x, y, radius, ink):
    paper.setFillColor(HexColor(ink))
    paper.circle(x, y, radius, fill=1, stroke=0)


def shape(ink, first, *segments, width=0):
    path = paper.beginPath()
    path.moveTo(*first)
    for s in segments:
        if len(s) == 6:
            path.curveTo(*s)
        else:
            path.lineTo(*s)
    if width:
        paper.setStrokeColor(HexColor(ink))
        paper.setLineWidth(width)
        paper.drawPath(path)
    else:
        path.close()
        paper.setFillColor(HexColor(ink))
        paper.drawPath(path, fill=1, stroke=0)


def coast():
    paper.saveState()
    paper.translate(44, 224)
    box(0, 0, 548, 305, "#FAEACF")
    dot(401, 203, 54, "#F47A4F")
    for x, y, size in [(299, 229, 9), (317, 245, 6), (263, 218, 7), (459, 264, 5)]:
        shape(
            INK, (x - size, y + size / 2), (x, y), (x + size, y + size / 2), width=1.6
        )
    # Successive headlands, remote island and tidal flats
    shape(
        "#97B8AD",
        (0, 172),
        (91, 217, 141, 131, 220, 150),
        (292, 172, 305, 149, 354, 143),
        (382, 132),
        (0, 132),
    )
    shape("#76A7A2", (444, 129), (489, 160, 518, 154, 548, 176), (548, 125))
    box(0, 0, 548, 132, "#51B0B5")
    shape("#2D93A6", (0, 115), (134, 110, 440, 112, 548, 118), (548, 0), (0, 0))
    shape("#15728C", (0, 85), (148, 113, 356, 77, 548, 106), (548, 0), (0, 0))
    shape("#0D526C", (0, 0), (0, 68), (127, 108, 244, 49, 548, 73), (548, 0))
    for x, y, w in [
        (330, 127, 132),
        (350, 120, 56),
        (423, 120, 38),
        (378, 113, 50),
        (402, 106, 33),
        (349, 106, 31),
        (383, 99, 20),
        (365, 94, 45),
        (392, 89, 22),
        (241, 123, 35),
        (459, 103, 17),
    ]:
        box(x, y, w, 1.8, "#FBE9BE")
    for x, y, w in [
        (105, 40, 74),
        (295, 64, 67),
        (243, 46, 33),
        (299, 52, 26),
        (436, 29, 48),
        (77, 32, 52),
        (186, 63, 24),
        (464, 35, 13),
    ]:
        box(x, y, w, 1.3, "#64B1BC")
    # Lighthouse, lantern room and observation deck
    shape("#FFFAED", (107, 149), (117, 231), (138, 231), (148, 149))
    shape(RED, (112, 190), (114, 208), (141, 208), (143, 190))
    shape("#F1CAA4", (133, 152), (132, 231), (138, 231), (148, 151))
    box(109, 229, 37, 5, INK)
    box(116, 234, 23, 15, INK)
    box(119, 235, 9, 12, "#FFDC7A")
    box(130, 235, 6, 12, "#FFD169")
    box(126, 253, 2, 11, INK)
    shape(RED, (111, 249), (127, 260), (144, 249))
    box(120, 168, 5, 9, INK)
    box(120, 214, 5, 7, INK)
    box(71, 159, 34, 15, WHITE)
    shape(RED, (66, 174), (88, 186), (110, 174))
    shape(
        "#244A55",
        (0, 77),
        (0, 178),
        (35, 202, 51, 147, 88, 159),
        (128, 169, 147, 153, 173, 146),
        (219, 136),
        (233, 121),
        (273, 109),
        (194, 106),
        (165, 99),
        (138, 99),
        (60, 74),
    )
    shape(
        "#113748",
        (0, 52),
        (0, 139),
        (78, 149, 80, 103, 142, 106),
        (166, 101),
        (139, 88),
        (66, 79),
    )
    shape(INK, (548, 0), (358, 0), (436, 21), (479, 21), (501, 35), (548, 39))
    # A sloop in the foreground
    shape("#FDF5D8", (317, 77), (338, 116), (338, 77))
    shape("#FFF5E0", (342, 77), (342, 107), (360, 77))
    shape("#EC7958", (312, 74), (365, 74), (355, 67), (322, 67))
    paper.restoreState()


def start(n, name, title, subtitle):
    paper.bookmarkPage(str(n))
    paper.addOutlineEntry(title, str(n))
    text(44, 690, "COASTAL FIELD NOTES", 10, BLUE, BOLD)
    text(456, 690, name, 10, BLUE, SANS)
    box(44, 675, 548, 0.8, RULE)
    text(43, 608, title, 44)
    text(45, 571, subtitle, 15, MUTED)


def finish(n, next_page, target):
    box(44, 73, 548, 0.7, RULE)
    text(44, 43, f"0{n}    /    03", 11, BLUE, BOLD)
    text(456, 43, next_page, 13, BLUE)
    shape(BLUE, (578, 48), (591, 48), (585, 53), width=1.25)
    shape(BLUE, (591, 48), (585, 43), width=1.25)
    paper.linkRect("", str(target), (452, 31, 592, 64), thickness=0)
    paper.showPage()


def cover():
    start(1, "01   /   THE SHORE", "潮汐手记", "沿着水线，读一读海岸留下的时间。")
    coast()
    text(44, 190, "01   /   THE TURN OF THE TIDE", 10, RED, BOLD)
    text(44, 153, "海水退去的地方", 23)
    text(
        44, 119, "潮水每天往返于岸边。湿沙与干沙相遇的那条线，标记了浪刚刚到过的地方。"
    )
    text(44, 95, "换一个时刻再来，同一块礁石会露出不同的轮廓。")
    finish(1, "阅读潮位曲线", 2)


def tide():
    start(
        2,
        "02   /   THE TIDE",
        "两次高潮之间",
        "横向是时间，纵向是相对水位。图中的读数只用来解释曲线。",
    )
    box(44, 279, 548, 250, "#EDF6F6")
    for y in range(329, 500, 40):
        box(68, y, 500, 0.6, RULE)
    waves = [(68 + i * 2, 409 - 74 * cos(4 * pi * i / 250)) for i in range(251)]
    shape("#9BCFD1", (68, 329), *waves, (568, 329))
    shape(BLUE, waves[0], *waves[1:], width=2)
    for i in [0, 62, 125, 188, 250]:
        x, y = waves[i]
        dot(x, y, 5, RED)
        text(x - 11, 307, f"{round(i * 24 / 250):02d}h", 10, MUTED, BOLD)
    for x in [178, 430]:
        text(x, 495, "高潮", 12, BLUE)
    text(306, 348, "低潮", 12, BLUE)
    text(44, 237, "02   /   READING A TIDE CURVE", 10, RED, BOLD)
    text(44, 201, "从波峰到波谷", 22)
    text(44, 169, "水位由低至高为涨潮，再由高至低为落潮。曲线越陡，水位变化越快。")
    text(44, 145, "沿着曲线从左向右移动，找一找水位相同、变化方向却相反的两个时刻。")
    text(44, 99, "示意曲线不代表实际潮汐预报。", 12, MUTED)
    finish(2, "填写观察记录", 3)


def record():
    start(
        3,
        "03   /   FIELD LOG",
        "岸边观察记录",
        "记下地点、时间和三个看得见的变化，再回来对照。",
    )
    text(44, 511, "03   /   THE TIDE LOG", 10, RED, BOLD)
    labels = [
        ("地点", "Location", "North Bay"),
        ("时间", "Time", "08:30"),
        ("记录", "Notes", "A new line in the sand."),
    ]
    for i, (title, name, value) in enumerate(labels):
        y = 438 - i * 79
        text(44, y + 8, title, 15)
        paper.acroForm.textfield(
            name=name,
            value=value,
            x=112,
            y=y,
            width=480,
            height=35,
            fontSize=13,
            borderColor=HexColor(RULE),
            textColor=HexColor(INK),
            fillColor=HexColor("#F3F8F8"),
        )
    text(44, 211, "发现", 15)
    for i, title in enumerate(["贝壳", "海藻", "鸟类"]):
        x = 112 + 150 * i
        paper.acroForm.checkbox(
            name=f"Spot{i}",
            x=x,
            y=209,
            size=17,
            checked=(i == 1),
            borderColor=HexColor(BLUE),
            fillColor=HexColor(WHITE),
            textColor=HexColor(BLUE),
        )
        text(x + 28, 212, title)
    text(44, 146, "试着再画下远处的灯塔、船帆，或一小段水线。", 15, MUTED)
    finish(3, "回到手记封面", 1)


if __name__ == "__main__":
    pdfmetrics.registerFont(UnicodeCIDFont(SONG))
    paper = Canvas(str(OUTPUT), pagesize=(636, 736), invariant=True)
    paper.setAuthor("Scoop PDF")
    paper.setTitle("潮汐手记")
    cover()
    tide()
    record()
    paper.save()
