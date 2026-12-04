"""Regenerate the Windows icon from prefneko.svg (requires Pillow)."""
from pathlib import Path
from xml.etree import ElementTree

from PIL import Image, ImageDraw

resources = Path(__file__).resolve().parents[1] / "resources" / "windows"
svg = ElementTree.parse(resources / "prefneko.svg").getroot()
background, trace = svg
size = int(svg.attrib["width"])
scale = 4

image = Image.new("RGBA", (size * scale, size * scale))
draw = ImageDraw.Draw(image)
x, y, width, height = (int(background.attrib[key]) * scale for key in ("x", "y", "width", "height"))
draw.rounded_rectangle(
    (x, y, x + width - 1, y + height - 1),
    radius=int(background.attrib["rx"]) * scale,
    fill=background.attrib["fill"],
)

points = [tuple(int(n) * scale for n in pair.split(",")) for pair in trace.attrib["points"].split()]
color = trace.attrib["stroke"]
stroke = int(trace.attrib["stroke-width"]) * scale
radius = stroke / 2
draw.line(points, fill=color, width=stroke, joint="curve")
for x, y in points:
    draw.ellipse((x - radius, y - radius, x + radius - 1, y + radius - 1), fill=color)

image.resize((size, size), Image.Resampling.LANCZOS).save(
    resources / "prefneko.ico",
    sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
)
