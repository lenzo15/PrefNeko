"""Regenerate the Windows icon from the same geometry as prefneko.svg (Pillow)."""
from pathlib import Path
from PIL import Image, ImageDraw

scale = 4
image = Image.new("RGBA", (256 * scale, 256 * scale))
draw = ImageDraw.Draw(image)
draw.rounded_rectangle((8*scale, 8*scale, 248*scale, 248*scale), radius=60*scale, fill="#7866d5")
points = [(48,136), (85,136), (108,79), (144,180), (170,111), (187,136), (208,136)]
draw.line([(x*scale,y*scale) for x,y in points], fill="white", width=12*scale, joint="curve")
for x, y in points:
    draw.ellipse(((x-6)*scale,(y-6)*scale,(x+6)*scale,(y+6)*scale), fill="white")
image.resize((256,256), Image.Resampling.LANCZOS).save(Path(__file__).resolve().parents[1] / "resources" / "windows" / "prefneko.ico", sizes=[(16,16),(24,24),(32,32),(48,48),(64,64),(128,128),(256,256)])
