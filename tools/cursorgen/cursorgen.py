#!/usr/bin/env python3
"""cursorgen: build smooly's vector cursor themes.

Every cursor is drawn here as vector art on a 32-unit grid (the "Regular" size). From that
one description this script writes, for each theme in THEMES:

  cursors/<Theme>/svg/<role>.svg          vector masters (animated roles: <role>-NN.svg)
  cursors/<Theme>/svg/index.ini           hotspots and frame timing (read by the Linux app)
  cursors/<Theme>/<Size>/*.cur | *.ani    Windows cursors, Regular / Large / Extra-Large
  cursors/<Theme>/<Size>/install.inf      the same scheme, right-click "Install"-able

Each Windows file carries every size from 32 to 256 px, rendered straight from the
vectors, so Windows never has to enlarge a small bitmap: a bigger system cursor size, a
high-DPI screen or shake-to-locate all pick or shrink a large frame and stay sharp.

    python3 -m venv .venv && .venv/bin/pip install resvg-py pillow
    .venv/bin/python tools/cursorgen/cursorgen.py            # every theme
    .venv/bin/python tools/cursorgen/cursorgen.py Onyx Neon  # just these
    .venv/bin/python tools/cursorgen/cursorgen.py --preview out.png

The art is original. It follows the conventions every desktop shares (an arrow with a
contrasting rim and a soft shadow), without copying any vendor's cursor images.
"""
from __future__ import annotations

import io
import math
import os
import struct
import sys
from dataclasses import dataclass, field

import resvg_py
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "cursors")

# Frame sizes in every static .cur: each CursorBaseSize Windows asks for at 100-200 % DPI
# and the larger accessibility sizes, so the nearest frame is never smaller than asked.
STATIC_SIZES = [32, 40, 48, 56, 64, 72, 80, 96, 128, 160, 192, 256]
# Animated cursors repeat every size per frame, so they keep the common ones.
ANIM_SIZES = [32, 40, 48, 56, 64, 80, 96, 128]
# Regular / Large / Extra-Large: how much bigger the art is on the same canvas.
SIZE_FOLDERS = [("Regular", 1.0), ("Large", 1.2), ("Extra-Large", 1.4)]
BUSY_FRAMES = 18          # one turn of the spinner
FRAME_JIFFIES = 3         # 3/60 s = 50 ms a frame


# --------------------------------------------------------------------------- themes
@dataclass
class Theme:
    name: str
    blurb: str
    fill: tuple             # body: (top, bottom) colours; equal for a flat fill
    rim: str                # outline colour
    accent: str             # badges and the spinner arc
    rim_w: float = 1.25     # outline width, each side (design units)
    sharp: bool = False     # mitred corners instead of rounded ones
    shadow: float = 0.32    # drop shadow opacity (0 = none)
    glow: str = ""          # a coloured halo instead of a shadow
    track: str = ""         # spinner track colour (default: the body colour)
    badge_ink: str = "#ffffff"   # glyphs drawn on accent badges
    # Icon themes: role -> [Part, ...] drawn from an Iconify icon set (roles left out use
    # the built-in shapes above). Line icons are drawn in `rim` over a `fill` body, with a
    # `halo` around them so they read on any background.
    icons: dict | None = None
    halo: str = ""


THEMES = [
    Theme("Onyx", "Black arrow, white rim, soft shadow. The classic desktop look.",
          ("#1c1c1e", "#000000"), "#ffffff", "#0a84ff"),
    Theme("Pearl", "White arrow, dark rim, soft shadow.",
          ("#ffffff", "#ececf0"), "#141416", "#0a84ff"),
    Theme("Graphite", "Brushed dark grey with a light rim.",
          ("#5b5b61", "#232326"), "#f2f2f7", "#8e8e93"),
    Theme("Ocean", "Sky-to-deep-blue gradient, white rim.",
          ("#4cc3ff", "#1d4ed8"), "#ffffff", "#1d4ed8", track="#bfe6ff"),
    Theme("Rose", "Pink gradient, white rim.",
          ("#ff8fab", "#d6336c"), "#ffffff", "#c2255c", track="#ffd6e2"),
    Theme("Mint", "Fresh green gradient, white rim.",
          ("#5eead4", "#059669"), "#ffffff", "#047857", track="#c7f9ea"),
    Theme("Sunset", "Amber-to-orange gradient, white rim.",
          ("#ffd166", "#f3722c"), "#ffffff", "#e8590c", track="#ffe8b8"),
    Theme("Violet", "Lavender-to-purple gradient, white rim.",
          ("#c4b5fd", "#7c3aed"), "#ffffff", "#6d28d9", track="#e9e3ff"),
    Theme("Neon", "Black body with a glowing cyan edge.",
          ("#14141c", "#050508"), "#22d3ee", "#f472b6", glow="#22d3ee", shadow=0.0,
          track="#1f2937"),
    Theme("Contrast", "High-visibility yellow with a heavy black rim.",
          ("#ffe500", "#ffd000"), "#000000", "#000000", rim_w=1.6, sharp=True,
          shadow=0.25, badge_ink="#ffe500", track="#ffe500"),
]


# --------------------------------------------------------------------------- shapes
# A role is a stack of layers. Each layer draws its rim (outline) pass and then its body
# pass, so a badge sits cleanly over the arrow it belongs to. Coordinates are on the
# 32-unit Regular grid.
@dataclass
class Item:
    d: str                          # SVG path data
    paint: str = "body"             # body | accent | rim | white | red | ink | track
    stroke: float = 0.0             # 0 = a filled shape, else a stroked line this wide
    rim: bool = True                # gets an outline
    cap: str = "round"
    transform: str = ""


@dataclass
class Role:
    key: str            # theme key (install.inf [Strings] name)
    file: str           # Windows file name
    hotspot: tuple      # design units
    anchor: str         # corner (grows from top-left) | center
    layers: list = field(default_factory=list)
    frames: int = 1
    parts: list | None = None   # icon themes: the Iconify parts that replace `layers`
    shrink: float = 1.0  # draw the art smaller, about the hotspot (keeps Extra-Large on the canvas)


@dataclass
class Part:
    icon: str                       # "prefix:name" on Iconify
    box: tuple = (4, 4, 24)         # x, y, size on the 32-unit grid
    paint: str = "body"             # body | accent | red
    rot: float = 0.0                # degrees, about the icon's centre
    spin: bool = False              # turns once over the animation
    hot: str = ""                   # tl | bl | top | center: where the hotspot is found


_PAINT_ATTRS = ("fill", "stroke", "stroke-width", "stroke-linecap", "stroke-linejoin", "fill-rule",
                "stroke-miterlimit")
_SHAPES = {"path", "circle", "rect", "ellipse", "line", "polyline", "polygon"}


def _flatten(body: str):
    """An icon body as plain shapes with every inherited paint attribute made explicit."""
    import xml.etree.ElementTree as ET
    root = ET.fromstring(f'<g xmlns="http://www.w3.org/2000/svg">{body}</g>')
    out = []

    def walk(el, inh, tr):
        tag = el.tag.split("}")[-1]
        attrs = dict(inh)
        for k in _PAINT_ATTRS:
            if k in el.attrib:
                attrs[k] = el.attrib[k]
        op = float(el.attrib.get("opacity", "1")) * float(inh.get("opacity", "1"))
        attrs["opacity"] = str(op)
        t = (tr + " " + el.attrib["transform"]).strip() if "transform" in el.attrib else tr
        if tag in _SHAPES:
            geo = {k: v for k, v in el.attrib.items() if k not in _PAINT_ATTRS and k not in ("opacity", "transform", "style")}
            out.append((tag, geo, attrs, t))
        elif tag == "g":
            for c in el:
                walk(c, attrs, t)

    walk(root, {"fill": "currentColor"}, "")
    return out


class Icon:
    """One Iconify icon placed on the grid; drawn like an Item (outline pass, then body)."""
    rim = True

    def __init__(self, part: Part, frame: int, frames: int):
        import iconify
        ic = iconify.icon(part.icon)
        self.part = part
        self.paint = part.paint
        self.vw, self.vh = ic["width"], ic["height"]
        self.shapes = _flatten(ic["body"])
        x, y, sz = part.box
        self.k = sz / max(self.vw, self.vh)
        rot = part.rot + (frame * 360.0 / frames if part.spin else 0.0)
        self.transform = (f"translate({x:g} {y:g}) scale({self.k:.5f})"
                          + (f" rotate({rot:.2f} {self.vw / 2:g} {self.vh / 2:g})" if rot else ""))

    def svg(self, color: str, extra: float, rim_pass: bool, theme: Theme, alpha: float = 1.0) -> str:
        line = bool(theme.halo)                 # a line-icon theme
        grow = extra / self.k                   # outline width in icon units
        op = "" if alpha >= 1.0 else f' fill-opacity="{alpha:.2f}" stroke-opacity="{alpha:.2f}"'
        parts = []
        for tag, geo, a, tr in self.shapes:
            filled = a.get("fill", "currentColor") not in ("none", "transparent")
            stroked = a.get("stroke", "none") not in ("none", "transparent")
            sw = float(a.get("stroke-width", "1")) if stroked else 0.0
            closed = tag in ("circle", "rect", "ellipse", "polygon") or (tag == "path" and "z" in geo.get("d", "").lower())
            g = " ".join(f'{k}="{v}"' for k, v in geo.items())
            cap = a.get("stroke-linecap", "round")
            fr = f' fill-rule="{a["fill-rule"]}"' if "fill-rule" in a else ""
            t = f' transform="{tr}"' if tr else ""
            if rim_pass:
                fill = color if (filled or (line and closed)) else "none"
                w = sw + grow
                parts.append(f'<{tag} {g} fill="{fill}"{fr} stroke="{color}" stroke-width="{w:.3f}" '
                             f'stroke-linecap="{cap}" stroke-linejoin="round"{op}{t}/>')
                continue
            o = float(a.get("opacity", "1"))
            oa = f' opacity="{o:g}"' if o < 1 else ""
            def tint(v):
                return color if v in ("currentColor", "currentcolor", "#000", "#000000", "black") else v
            if line:
                body = color if closed else "none"
                ink = theme.rim
                fill = body if not filled else tint(a["fill"]) if a["fill"] not in ("currentColor",) else ink
                st = f' stroke="{ink}" stroke-width="{sw:g}" stroke-linecap="{cap}" stroke-linejoin="round"' if stroked else ""
                parts.append(f'<{tag} {g} fill="{fill}"{fr}{st}{oa}{t}/>')
            else:
                fill = tint(a["fill"]) if filled else "none"
                st = (f' stroke="{tint(a["stroke"])}" stroke-width="{sw:g}" stroke-linecap="{cap}" stroke-linejoin="round"'
                      if stroked else "")
                parts.append(f'<{tag} {g} fill="{fill}"{fr}{st}{oa}{t}/>')
        return f'<g transform="{self.transform}">' + "".join(parts) + "</g>"


def poly(pts, close=True):
    s = "M" + " L".join(f"{x:.3f},{y:.3f}" for x, y in pts)
    return s + (" Z" if close else "")


def circle(cx, cy, r):
    return (f"M{cx - r:.3f},{cy:.3f} a{r:.3f},{r:.3f} 0 1 0 {2 * r:.3f},0 "
            f"a{r:.3f},{r:.3f} 0 1 0 {-2 * r:.3f},0 Z")


def rrect(x, y, w, h, r):
    r = min(r, w / 2, h / 2)
    return (f"M{x + r:.3f},{y:.3f} H{x + w - r:.3f} A{r:.3f},{r:.3f} 0 0 1 {x + w:.3f},{y + r:.3f} "
            f"V{y + h - r:.3f} A{r:.3f},{r:.3f} 0 0 1 {x + w - r:.3f},{y + h:.3f} "
            f"H{x + r:.3f} A{r:.3f},{r:.3f} 0 0 1 {x:.3f},{y + h - r:.3f} "
            f"V{y + r:.3f} A{r:.3f},{r:.3f} 0 0 1 {x + r:.3f},{y:.3f} Z")


def arc(cx, cy, r, a0, a1):
    """An open arc from angle a0 to a1 (degrees, clockwise from 12 o'clock)."""
    def pt(a):
        t = math.radians(a)
        return cx + r * math.sin(t), cy - r * math.cos(t)
    (x0, y0), (x1, y1) = pt(a0), pt(a1)
    large = 1 if (a1 - a0) % 360 > 180 else 0
    return f"M{x0:.3f},{y0:.3f} A{r:.3f},{r:.3f} 0 {large} 1 {x1:.3f},{y1:.3f}"


TIP = (3.0, 2.5)    # where the arrow's point sits on the Regular grid
ARROW = [(0, 0), (0, 15.6), (3.7, 12.1), (6.3, 18.0), (8.9, 16.9), (6.4, 11.2), (11.2, 11.2)]


def arrow_layer():
    return [Item(poly([(TIP[0] + x, TIP[1] + y) for x, y in ARROW]))]


BADGE = (17.4, 18.2)   # centre of the small badge an arrow carries (help, progress, ...)
BADGE_R = 4.4


def badge_help():
    cx, cy = BADGE
    q = (f"M{cx - 1.55:.3f},{cy - 1.25:.3f} a1.6,1.6 0 1 1 2.35,1.42 "
         f"c-0.6,0.33 -0.8,0.65 -0.8,1.25")
    return [
        [Item(circle(cx, cy, BADGE_R), "accent")],
        [Item(q, "ink", stroke=1.15, rim=False), Item(circle(cx, cy + 2.55, 0.68), "ink", rim=False)],
    ]


def badge_no():
    cx, cy = BADGE
    r = BADGE_R
    return [
        [Item(circle(cx, cy, r), "white")],
        [Item(circle(cx, cy, r - 1.35), "red", stroke=1.45, rim=False),
         Item(poly([(cx - 2.15, cy - 2.15), (cx + 2.15, cy + 2.15)], close=False), "red",
              stroke=1.45, rim=False, cap="butt")],
    ]


def badge_pin():
    cx, cy = BADGE[0], BADGE[1] - 0.6
    d = (f"M{cx:.3f},{cy + 5.0:.3f} C{cx - 0.9:.3f},{cy + 3.7:.3f} {cx - 3.6:.3f},{cy + 1.2:.3f} "
         f"{cx - 3.6:.3f},{cy - 0.9:.3f} A3.6,3.6 0 1 1 {cx + 3.6:.3f},{cy - 0.9:.3f} "
         f"C{cx + 3.6:.3f},{cy + 1.2:.3f} {cx + 0.9:.3f},{cy + 3.7:.3f} {cx:.3f},{cy + 5.0:.3f} Z")
    return [[Item(d, "accent")], [Item(circle(cx, cy - 0.9, 1.3), "ink", rim=False)]]


def badge_person():
    cx, cy = BADGE
    body = (f"M{cx - 2.6:.3f},{cy + 2.7:.3f} C{cx - 2.6:.3f},{cy + 0.6:.3f} {cx - 1.3:.3f},{cy - 0.1:.3f} "
            f"{cx:.3f},{cy - 0.1:.3f} C{cx + 1.3:.3f},{cy - 0.1:.3f} {cx + 2.6:.3f},{cy + 0.6:.3f} "
            f"{cx + 2.6:.3f},{cy + 2.7:.3f} Z")
    return [[Item(circle(cx, cy, BADGE_R), "accent")],
            [Item(circle(cx, cy - 1.75, 1.35), "ink", rim=False), Item(body, "ink", rim=False)]]


def spinner(cx, cy, r, w, angle, sweep=120):
    """A ring with an accent arc; `angle` turns the arc."""
    return [
        [Item(circle(cx, cy, r), "track", stroke=w)],
        [Item(arc(cx, cy, r, angle, angle + sweep), "accent", stroke=w, rim=False)],
    ]


def double_arrow(rot):
    c = 16.0
    pts = [(16, 6), (20.6, 11.2), (17.35, 11.2), (17.35, 20.8), (20.6, 20.8), (16, 26),
           (11.4, 20.8), (14.65, 20.8), (14.65, 11.2), (11.4, 11.2)]
    return [Item(poly(pts), transform=f"rotate({rot} {c} {c})" if rot else "")]


def move_arrows():
    s, a, h, t = 1.35, 10.0, 3.7, 4.2   # shaft half-width, arm length, head half-width, head length
    c = 16.0
    pts = []
    # walk the four arms clockwise from the top tip
    for k in range(4):
        ang = math.radians(90 * k)
        def R(x, y):  # rotate a top-arm point (relative to centre) by k quarter turns
            return (c + x * math.cos(ang) - y * math.sin(ang), c + x * math.sin(ang) + y * math.cos(ang))
        pts += [R(-s, -a + t), R(-h, -a + t), R(0, -a), R(h, -a + t), R(s, -a + t), R(s, -s)]
    return [Item(poly(pts))]


def hand():
    """A pointing glove: index finger up, thumb out to the left, the other three fingers
    folded with seams on the back of the hand, and a cuff at the wrist."""
    glove = ("M10.6,4.4 A1.9,1.9 0 0 1 14.4,4.4 L14.4,11.0 "          # index finger
             "A1.6,1.6 0 0 1 17.6,11.0 L17.6,11.8 "                    # middle knuckle
             "A1.5,1.5 0 0 1 20.6,11.8 L20.6,12.9 "                    # ring knuckle
             "A1.4,1.4 0 0 1 23.4,12.9 L23.4,18.6 "                    # little knuckle
             "C23.4,21.4 22.3,23.2 20.8,24.3 L12.6,24.3 "              # back of the hand
             "C11.6,23.5 10.0,21.8 8.7,20.0 L5.0,15.2 "                # outer edge of the thumb
             "A1.75,1.75 0 0 1 7.85,13.15 L10.0,15.85 "                # thumb tip, inner edge
             "L10.6,15.3 Z")                                           # the notch, back up the index
    cuff = rrect(12.2, 24.0, 9.0, 3.2, 0.7)
    seams = [
        Item("M15.9,13.9 L15.9,17.4", "rim", stroke=0.7, rim=False),
        Item("M18.6,14.4 L18.6,17.8", "rim", stroke=0.7, rim=False),
        Item("M21.3,15.0 L21.3,18.2", "rim", stroke=0.7, rim=False),
    ]
    return [[Item(glove)], seams, [Item(cuff)]]


def open_hand():
    """An open glove, fingers spread: grab."""
    parts = [
        Item(rrect(10.4, 13.2, 12.4, 10.6, 3.6)),                                  # palm
        Item(rrect(10.9, 6.6, 3.0, 10.0, 1.5), transform="rotate(-9 12.4 15)"),    # index
        Item(rrect(14.3, 4.9, 3.0, 11.0, 1.5)),                                     # middle
        Item(rrect(17.6, 5.9, 3.0, 10.0, 1.5), transform="rotate(8 19.1 15)"),     # ring
        Item(rrect(20.5, 8.8, 2.7, 8.4, 1.35), transform="rotate(18 21.8 16.5)"),  # little
        Item(rrect(8.2, 13.0, 3.2, 8.6, 1.6), transform="rotate(-36 10.6 21.0)"),  # thumb
    ]
    seams = [Item(f"M{x},18.0 L{x},21.2", "rim", stroke=0.7, rim=False) for x in (14.9, 16.7, 18.5)]
    return [parts, seams, [Item(rrect(12.4, 23.2, 8.8, 3.2, 0.7))]]


def closed_hand():
    """A closed glove, fingers curled over the palm: grabbing."""
    parts = [
        Item(rrect(10.2, 12.6, 12.8, 11.2, 3.6)),                                  # back of the hand
        Item(rrect(10.6, 9.8, 3.0, 6.0, 1.5)),                                      # knuckles
        Item(rrect(13.6, 9.0, 3.0, 6.0, 1.5)),
        Item(rrect(16.6, 9.4, 3.0, 6.0, 1.5)),
        Item(rrect(19.6, 10.4, 2.8, 5.6, 1.4)),
        Item(rrect(7.4, 14.6, 3.1, 6.6, 1.55), transform="rotate(-30 9.4 20.2)"),  # thumb
    ]
    seams = [Item(f"M{x},16.6 L{x},20.4", "rim", stroke=0.7, rim=False) for x in (14.9, 16.7, 18.5)]
    return [parts, seams, [Item(rrect(12.4, 23.2, 8.8, 3.2, 0.7))]]


def pen():
    """A pencil, nib at bottom-left."""
    t = "translate(5.0 27.0) rotate(-45)"
    return [
        [Item("M0,0 L5.2,-2.55 L19.2,-2.55 L19.2,2.55 L5.2,2.55 Z", transform=t)],
        [Item("M19.2,-2.55 L21.6,-2.55 L21.6,2.55 L19.2,2.55 Z", "accent", rim=False, transform=t),
         Item("M0,0 L1.9,-0.93 L1.9,0.93 Z", "rim", rim=False, transform=t),
         Item("M5.2,-2.55 L5.2,2.55", "rim", stroke=0.5, rim=False, transform=t)],
    ]


def ibeam():
    w = 1.7
    top = "M12.4,6.4 C14.2,6.4 15.4,7.0 16,8.2 C16.6,7.0 17.8,6.4 19.6,6.4"
    bot = "M12.4,25.6 C14.2,25.6 15.4,25.0 16,23.8 C16.6,25.0 17.8,25.6 19.6,25.6"
    return [Item(top, stroke=w), Item("M16,8.2 L16,23.8", stroke=w), Item(bot, stroke=w)]


def crosshair():
    w = 1.45
    return [Item("M16,5.2 L16,26.8", stroke=w, cap="butt"),
            Item("M5.2,16 L26.8,16", stroke=w, cap="butt")]


def up_arrow():
    return [Item(poly([(16, 4.8), (22.2, 11.6), (18.0, 11.6), (18.0, 25.6), (14.0, 25.6),
                       (14.0, 11.6), (9.8, 11.6)]))]


def roles():
    tip = TIP
    R = []
    R.append(Role("pointer", "Pointer.cur", tip, "corner", [arrow_layer()]))
    R.append(Role("help", "Help.cur", tip, "corner", [arrow_layer()] + badge_help()))
    R.append(Role("work", "Work.ani", tip, "corner", [arrow_layer()], frames=BUSY_FRAMES))
    R.append(Role("busy", "Busy.ani", (16, 16), "center", [], frames=BUSY_FRAMES))
    R.append(Role("cross", "Cross.cur", (16, 16), "center", [crosshair()]))
    R.append(Role("text", "Text.cur", (16, 16), "center", [ibeam()]))
    R.append(Role("handwriting", "Handwriting.cur", (5.0, 27.0), "center", pen()))
    R.append(Role("unavailable", "Unavailable.cur", tip, "corner", [arrow_layer()] + badge_no()))
    R.append(Role("vert", "Vert.cur", (16, 16), "center", [double_arrow(0)]))
    R.append(Role("horz", "Horz.cur", (16, 16), "center", [double_arrow(90)]))
    R.append(Role("dgn1", "Dgn1.cur", (16, 16), "center", [double_arrow(-45)]))
    R.append(Role("dgn2", "Dgn2.cur", (16, 16), "center", [double_arrow(45)]))
    R.append(Role("move", "Move.cur", (16, 16), "center", [move_arrows()]))
    R.append(Role("alternate", "Alternate.cur", (16, 4.8), "center", [up_arrow()]))
    R.append(Role("link", "Link.cur", (12.5, 2.6), "corner", hand(), shrink=0.86))
    R.append(Role("pin", "Pin.cur", tip, "corner", [arrow_layer()] + badge_pin()))
    R.append(Role("person", "Person.cur", tip, "corner", [arrow_layer()] + badge_person()))
    R.append(Role("pan", "Pan.cur", (16, 16), "center", open_hand(), shrink=0.9))
    R.append(Role("grabbing", "Grabbing.cur", (16, 16), "center", closed_hand(), shrink=0.9))
    return R


def layers_for(role: Role, frame: int):
    if role.parts:
        return [[Icon(p, frame, role.frames)] for p in role.parts]   # each part its own layer
    if role.key == "busy":
        return spinner(16, 16, 7.6, 3.3, frame * 360.0 / role.frames, 130)
    if role.key == "work":
        return role.layers + spinner(BADGE[0], BADGE[1], 3.3, 2.1, frame * 360.0 / role.frames, 120)
    return role.layers


HOT_DEFAULT = {"pointer": "tl", "help": "tl", "work": "tl", "unavailable": "tl", "pin": "tl",
               "person": "tl", "handwriting": "tl", "link": "top"}


def find_hotspot(theme: Theme, role: Role, how: str):
    """Where an icon's point is, in grid units: found on its drawn shape (no outline)."""
    import dataclasses
    bare = dataclasses.replace(theme, rim_w=0.0, shadow=0.0, glow="", halo="")
    scale = 8
    img = render(svg_doc(bare, role, 0, px=32 * scale), 32 * scale)
    a = img.getchannel("A")
    w, h = a.size
    px = a.load()
    pts = [(x, y) for y in range(h) for x in range(w) if px[x, y] > 128]
    if not pts:
        return (16.0, 16.0)
    if how == "tl":
        x, y = min(pts, key=lambda p: p[0] + p[1])
    elif how == "bl":
        x, y = min(pts, key=lambda p: p[0] - p[1])
    elif how == "top":
        top = min(p[1] for p in pts)
        row = [p[0] for p in pts if p[1] <= top + scale // 2]
        x, y = sum(row) / len(row), top
    else:
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        x, y = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    return (round(x / scale, 2), round(y / scale, 2))


def roles_for(theme: Theme):
    """The roles as this theme draws them: icon parts where it has them, built-ins elsewhere."""
    import dataclasses
    rs = roles()
    if not theme.icons:
        return rs
    import iconify
    iconify.ensure([p.icon for parts in theme.icons.values() for p in parts])
    out = []
    for r in rs:
        parts = theme.icons.get(r.key)
        if not parts:
            out.append(r)
            continue
        frames = BUSY_FRAMES if any(p.spin for p in parts) else 1
        r2 = dataclasses.replace(r, parts=parts, layers=[], frames=frames, shrink=1.0)
        how = parts[0].hot or HOT_DEFAULT.get(r.key, "center")
        r2.hotspot = find_hotspot(theme, r2, how)
        r2.anchor = "corner" if how in ("tl", "top") else "center"
        out.append(r2)
    return out


# --------------------------------------------------------------------------- SVG
def paint(theme: Theme, name: str):
    return {
        "body": "url(#body)",
        "accent": theme.accent,
        "rim": theme.rim,
        "white": "#ffffff",
        "red": "#ff3b30",
        "ink": theme.badge_ink,
        "track": theme.track or "url(#body)",
    }[name]


def item_svg(it, color: str, extra: float, rim_pass: bool, theme: Theme, alpha: float = 1.0) -> str:
    if isinstance(it, Icon):
        if rim_pass and theme.halo and alpha >= 1.0 and color == theme.rim:
            color = theme.halo        # line icons: the outline is a halo, the lines are the rim colour
        if not rim_pass and color == "url(#body)":
            color = "url(#bodyb)"     # gradients inside a scaled icon follow its own box
        return it.svg(color, extra, rim_pass, theme, alpha)
    join = "miter" if theme.sharp else "round"
    tr = f' transform="{it.transform}"' if it.transform else ""
    op = "" if alpha >= 1.0 else f' fill-opacity="{alpha:.2f}" stroke-opacity="{alpha:.2f}"'
    if alpha < 1.0:
        join = "round"   # a shadow has soft corners even under a sharp cursor
    if it.stroke:
        w = it.stroke + extra
        return (f'<path d="{it.d}" fill="none" stroke="{color}" stroke-width="{w:.3f}" '
                f'stroke-linecap="{it.cap}" stroke-linejoin="{join}" stroke-miterlimit="3"{op}{tr}/>')
    if rim_pass:
        return (f'<path d="{it.d}" fill="{color}" stroke="{color}" stroke-width="{extra:.3f}" '
                f'stroke-linejoin="{join}" stroke-miterlimit="3"{op}{tr}/>')
    # body: a hair of same-colour stroke softens corners on rounded themes
    soft = 0 if theme.sharp else 0.5
    st = (f' stroke="{color}" stroke-width="{soft}" stroke-linejoin="round"' if soft else "")
    return f'<path d="{it.d}" fill="{color}"{st}{tr}/>'


def art_svg(theme: Theme, role: Role, frame: int) -> str:
    """The role's art on the 32-unit Regular grid (no size transform)."""
    rim = theme.rim_w * 2
    out = []
    lays = layers_for(role, frame)
    # shadow / glow: the silhouette of every outline, drawn a few times wider and fainter.
    # Stacked outlines instead of an SVG blur filter, because Qt's SVG renderer (KDE's
    # cursors, smooly's Linux themes) draws no filters.
    if theme.glow or theme.shadow > 0:
        color = theme.glow or "#000"
        rings = [(3.0, 0.035), (2.3, 0.05), (1.6, 0.07), (1.0, 0.09), (0.45, 0.11)]
        strength = 1.6 if theme.glow else theme.shadow / 0.32
        dy = 0 if theme.glow else 0.7
        sil = [it for layer in lays for it in layer if it.rim]
        out.append(f'<g transform="translate(0 {dy})">')
        for grow, alpha in rings:
            a = min(1.0, alpha * strength)
            for it in sil:
                out.append(item_svg(it, color, rim + grow, True, theme, alpha=a))
        out.append("</g>")
    for layer in lays:
        for it in layer:
            if it.rim:
                out.append(item_svg(it, theme.rim, rim, True, theme))
        for it in layer:
            out.append(item_svg(it, paint(theme, it.paint), 0, False, theme))
    body = "".join(out)
    if role.shrink != 1.0:
        hx, hy = role.hotspot
        k = role.shrink
        body = f'<g transform="translate({hx * (1 - k):.4f} {hy * (1 - k):.4f}) scale({k})">{body}</g>'
    return body


def defs(theme: Theme) -> str:
    top, bottom = theme.fill
    return ("<defs>"
            f'<linearGradient id="body" gradientUnits="userSpaceOnUse" x1="0" y1="3" x2="0" y2="27">'
            f'<stop offset="0" stop-color="{top}"/><stop offset="1" stop-color="{bottom}"/></linearGradient>'
            f'<linearGradient id="bodyb" x1="0" y1="0" x2="0" y2="1">'
            f'<stop offset="0" stop-color="{top}"/><stop offset="1" stop-color="{bottom}"/></linearGradient>'
            "</defs>")


def svg_doc(theme: Theme, role: Role, frame: int, transform: str = "", px: int | None = None,
            view=(0, 0, 32, 32)) -> str:
    size = f' width="{px}" height="{px}"' if px else ' width="32" height="32"'
    vb = " ".join(f"{v:g}" for v in view)
    body = art_svg(theme, role, frame)
    if transform:
        body = f'<g transform="{transform}">{body}</g>'
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb}"{size}>'
            f"{defs(theme)}{body}</svg>")


def render(svg: str, px: int) -> Image.Image:
    png = resvg_py.svg_to_bytes(svg_string=svg, width=px, height=px)
    return Image.open(io.BytesIO(bytes(png))).convert("RGBA")


# --------------------------------------------------------------------------- sizing
def art_bbox(theme: Theme, role: Role):
    """Bounding box of the drawn art over all frames, in design units. The soft shadow is
    left out: it may run off the canvas edge, the outline may not."""
    import dataclasses
    theme = dataclasses.replace(theme, shadow=0.0, glow="")
    lo = [1e9, 1e9]
    hi = [-1e9, -1e9]
    scale = 8  # px per unit
    view = (-16, -16, 64, 64)
    for f in range(role.frames):
        img = render(svg_doc(theme, role, f, px=64 * scale, view=view), 64 * scale)
        bb = img.getchannel("A").point(lambda a: 255 if a > 6 else 0).getbbox()
        if not bb:
            continue
        lo[0] = min(lo[0], bb[0] / scale - 16)
        lo[1] = min(lo[1], bb[1] / scale - 16)
        hi[0] = max(hi[0], bb[2] / scale - 16)
        hi[1] = max(hi[1], bb[3] / scale - 16)
    return lo, hi


def size_transform(role: Role, bbox, f: float):
    """Scale the art by f (growing from its anchor), nudged back inside the canvas."""
    lo, hi = bbox
    margin = 0.6
    room = 32 - 2 * margin
    f = min(f, room / (hi[0] - lo[0]), room / (hi[1] - lo[1]))   # tall art grows a little less
    ax, ay = (lo[0], lo[1]) if role.anchor == "corner" else (16.0, 16.0)
    nlo = [ax + (lo[0] - ax) * f, ay + (lo[1] - ay) * f]
    nhi = [ax + (hi[0] - ax) * f, ay + (hi[1] - ay) * f]
    dx = dy = 0.0
    if nhi[0] > 32 - margin: dx = (32 - margin) - nhi[0]
    if nlo[0] + dx < margin: dx = margin - nlo[0]
    if nhi[1] > 32 - margin: dy = (32 - margin) - nhi[1]
    if nlo[1] + dy < margin: dy = margin - nlo[1]
    # p' = A + (p - A) f + d  ==  translate(A(1-f) + d) scale(f)
    tx, ty = ax * (1 - f) + dx, ay * (1 - f) + dy
    hx, hy = role.hotspot
    hot = (tx + hx * f, ty + hy * f)
    return f"translate({tx:.4f} {ty:.4f}) scale({f:.4f})", hot


# --------------------------------------------------------------------------- Windows files
def png_bytes(img: Image.Image) -> bytes:
    b = io.BytesIO()
    img.save(b, "PNG", optimize=True)
    return b.getvalue()


def cur_file(frames):
    """frames: [(size, hotX, hotY, png)] -> a .cur with PNG-compressed entries."""
    head = struct.pack("<HHH", 0, 2, len(frames))
    off = 6 + 16 * len(frames)
    dirs, blobs = b"", b""
    for size, hx, hy, png in frames:
        b = size if size < 256 else 0
        dirs += struct.pack("<BBBBHHII", b, b, 0, 0, hx, hy, len(png), off)
        blobs += png
        off += len(png)
    return head + dirs + blobs


def ani_file(cursors, jiffies):
    """cursors: [cur bytes per frame] -> a RIFF ACON .ani."""
    def chunk(cid, data):
        pad = b"\0" if len(data) & 1 else b""
        return cid + struct.pack("<I", len(data)) + data + pad
    n = len(cursors)
    anih = struct.pack("<9I", 36, n, n, 0, 0, 32, 1, jiffies, 1)   # AF_ICON
    fram = b"fram" + b"".join(chunk(b"icon", c) for c in cursors)
    body = b"ACON" + chunk(b"anih", anih) + chunk(b"LIST", fram)
    return b"RIFF" + struct.pack("<I", len(body)) + body


REG = [  # registry value, theme key (same order as Bibata's install.inf)
    ("Arrow", "pointer"), ("Help", "help"), ("AppStarting", "work"), ("Wait", "busy"),
    ("Crosshair", "cross"), ("IBeam", "text"), ("NWPen", "handwriting"), ("No", "unavailable"),
    ("SizeNS", "vert"), ("SizeWE", "horz"), ("SizeNWSE", "dgn1"), ("SizeNESW", "dgn2"),
    ("SizeAll", "move"), ("UpArrow", "alternate"), ("Hand", "link"), ("Pin", "pin"),
    ("Person", "person"),
]


def install_inf(theme: Theme, size: str, files: dict) -> str:
    scheme = f"smooly {theme.name} {size}"
    keys = [k for _, k in REG] + [k for k in files if k not in dict((v, r) for r, v in REG)]
    lines = [
        f"; {scheme} cursors, generated by tools/cursorgen/cursorgen.py",
        f"; {theme.blurb}",
        "",
        "[Version]",
        'signature="$CHICAGO$"',
        "",
        "[DefaultInstall]",
        "CopyFiles = Scheme.Cur",
        "AddReg    = Scheme.Reg,Wreg",
        "",
        "[DestinationDirs]",
        'Scheme.Cur = 10,"%CUR_DIR%"',
        "",
        "[Scheme.Reg]",
        'HKCU,"Control Panel\\Cursors\\Schemes","%SCHEME_NAME%",,"'
        + ",".join(f"%10%\\%CUR_DIR%\\%{k}%" for k in keys) + '"',
        "",
        "[Wreg]",
        'HKCU,"Control Panel\\Cursors",,0x00020000,"%SCHEME_NAME%"',
    ]
    for reg, k in REG:
        lines.append(f'HKCU,"Control Panel\\Cursors",{reg},0x00020000,"%10%\\%CUR_DIR%\\%{k}%"')
    lines += ["", "[Scheme.Cur]"] + [files[k] for k in keys] + ["", "[Strings]",
              f'CUR_DIR             = "Cursors\\{scheme}"',
              f'SCHEME_NAME         = "{scheme}"']
    lines += [f'{k:<19} = "{files[k]}"' for k in keys]
    return "\r\n".join(lines) + "\r\n"


# --------------------------------------------------------------------------- build
def build_theme(theme: Theme):
    tdir = os.path.join(OUT, theme.name)
    sdir = os.path.join(tdir, "svg")
    os.makedirs(sdir, exist_ok=True)
    rs = roles_for(theme)
    index = [f"; {theme.name}: {theme.blurb}",
             "; Vector masters on a 32-unit grid. hotspot is in those units; delay in ms.",
             "[theme]", f"name = {theme.name}", f"blurb = {theme.blurb}", ""]
    boxes = {}
    for role in rs:
        boxes[role.key] = art_bbox(theme, role)
        # SVG masters (the Regular art)
        for f in range(role.frames):
            name = role.key if role.frames == 1 else f"{role.key}-{f:02d}"
            with open(os.path.join(sdir, name + ".svg"), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(svg_doc(theme, role, f) + "\n")
        index += [f"[{role.key}]", f"hotspot = {role.hotspot[0]:g},{role.hotspot[1]:g}",
                  f"frames = {role.frames}"]
        if role.frames > 1:
            index.append(f"delay = {FRAME_JIFFIES * 1000 // 60}")
        # What the Windows app needs to draw this theme's .cur / .ani files itself
        # (src/app/cursorbuild.cpp): the file, and per size folder the transform onto the
        # canvas and the hotspot it moves to.
        index.append(f"file = {role.file}")
        for folder, f in SIZE_FOLDERS:
            tr, hot = size_transform(role, boxes[role.key], f)
            index.append(f"win.{folder} = {tr}; {hot[0]!r},{hot[1]!r}")
        index.append("")
    with open(os.path.join(sdir, "index.ini"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(index))

    for folder, f in SIZE_FOLDERS:
        fdir = os.path.join(tdir, folder)
        os.makedirs(fdir, exist_ok=True)
        files = {}
        for role in rs:
            tr, hot = size_transform(role, boxes[role.key], f)
            sizes = ANIM_SIZES if role.file.endswith(".ani") else STATIC_SIZES
            curs = []
            for fr in range(role.frames):
                svg = svg_doc(theme, role, fr, transform=tr)
                entries = []
                for px in sizes:
                    img = render(svg, px)
                    hx = min(px - 1, int(hot[0] * px / 32))
                    hy = min(px - 1, int(hot[1] * px / 32))
                    entries.append((px, hx, hy, png_bytes(img)))
                curs.append(cur_file(entries))
            data = ani_file(curs, FRAME_JIFFIES) if role.file.endswith(".ani") else curs[0]
            with open(os.path.join(fdir, role.file), "wb") as fh:
                fh.write(data)
            files[role.key] = role.file
        with open(os.path.join(fdir, "install.inf"), "w", encoding="utf-8", newline="") as fh:
            fh.write(install_inf(theme, folder, files))
    print(f"built {theme.name}")


def preview(path: str, names):
    """One contact sheet: each theme's cursors at 64 px on light and dark strips."""
    px, pad = 64, 10
    ths = [t for t in THEMES if not names or t.name in names]
    W = (px + pad) * len(roles()) + pad + 110
    H = (px * 2 + pad * 3) * len(ths)
    sheet = Image.new("RGBA", (W, H), "#ffffff")
    from PIL import ImageDraw
    dr = ImageDraw.Draw(sheet)
    for ti, t in enumerate(ths):
        y0 = ti * (px * 2 + pad * 3)
        dr.rectangle([0, y0 + px + pad * 2 - pad // 2, W, y0 + px * 2 + pad * 3], fill="#2b2b30")
        dr.text((6, y0 + 6), t.name, fill="#000")
        for ri, role in enumerate(roles_for(t)):
            fr = 2 if role.frames > 1 else 0
            img = render(svg_doc(t, role, fr), px)
            x = 110 + ri * (px + pad)
            sheet.alpha_composite(img, (x, y0 + pad))
            sheet.alpha_composite(img, (x, y0 + px + pad * 2))
            hx, hy = role.hotspot
            hx, hy = int(x + hx * px / 32), int(y0 + pad + hy * px / 32)
            dr.point((hx, hy), fill="#ff00ff")
    sheet.save(path)
    print("preview", path)


# --------------------------------------------------------------------------- icon themes
def _huge(n, **kw):
    return Part("hugeicons:" + n, **kw)


def _ph(n, **kw):
    return Part("ph:" + n, **kw)


ARROW_BOX = (0, 0, 24)            # HugeIcons arrows: the 24-unit icon at 1:1, tip near the top-left
HUGE = {
    "pointer": [_huge("cursor-01", box=ARROW_BOX)],
    "help": [_huge("cursor-info-01", box=ARROW_BOX)],
    "work": [_huge("cursor-progress-01", box=ARROW_BOX)],
    "busy": [_huge("loading-03", box=(4, 4, 24), spin=True)],
    "cross": [_huge("crosshair", box=(4, 4, 24))],
    "unavailable": [_huge("cursor-disabled-01", box=ARROW_BOX)],
    "vert": [_huge("move-vertical", box=(4, 4, 24))],
    "horz": [_huge("move-horizontal", box=(4, 4, 24))],
    "dgn1": [_huge("move-diagonal-01", box=(4, 4, 24))],
    "dgn2": [_huge("move-diagonal-01", box=(4, 4, 24), rot=90)],
    "move": [_huge("move", box=(4, 4, 24))],
    "handwriting": [_huge("cursor-edit-01", box=ARROW_BOX)],
    "pan": [_huge("hand", box=(4, 4, 24))],
    "grabbing": [_huge("hand-grab", box=(4, 4, 24))],
    "pin": [_huge("cursor-01", box=ARROW_BOX), _huge("map-pin", box=(13.5, 13.5, 13))],
    "person": [_huge("cursor-01", box=ARROW_BOX), _huge("user", box=(13.5, 13.5, 13))],
}
PH_ARROW = (1.5, 1.5, 26)
PH_BADGE = (15.2, 15.2, 11.5)
PHOSPHOR = {
    "pointer": [_ph("cursor-fill", box=PH_ARROW)],
    "help": [_ph("cursor-fill", box=PH_ARROW), _ph("question-fill", box=PH_BADGE, paint="accent")],
    "work": [_ph("cursor-fill", box=PH_ARROW), _ph("circle-notch-fill", box=PH_BADGE, paint="accent", spin=True)],
    "busy": [_ph("circle-notch-fill", box=(4, 4, 24), spin=True)],
    "cross": [_ph("crosshair-simple-fill", box=(4, 4, 24))],
    "unavailable": [_ph("cursor-fill", box=PH_ARROW), _ph("prohibit-fill", box=PH_BADGE, paint="red")],
    "vert": [_ph("arrows-vertical-fill", box=(3, 3, 26))],
    "horz": [_ph("arrows-vertical-fill", box=(3, 3, 26), rot=90)],
    "dgn1": [_ph("arrows-vertical-fill", box=(3, 3, 26), rot=-45)],
    "dgn2": [_ph("arrows-vertical-fill", box=(3, 3, 26), rot=45)],
    "move": [_ph("arrows-out-cardinal-fill", box=(3, 3, 26))],
    "alternate": [_ph("arrow-fat-up-fill", box=(4, 3, 24), hot="top")],
    "link": [_ph("hand-pointing-fill", box=(3, 2, 26), hot="top")],
    "handwriting": [_ph("pencil-simple-fill", box=(4, 4, 24), hot="bl")],
    "pin": [_ph("cursor-fill", box=PH_ARROW), _ph("map-pin-fill", box=PH_BADGE, paint="accent")],
    "person": [_ph("cursor-fill", box=PH_ARROW), _ph("user-fill", box=PH_BADGE, paint="accent")],
    "pan": [_ph("hand-fill", box=(3, 3, 26))],
    "grabbing": [_ph("hand-grabbing-fill", box=(4, 4, 24))],
}
THEMES += [
    Theme("HugeIcons", "Hugeicons' line cursors: white with a dark line and a soft halo.",
          ("#ffffff", "#f1f1f4"), "#141416", "#0a84ff", rim_w=1.0, icons=HUGE, halo="#ffffff"),
    Theme("HugeIcons Dark", "Hugeicons' line cursors: dark with a white line.",
          ("#26262a", "#0c0c0e"), "#ffffff", "#0a84ff", rim_w=1.0, icons=HUGE, halo="#0c0c0e"),
    Theme("Phosphor", "Phosphor's filled cursors: white body, dark rim.",
          ("#ffffff", "#ececf0"), "#141416", "#0a84ff", icons=PHOSPHOR),
    Theme("Phosphor Dark", "Phosphor's filled cursors: black body, white rim.",
          ("#1c1c1e", "#000000"), "#ffffff", "#0a84ff", icons=PHOSPHOR),
]


def main(argv):
    if argv[:1] == ["--preview"]:
        preview(argv[1], argv[2:])
        return
    names = set(argv)
    todo = [t for t in THEMES if not names or t.name in names]
    from concurrent.futures import ProcessPoolExecutor
    with ProcessPoolExecutor() as pool:   # one theme per core
        list(pool.map(build_theme, todo))


if __name__ == "__main__":
    main(sys.argv[1:])
