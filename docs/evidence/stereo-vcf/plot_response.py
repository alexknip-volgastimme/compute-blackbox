"""Render the measured response CSV as four logarithmic-frequency SVG panels."""
import argparse
import csv
import math
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv_file", type=Path)
    parser.add_argument("svg_file", type=Path)
    args = parser.parse_args()
    with args.csv_file.open(newline="") as stream:
        rows = list(csv.DictReader(stream))

    modes = ("LP24", "LP12", "BP", "HP")
    resonances = {0: "#2563eb", 50: "#15803d", 100: "#b91c1c"}
    frequencies = sorted({float(row["frequency_hz"]) for row in rows})
    gains = [float(row["gain_db"]) for row in rows]
    low_db = 10 * math.floor(min(gains) / 10)
    high_db = 10 * math.ceil(max(gains) / 10)
    log_min, log_max = map(math.log10, (frequencies[0], frequencies[-1]))
    panel_width, panel_height = 360, 200
    parts = ['<svg xmlns="http://www.w3.org/2000/svg" width="930" height="640" viewBox="0 0 930 640">',
             '<rect width="100%" height="100%" fill="white"/>',
             '<g font-family="sans-serif" font-size="12" fill="#17212c">',
             '<text x="40" y="33" font-size="22">STEREO VCF measured gain (dB)</text>']
    for i, (res, color) in enumerate(resonances.items()):
        parts.append(f'<text x="{44+i*105}" y="58" fill="{color}">RES {res}</text>')

    for i, mode in enumerate(modes):
        left, top = 60 + (i % 2)*455, 106 + (i // 2)*275

        def x(hz):
            return left + panel_width*(math.log10(hz)-log_min)/(log_max-log_min)

        def y(db):
            return top + panel_height*(high_db-db)/(high_db-low_db)

        parts.append(f'<text x="{left}" y="{top-14}" font-size="15">{mode}</text>')
        for db in range(low_db, high_db + 1, 10):
            pos = y(db)
            parts.append(f'<path d="M {left} {pos} h {panel_width}" stroke="#d6dde4"/>')
            parts.append(f'<text x="{left-10}" y="{pos+4}" text-anchor="end">{db}</text>')
        for hz in frequencies:
            pos = x(hz)
            parts.append(f'<path d="M {pos} {top} v {panel_height}" stroke="#e5e9ef"/>')
            parts.append(f'<text x="{pos}" y="{top+panel_height+19}" text-anchor="middle">{hz:g}</text>')
        parts.append(f'<text x="{left+panel_width/2}" y="{top+panel_height+40}" text-anchor="middle">Hz</text>')
        for res, color in resonances.items():
            samples = sorted((float(r["frequency_hz"]), float(r["gain_db"])) for r in rows
                             if r["type"] == mode and int(r["res"]) == res)
            points = [(x(hz), y(db)) for hz, db in samples]
            vertices = " ".join(f"{px:.2f},{py:.2f}" for px, py in points)
            parts.append(f'<polyline points="{vertices}" fill="none" stroke="{color}" stroke-width="2"/>')
            parts.extend(f'<circle cx="{px:.2f}" cy="{py:.2f}" r="3" fill="{color}"/>' for px, py in points)
    args.svg_file.write_text("\n".join(parts + ["</g>", "</svg>"]) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
