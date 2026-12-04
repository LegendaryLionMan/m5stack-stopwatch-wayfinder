#!/usr/bin/env python3
"""Generate the four TPATH design diagrams as self-contained HTML files.

Every diagram uses the diagram-design default editorial skin:
  paper #f5f5f5 · ink #2d3142 · muted #4f5d75 · soft #7a8399
  accent #eb6c36 · link #2e5aa8

Geometry follows the 4px grid; connectors are orthogonal (right-angle elbows
with r=8) or straight; arrow labels sit on opaque masks 7-9px clear of the
connector they annotate; the legend is a horizontal strip below the canvas.

Outputs (all relative to the repository root):
  diagrams/architecture.html
  diagrams/startup-sequence.html
  diagrams/watch-state-machine.html
  diagrams/screen-layout.html
"""

from __future__ import annotations

import html
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "diagrams"

# --- tokens ---------------------------------------------------------------

PAPER = "#f5f5f5"
PAPER2 = "#ececec"
INK = "#2d3142"
MUTED = "#4f5d75"
SOFT = "#7a8399"
RULE = "rgba(45,49,66,0.12)"
ACCENT = "#eb6c36"
ACCENT_TINT = "rgba(235,108,54,0.08)"
LINK = "#2e5aa8"

SANS = "'Geist', system-ui, -apple-system, 'Segoe UI', sans-serif"
MONO = "'Geist Mono', ui-monospace, 'SF Mono', Menlo, monospace"
SERIF = "'Instrument Serif', Georgia, 'Times New Roman', serif"

MONO_ADV = 4.96  # px per char at font-size 8
SANS_ADV = 7.2  # px per char at font-size 12

PAGE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<link href="https://fonts.googleapis.com/css2?family=Instrument+Serif:ital@0;1&family=Geist:wght@400;500;600&family=Geist+Mono:wght@400;500;600&display=swap" rel="stylesheet">
<style>
  :root {{ color-scheme: light; }}
  * {{ box-sizing: border-box; }}
  body {{
    margin: 0; padding: 48px 32px 56px;
    background: {paper}; color: {ink};
    font-family: {sans};
    -webkit-font-smoothing: antialiased;
  }}
  .wrap {{ max-width: 1180px; margin: 0 auto; }}
  .eyebrow {{
    font-family: {mono}; font-size: 11px; letter-spacing: 0.18em;
    text-transform: uppercase; color: {soft}; margin: 0 0 12px;
  }}
  h1 {{
    font-family: {serif}; font-weight: 400; font-size: 34px;
    line-height: 1.15; margin: 0 0 10px; letter-spacing: -0.01em;
  }}
  .sub {{ font-size: 15px; line-height: 1.6; color: {muted}; margin: 0 0 32px; max-width: 76ch; }}
  figure {{ margin: 0; }}
  svg {{ display: block; width: 100%; height: auto; }}
  figcaption {{
    margin-top: 20px; padding-top: 16px; border-top: 1px solid {rule};
    font-family: {mono}; font-size: 11px; color: {soft}; line-height: 1.7;
  }}
  figcaption b {{ color: {muted}; font-weight: 500; }}
  @media (prefers-reduced-motion: reduce) {{ * {{ animation: none !important; }} }}
</style>
</head>
<body>
<div class="wrap">
  <p class="eyebrow">{eyebrow}</p>
  <h1>{title}</h1>
  <p class="sub">{subtitle}</p>
  <figure>
{svg}
    <figcaption>{caption}</figcaption>
  </figure>
</div>
</body>
</html>
"""


def esc(text: str) -> str:
    return html.escape(text, quote=True)


# --- primitives -----------------------------------------------------------


def defs(slug: str) -> str:
    return f"""  <defs>
    <marker id="arrow-{slug}" markerWidth="8" markerHeight="6" refX="7" refY="3" orient="auto">
      <polygon points="0 0, 8 3, 0 6" fill="{MUTED}"/>
    </marker>
    <marker id="arrow-accent-{slug}" markerWidth="8" markerHeight="6" refX="7" refY="3" orient="auto">
      <polygon points="0 0, 8 3, 0 6" fill="{ACCENT}"/>
    </marker>
    <marker id="arrow-open-{slug}" markerWidth="8" markerHeight="6" refX="7" refY="3" orient="auto">
      <polyline points="0 0, 8 3, 0 6" fill="none" stroke="{MUTED}" stroke-width="1.2"/>
    </marker>
  </defs>"""


NODE_KINDS = {
    "backend": ("#ffffff", INK),
    "input": ("rgba(77,93,117,0.10)", SOFT),
    "store": ("rgba(45,49,66,0.05)", MUTED),
    "external": ("rgba(45,49,66,0.03)", "rgba(45,49,66,0.30)"),
    "focal": (ACCENT_TINT, ACCENT),
    "device": ("rgba(45,49,66,0.03)", "rgba(45,49,66,0.30)"),
}


def node(
    x: int,
    y: int,
    w: int,
    h: int,
    name: str,
    sub: str | None = None,
    kind: str = "backend",
    badge: str | None = None,
    name_dy: int = 0,
) -> str:
    fill, stroke = NODE_KINDS[kind]
    cx = x + w // 2
    parts = [
        f'    <rect x="{x}" y="{y}" width="{w}" height="{h}" rx="6" fill="{PAPER}"/>',
        f'    <rect x="{x}" y="{y}" width="{w}" height="{h}" rx="6" fill="{fill}" stroke="{stroke}" stroke-width="1"/>',
    ]
    if sub:
        name_y = y + h // 2 - 2 + name_dy
    else:
        name_y = y + h // 2 + 4 + name_dy
    parts.append(
        f'    <text x="{cx}" y="{name_y}" fill="{INK}" font-size="12" font-weight="600" '
        f"font-family=\"{SANS}\" text-anchor=\"middle\">{esc(name)}</text>"
    )
    if sub:
        parts.append(
            f'    <text x="{cx}" y="{name_y + 15}" fill="{MUTED}" font-size="9" '
            f'font-family="{MONO}" text-anchor="middle">{esc(sub)}</text>'
        )
    if badge:
        parts.append(
            f'    <circle cx="{x + w - 12}" cy="{y + 12}" r="9" fill="{ACCENT}"/>'
            f'<text x="{x + w - 12}" y="{y + 16}" fill="#ffffff" font-size="9" font-weight="600" '
            f'font-family="{MONO}" text-anchor="middle">{esc(badge)}</text>'
        )
    return "\n".join(parts)


def zone(x: int, y: int, w: int, h: int, label: str) -> str:
    label_w = int(len(label) * 6.0) + 16
    return "\n".join(
        [
            f'    <rect x="{x}" y="{y}" width="{w}" height="{h}" rx="8" fill="rgba(45,49,66,0.02)" stroke="rgba(45,49,66,0.10)" stroke-width="0.8"/>',
            f'    <rect x="{x}" y="{y + 4}" width="{label_w}" height="12" rx="2" fill="{PAPER}"/>',
            f'    <text x="{x + label_w // 2}" y="{y + 13}" fill="rgba(45,49,66,0.45)" font-size="7" '
            f'font-family="{MONO}" text-anchor="middle" letter-spacing="0.14em">{esc(label)}</text>',
        ]
    )


def label_mask(text: str, cx: float, baseline: float, anchor: str = "middle") -> str:
    width = int(len(text) * MONO_ADV) + 12
    if anchor == "middle":
        x = cx - width // 2
    elif anchor == "start":
        x = int(cx)
    else:
        x = int(cx) - width
    y = int(baseline) - 9
    return (
        f'    <rect x="{x}" y="{y}" width="{width}" height="12" rx="2" fill="{PAPER}"/>'
        f'<text x="{x + width // 2}" y="{baseline}" fill="{SOFT}" font-size="8" '
        f'font-family="{MONO}" text-anchor="middle" letter-spacing="0.06em">{esc(text)}</text>'
    )


def harrow(
    x1: int,
    x2: int,
    y: int,
    label: str | None = None,
    color: str = MUTED,
    dashed: bool = False,
    accent: bool = False,
    slug: str = "d",
    label_below: bool = False,
) -> str:
    marker = f"arrow-accent-{slug}" if accent else f"arrow-{slug}"
    dash = ' stroke-dasharray="4,3"' if dashed else ""
    sw = "1.2" if not dashed else "1"
    out = [
        f'  <line x1="{x1}" y1="{y}" x2="{x2}" y2="{y}" stroke="{color}" '
        f'stroke-width="{sw}"{dash} marker-end="url(#{marker})"/>'
    ]
    if label:
        if label_below:
            out.append(label_mask(label, (x1 + x2) // 2, y + 20))
        else:
            out.append(label_mask(label, (x1 + x2) // 2, y - 12))
    return "\n".join(out)


def varrow(
    x: int,
    y1: int,
    y2: int,
    label: str | None = None,
    side: str = "right",
    color: str = MUTED,
    dashed: bool = False,
    slug: str = "d",
    label_dy: int = 0,
) -> str:
    dash = ' stroke-dasharray="4,3"' if dashed else ""
    sw = "1.2" if not dashed else "1"
    out = [
        f'  <line x1="{x}" y1="{y1}" x2="{x}" y2="{y2}" stroke="{color}" '
        f'stroke-width="{sw}"{dash} marker-end="url(#{marker_default(slug)})"/>'
    ]
    if label:
        mid = (y1 + y2) // 2 + label_dy
        if side == "right":
            out.append(label_mask(label, x + 8, mid + 3, anchor="start"))
        else:
            out.append(label_mask(label, x - 8, mid + 3, anchor="end"))
    return "\n".join(out)


def marker_default(slug: str) -> str:
    return f"arrow-{slug}"


def legend(y: int, width: int, items: list[tuple[str, str]]) -> str:
    """items: (kind, label) where kind selects a swatch style."""
    out = [
        f'  <line x1="32" y1="{y}" x2="{width - 32}" y2="{y}" stroke="{RULE}" stroke-width="0.8"/>',
        f'  <text x="32" y="{y + 18}" fill="{SOFT}" font-size="8" font-family="{MONO}" letter-spacing="0.14em">LEGEND</text>',
    ]
    x = 120
    for kind, text in items:
        if kind == "box":
            out.append(
                f'  <rect x="{x}" y="{y + 7}" width="14" height="14" rx="4" fill="#ffffff" stroke="{INK}" stroke-width="1"/>'
            )
        elif kind == "soft":
            out.append(
                f'  <rect x="{x}" y="{y + 7}" width="14" height="14" rx="4" fill="rgba(77,93,117,0.10)" stroke="{SOFT}" stroke-width="1"/>'
            )
        elif kind == "accent":
            out.append(
                f'  <rect x="{x}" y="{y + 7}" width="14" height="14" rx="4" fill="{ACCENT_TINT}" stroke="{ACCENT}" stroke-width="1"/>'
            )
        elif kind == "ghost":
            out.append(
                f'  <rect x="{x}" y="{y + 7}" width="14" height="14" rx="4" fill="rgba(45,49,66,0.03)" stroke="rgba(45,49,66,0.30)" stroke-width="1"/>'
            )
        elif kind == "link":
            out.append(
                f'  <rect x="{x}" y="{y + 7}" width="14" height="14" rx="4" fill="{PAPER2}" stroke="{LINK}" stroke-width="1"/>'
            )
        out.append(
            f'  <text x="{x + 22}" y="{y + 18}" fill="{MUTED}" font-size="8" font-family="{MONO}">{esc(text)}</text>'
        )
        x += 22 + int(len(text) * MONO_ADV) + 32
    return "\n".join(out)


def svg_open(w: int, h: int, slug: str, title: str, desc: str) -> str:
    return (
        f'<svg viewBox="0 0 {w} {h}" role="img" aria-labelledby="{slug}-title {slug}-desc" '
        f'xmlns="http://www.w3.org/2000/svg">\n'
        f'  <title id="{slug}-title">{esc(title)}</title>\n'
        f'  <desc id="{slug}-desc">{esc(desc)}</desc>\n'
        + defs(slug)
    )


def svg_close() -> str:
    return "</svg>"


# --- diagram 1: architecture ---------------------------------------------


def diagram_architecture() -> str:
    slug = "arch"
    w, h = 928, 464
    p = [svg_open(w, h, slug, "Trip-path system architecture",
                  "Android companion app produces position, route geometry and a rendered basemap, "
                  "sends them over a BLE GATT link using the TPATH protocol, and the StopWatch "
                  "firmware decodes the geometry, projects it onto the screen and flushes the panel.")]
    p.append(f'  <rect width="100%" height="100%" fill="{PAPER}"/>')

    # zones
    p.append(zone(32, 68, 200, 324, "ANDROID APP"))
    p.append(zone(576, 68, 224, 324, "STOPWATCH FIRMWARE"))

    # --- connectors (drawn before boxes) ---
    p.append(harrow(220, 320, 124, "FIX", slug=slug))
    p.append(harrow(220, 320, 204, "POLYLINE", slug=slug))
    p.append(harrow(220, 320, 284, "BASEMAP", slug=slug))
    p.append(harrow(480, 588, 124, "TPATH", color=ACCENT, accent=True, slug=slug))
    p.append(varrow(676, 148, 176, "POLYLINE", side="right", slug=slug))
    p.append(varrow(676, 224, 252, "PROJECTION", side="right", slug=slug))
    p.append(varrow(676, 300, 328, "FLUSH", side="right", slug=slug))
    # skip: TPATH stack -> renderer, routed in the right margin
    p.append(
        '  <path d="M 764,124 H 812 Q 820,124 820,132 V 268 Q 820,276 812,276 H 768" '
        f'fill="none" stroke="{MUTED}" stroke-width="1.2" marker-end="url(#arrow-{slug})"/>'
    )
    p.append(label_mask("FRAMES", 793, 264))

    # --- nodes ---
    p.append(node(44, 100, 176, 48, "LocationSource", "FusedLocation 1 Hz", "input"))
    p.append(node(44, 180, 176, 48, "RouteProvider", "Routes API", "backend"))
    p.append(node(44, 260, 176, 48, "BasemapRenderer", "Static Maps API", "backend"))
    p.append(node(320, 100, 160, 208, "BLE GATT", None, "focal", name_dy=-74))
    p.append(node(588, 100, 176, 48, "TPATH stack", "frame codec · reassembly", "backend"))
    p.append(node(588, 176, 176, 48, "Geo model", "polyline · Mercator", "store"))
    p.append(node(588, 252, 176, 48, "Nav renderer", "LVGL · 3 layers", "backend"))
    p.append(node(588, 328, 176, 48, "CO5300 AMOLED", "468×468 round", "device"))

    # multi-line detail inside the BLE band
    p.append(
        f'    <text x="400" y="158" fill="{MUTED}" font-size="9" font-family="{MONO}" text-anchor="middle">'
        "TPATH/1 · MTU 517</text>"
    )
    p.append(
        f'    <text x="400" y="176" fill="{MUTED}" font-size="9" font-family="{MONO}" text-anchor="middle">'
        "DLE 251 · 2M PHY</text>"
    )
    p.append(
        f'    <text x="400" y="202" fill="{ACCENT}" font-size="9" font-family="{MONO}" text-anchor="middle">'
        "≈30 KB/s</text>"
    )
    p.append(
        f'    <text x="400" y="220" fill="{SOFT}" font-size="9" font-family="{MONO}" text-anchor="middle">'
        "1.3 KB/s used</text>"
    )

    p.append(
        legend(
            416,
            w,
            [
                ("soft", "phone producer"),
                ("accent", "BLE link"),
                ("box", "firmware module"),
                ("ghost", "device"),
            ],
        )
    )
    p.append(svg_close())
    return "\n".join(p)


# --- diagram 2: startup sequence -----------------------------------------


def diagram_sequence() -> str:
    slug = "seq"
    w, h = 820, 520
    p = [svg_open(w, h, slug, "Navigation session startup sequence",
                  "The phone opens a BLE link, exchanges the TPATH hello, pushes route geometry "
                  "and a basemap image, and the watch reports its first navigation state.")]
    p.append(f'  <rect width="100%" height="100%" fill="{PAPER}"/>')

    lx = [180, 640]
    actors = [
        (180, "Android companion", "GATT central · Routes + Static Maps API"),
        (640, "StopWatch firmware", "BLE peripheral · LVGL renderer"),
    ]
    # actor boxes
    for cx, name, sub in actors:
        p.append(
            f'    <rect x="{cx - 130}" y="40" width="260" height="56" rx="6" fill="#ffffff" stroke="{INK}" stroke-width="1"/>'
        )
        p.append(
            f'    <text x="{cx}" y="64" fill="{INK}" font-size="12" font-weight="600" font-family="{SANS}" '
            f'text-anchor="middle">{esc(name)}</text>'
        )
        p.append(
            f'    <text x="{cx}" y="80" fill="{MUTED}" font-size="9" font-family="{MONO}" text-anchor="middle">{esc(sub)}</text>'
        )
        p.append(
            f'    <line x1="{cx}" y1="96" x2="{cx}" y2="464" stroke="rgba(45,49,66,0.20)" stroke-width="1" stroke-dasharray="3,3"/>'
        )

    # activation bars
    p.append(
        f'    <rect x="{lx[0] - 4}" y="132" width="8" height="348" fill="rgba(45,49,66,0.06)" stroke="{MUTED}" stroke-width="0.8"/>'
    )
    p.append(
        f'    <rect x="{lx[1] - 4}" y="132" width="8" height="348" fill="rgba(45,49,66,0.06)" stroke="{MUTED}" stroke-width="0.8"/>'
    )

    msgs = [
        # (y, from, to, label, kind)
        (144, 0, 1, "connect · MTU 517 · DLE 251 · 2M PHY", "call"),
        (180, 0, 1, "HELLO (CTRL)", "call"),
        (216, 1, 0, "HELLO_ACK · credit window 8", "ret"),
        (252, 0, 1, "ROUTE_META + POLYLINE_CHUNK ×N", "call"),
        (288, 1, 0, "ROUTE_READY · 12 points, 3 ms", "ret"),
        (324, 0, 1, "BASEMAP_BEGIN + CHUNK ×N + END · ~35 KB", "call"),
        (360, 1, 0, "BASEMAP_READY · CRC ok · 41 ms", "head"),
        (396, 0, 1, "STEP ×M", "call"),
        (432, 0, 1, "FIX @ 1 Hz · 20 bytes", "call"),
        (468, 1, 0, "STATE · NAVIGATING", "ret"),
    ]
    for y, a, b, text, kind in msgs:
        x1, x2 = lx[a], lx[b]
        if kind == "ret":
            p.append(
                f'  <line x1="{x1}" y1="{y}" x2="{x2}" y2="{y}" stroke="{MUTED}" stroke-width="1" '
                f'stroke-dasharray="4,3" marker-end="url(#arrow-{slug})"/>'
            )
        elif kind == "head":
            p.append(
                f'  <line x1="{x1}" y1="{y}" x2="{x2}" y2="{y}" stroke="{ACCENT}" stroke-width="1.2" '
                f'marker-end="url(#arrow-accent-{slug})"/>'
            )
        else:
            p.append(
                f'  <line x1="{x1}" y1="{y}" x2="{x2}" y2="{y}" stroke="{MUTED}" stroke-width="1.2" '
                f'marker-end="url(#arrow-{slug})"/>'
            )
        p.append(label_mask(text, (x1 + x2) // 2, y - 12))

    p.append(
        f'  <text x="32" y="500" fill="{SOFT}" font-size="8" font-family="{MONO}" '
        f'letter-spacing="0.06em">solid = call · dashed = return</text>'
    )
    p.append(svg_close())
    return "\n".join(p)


# --- diagram 3: watch state machine --------------------------------------


def diagram_state() -> str:
    slug = "state"
    w, h = 976, 420
    p = [svg_open(w, h, slug, "StopWatch navigation state machine",
                  "The watch moves from idle through a BLE handshake and route load into navigation, "
                  "with degraded and sleep recovery paths.")]
    p.append(f'  <rect width="100%" height="100%" fill="{PAPER}"/>')

    row1_y, row2_y = 160, 300
    row1 = [
        (32, 112, "IDLE", "advertising"),
        (220, 112, "CONNECTING", "BLE link up"),
        (408, 112, "HANDSHAKE", "HELLO / ACK"),
        (596, 112, "ROUTE_READY", "geometry decoded"),
        (800, 144, "NAVIGATING", "marker on route"),
    ]
    for x, bw, name, sub in row1:
        kind = "focal" if name == "NAVIGATING" else "backend"
        p.append(node(x, row1_y, bw, 52, name, sub, kind))

    p.append(node(32, row2_y, 112, 52, "SLEEPING", "BLE off", "store"))
    p.append(node(796, row2_y, 96, 52, "DEGRADED", "no fix", "store"))

    # start dot
    p.append(f'  <circle cx="88" cy="124" r="6" fill="{INK}"/>')
    p.append(
        f'  <line x1="88" y1="130" x2="88" y2="160" stroke="{MUTED}" stroke-width="1.2" marker-end="url(#arrow-{slug})"/>'
    )

    # row-1 transitions
    p.append(harrow(144, 220, 186, "BLE connect", slug=slug))
    p.append(harrow(332, 408, 186, "HELLO", slug=slug))
    p.append(harrow(520, 596, 186, "ROUTE_META", slug=slug))
    p.append(harrow(708, 800, 186, "basemap decoded", slug=slug))

    # idle <-> sleeping
    p.append(varrow(44, 212, 300, "idle timeout", side="right", slug=slug))
    p.append(varrow(136, 300, 212, "wrist raise", side="right", slug=slug))

    # navigating <-> degraded
    p.append(varrow(812, 212, 300, "fix lost", side="left", slug=slug))
    p.append(varrow(876, 300, 212, "fix regained", side="right", slug=slug))

    p.append(
        f'  <text x="32" y="392" fill="{SOFT}" font-size="8" font-family="{MONO}" '
        f'letter-spacing="0.06em">* → ERROR on bad frame, CRC mismatch or timeout</text>'
    )
    p.append(
        f'  <text x="944" y="392" fill="{SOFT}" font-size="8" font-family="{MONO}" '
        f'text-anchor="end">DEGRADED keeps the last frame on screen</text>'
    )
    p.append(svg_close())
    return "\n".join(p)


# --- diagram 4: screen layout --------------------------------------------


def diagram_screen() -> str:
    slug = "screen"
    w, h = 780, 480
    p = [svg_open(w, h, slug, "Round display layout for the navigation face",
                  "The 468 pixel round AMOLED is divided into a top maneuver band, a full-bleed "
                  "map canvas with a position marker, and a bottom status band, all inside the "
                  "safe circle.")]
    p.append(f'  <rect width="100%" height="100%" fill="{PAPER}"/>')

    cx, cy, r = 216, 236, 180
    # panel
    p.append(f'  <circle cx="{cx}" cy="{cy}" r="{r}" fill="#ffffff" stroke="{INK}" stroke-width="1.2"/>')
    # safe area
    p.append(
        f'  <circle cx="{cx}" cy="{cy}" r="{r - 16}" fill="none" stroke="{RULE}" stroke-width="1" stroke-dasharray="4,3"/>'
    )
    # map content, clipped to the round panel
    p.append(
        f'  <defs><clipPath id="panel-{slug}"><circle cx="{cx}" cy="{cy}" r="{r - 1}"/></clipPath></defs>'
    )
    p.append(f'  <g clip-path="url(#panel-{slug})">')
    p.append(f'  <g stroke="rgba(45,49,66,0.16)" stroke-width="6" stroke-linecap="round">')
    p.append(f'    <line x1="{cx - 150}" y1="{cy - 70}" x2="{cx + 150}" y2="{cy - 96}"/>')
    p.append(f'    <line x1="{cx - 130}" y1="{cy + 66}" x2="{cx + 140}" y2="{cy + 40}"/>')
    p.append(f'    <line x1="{cx - 96}" y1="{cy - 140}" x2="{cx - 120}" y2="{cy + 140}"/>')
    p.append(f'    <line x1="{cx + 88}" y1="{cy - 132}" x2="{cx + 70}" y2="{cy + 138}"/>')
    p.append(f"  </g>")
    p.append(
        f'  <path d="M {cx - 108},{cy + 96} L {cx - 52},{cy + 30} L {cx - 10},{cy + 6} '
        f'L {cx + 26},{cy - 54} L {cx + 92},{cy - 104}" fill="none" stroke="{ACCENT}" '
        f'stroke-width="4" stroke-linecap="round" stroke-linejoin="round"/>'
    )
    p.append(f"  </g>")
    p.append(f'  <circle cx="{cx - 10}" cy="{cy + 6}" r="9" fill="#ffffff" stroke="{ACCENT}" stroke-width="3"/>')
    p.append(f'  <circle cx="{cx - 10}" cy="{cy + 6}" r="3" fill="{ACCENT}"/>')

    # HUD zones
    p.append(
        f'  <path d="M {cx - 96},{cy - 150} A 150,150 0 0 1 {cx + 96},{cy - 150} '
        f'L {cx + 72},{cy - 118} A 124,124 0 0 0 {cx - 72},{cy - 118} Z" '
        f'fill="rgba(45,49,66,0.05)" stroke="{RULE}" stroke-width="1"/>'
    )
    p.append(
        f'  <path d="M {cx - 96},{cy + 150} A 150,150 0 0 0 {cx + 96},{cy + 150} '
        f'L {cx + 72},{cy + 118} A 124,124 0 0 1 {cx - 72},{cy + 118} Z" '
        f'fill="rgba(45,49,66,0.05)" stroke="{RULE}" stroke-width="1"/>'
    )
    # top band content: turn arrow glyph + distance
    p.append(
        f'  <path d="M {cx - 14},{cy - 116} L {cx - 14},{cy - 140} L {cx + 8},{cy - 140}" '
        f'fill="none" stroke="{INK}" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>'
    )
    p.append(
        f'  <text x="{cx + 20}" y="{cy - 128}" fill="{INK}" font-size="16" font-weight="600" '
        f'font-family="{SANS}">120 m</text>'
    )
    # bottom band content
    p.append(
        f'  <text x="{cx}" y="{cy + 136}" fill="{INK}" font-size="14" font-weight="600" '
        f'font-family="{SANS}" text-anchor="middle">3.4 km · 12 min</text>'
    )
    p.append(
        f'  <text x="{cx}" y="{cy + 158}" fill="{MUTED}" font-size="9" font-family="{MONO}" '
        f'text-anchor="middle">87% · −61 dBm · 08:42</text>'
    )

    # numbered badges, all inside the panel and clear of the marker
    badges = [
        (1, cx - 116, cy - 100),
        (2, cx - 140, cy + 44),
        (3, cx + 22, cy - 14),
        (4, cx - 112, cy + 112),
        (5, cx + 116, cy - 116),
    ]
    for num, bx, by in badges:
        p.append(
            f'  <circle cx="{bx}" cy="{by}" r="11" fill="{ACCENT}"/>'
            f'<text x="{bx}" y="{by + 4}" fill="#ffffff" font-size="10" font-weight="600" '
            f'font-family="{MONO}" text-anchor="middle">{num}</text>'
        )

    # right column notes
    notes = [
        ("1", "Top band", "Maneuver icon + distance to the next turn"),
        ("2", "Map canvas", "Static Maps JPEG, decoded once into PSRAM"),
        ("3", "Marker", "Only this object is redrawn at 60 fps"),
        ("4", "Status band", "Remaining distance, ETA, battery, link RSSI"),
        ("5", "Safe area", "Every element inside r ≤ 233 px of 234"),
    ]
    ny = 132
    for num, title, body in notes:
        p.append(
            f'  <circle cx="{450}" cy="{ny - 4}" r="11" fill="{ACCENT}"/>'
            f'<text x="450" y="{ny}" fill="#ffffff" font-size="10" font-weight="600" '
            f'font-family="{MONO}" text-anchor="middle">{num}</text>'
        )
        p.append(
            f'  <text x="472" y="{ny}" fill="{INK}" font-size="12" font-weight="600" font-family="{SANS}">{esc(title)}</text>'
        )
        p.append(
            f'  <text x="472" y="{ny + 18}" fill="{MUTED}" font-size="9" font-family="{MONO}">{esc(body)}</text>'
        )
        ny += 56

    p.append(
        f'  <text x="32" y="452" fill="{SOFT}" font-size="8" font-family="{MONO}" '
        f'letter-spacing="0.06em">panel 468×468 · scale 1:1 · corner mask removes the outer 4 corners</text>'
    )
    p.append(svg_close())
    return "\n".join(p)


# --- page assembly --------------------------------------------------------

PAGES = [
    (
        "architecture.html",
        "TPATH/1 · SYSTEM ARCHITECTURE",
        "Trip-path navigation architecture",
        "The phone owns location, routing and map rendering. The watch owns pixels. "
        "Everything that crosses the link is a TPATH frame.",
        "arch",
        diagram_architecture,
        "<b>Read left to right.</b> Three phone-side producers feed one BLE link; the watch "
        "decodes geometry and frames, projects the route onto the basemap, and flushes the panel. "
        "The API key never leaves the phone.",
    ),
    (
        "startup-sequence.html",
        "TPATH/1 · SESSION STARTUP",
        "Navigation session startup sequence",
        "From BLE connect to the first navigation frame: eleven messages, one of them carrying "
        "the whole map image.",
        "seq",
        diagram_sequence,
        "<b>Solid arrows are calls, dashed arrows are returns.</b> The coral arrow is the moment "
        "the map becomes visible. Every frame after this point is 20 bytes.",
    ),
    (
        "watch-state-machine.html",
        "TPATH/1 · WATCH STATE MACHINE",
        "StopWatch navigation state machine",
        "Eight states, and the two recovery paths that matter: losing the GPS fix, and losing "
        "the BLE link.",
        "state",
        diagram_state,
        "<b>DEGRADED is a display state, not a failure.</b> The watch keeps the last frame on "
        "screen and reports the fix age. SLEEPING disables BLE entirely to reclaim DRAM.",
    ),
    (
        "screen-layout.html",
        "TPATH/1 · ROUND DISPLAY LAYOUT",
        "Round display layout for the navigation face",
        "One static canvas, one moving marker, two text bands — all inside a circle that is "
        "smaller than you expect.",
        "screen",
        diagram_screen,
        "<b>The circle is the constraint.</b> The corner mask of a round panel eats the four "
        "corners of the square canvas, so content is laid out to r ≤ 233 px of the 234 px radius.",
    ),
]


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for filename, eyebrow, title, subtitle, slug, builder, caption in PAGES:
        body = PAGE.format(
            paper=PAPER,
            ink=INK,
            muted=MUTED,
            soft=SOFT,
            rule=RULE,
            sans=SANS,
            mono=MONO,
            serif=SERIF,
            eyebrow=esc(eyebrow),
            title=esc(title),
            subtitle=esc(subtitle),
            svg=builder(),
            caption=caption,
        )
        path = OUT / filename
        path.write_text(body, encoding="utf-8")
        print(f"wrote {path.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
