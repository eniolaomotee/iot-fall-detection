"""Builds report.pdf from report.md.

    uv run --with markdown python docs/build_pdf.py
    (or: pip install markdown, then python docs/build_pdf.py)

Needs Google Chrome for the HTML to PDF step.
"""
import re
import subprocess
import sys
from pathlib import Path

import markdown

HERE = Path(__file__).resolve().parent
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"

CSS = """
@page { size: A4; margin: 20mm 18mm 20mm 18mm;
        @bottom-center { content: counter(page); font: 9pt Helvetica, Arial, sans-serif; color: #6b7280; } }
@page :first { @bottom-center { content: none; } }
* { box-sizing: border-box; }
body { font: 10.5pt/1.5 Georgia, 'Times New Roman', serif; color: #1b2333; margin: 0; }
h1, h2, h3, th, .toc, figcaption, .cover { font-family: Helvetica, Arial, sans-serif; }
h2 { font-size: 16pt; color: #14315c; border-bottom: 1.5pt solid #14315c; padding-bottom: 3pt;
     margin: 22pt 0 10pt; break-after: avoid; }
h3 { font-size: 12pt; color: #14315c; margin: 16pt 0 6pt; break-after: avoid; }
p { margin: 0 0 8pt; orphans: 3; widows: 3; }
ul, ol { margin: 0 0 8pt; padding-left: 18pt; }
li { margin-bottom: 2pt; }
table { border-collapse: collapse; width: 100%; margin: 6pt 0 12pt; font: 9pt/1.35 Helvetica, Arial, sans-serif; break-inside: avoid; }
th { background: #14315c; color: #fff; text-align: left; padding: 4pt 6pt; font-weight: 600; }
td { padding: 4pt 6pt; border-bottom: 0.5pt solid #cfd6e2; vertical-align: top; }
tr:nth-child(even) td { background: #f5f7fb; }
code { font: 8.8pt Menlo, Consolas, monospace; background: #eef1f6; padding: 0.5pt 2.5pt; border-radius: 2pt; }
pre { background: #f5f7fb; border: 0.5pt solid #cfd6e2; border-radius: 3pt; padding: 7pt 9pt; break-inside: avoid; margin: 6pt 0 12pt; }
pre code { background: none; padding: 0; font-size: 8.5pt; }
blockquote { margin: 8pt 0 12pt; padding: 6pt 10pt; background: #fff7e6; border-left: 3pt solid #d9930d;
             font: 9.5pt/1.4 Helvetica, Arial, sans-serif; break-inside: avoid; }
blockquote p { margin: 0; }
figure { margin: 10pt 0 14pt; text-align: center; break-inside: avoid; }
figure img { max-width: 100%; max-height: 105mm; border: 0.5pt solid #cfd6e2; border-radius: 2pt; }
figure.photo img { max-height: 95mm; }
figure.diagram img { border: none; max-height: none; width: 100%; }
figcaption { font-size: 8.8pt; color: #4b5563; margin-top: 4pt; text-align: center; }
.cover { height: 250mm; display: flex; flex-direction: column; justify-content: center; break-after: page; }
.cover h1 { font-size: 30pt; line-height: 1.15; color: #14315c; margin: 0 0 10pt; }
.cover > p:first-of-type { font-size: 14pt; color: #4b5563; margin-bottom: 28pt; }
.cover ul { list-style: none; padding: 14pt 0 0; margin: 0 0 26pt; border-top: 2pt solid #14315c; font-size: 11pt; }
.cover li { margin-bottom: 5pt; }
.toc { break-after: page; }
.toc h2, h2.first { margin-top: 0; }
.toc ol { list-style: none; padding: 0; font-size: 10.5pt; }
.toc li { padding: 3.5pt 0; border-bottom: 0.5pt dotted #b8c0cf; }
.toc a { color: #1b2333; text-decoration: none; }
"""


def main():
    text = (HERE / "report.md").read_text(encoding="utf-8")
    body = markdown.markdown(text, extensions=["tables", "fenced_code", "sane_lists"])

    # Image followed by an italic caption becomes a figure.
    def figure(m):
        src, alt, caption = m.group(2), m.group(1), m.group(3)
        kind = "diagram" if src.endswith(".svg") else "photo" if "hw_" in src else "shot"
        return (f'<figure class="{kind}"><img src="{src}" alt="{alt}">'
                f"<figcaption>{caption}</figcaption></figure>")
    body = re.sub(r'<p><img alt="([^"]*)" src="([^"]+)" ?/?></p>\s*<p><em>(.*?)</em></p>',
                  figure, body, flags=re.S)

    # Anchors and table of contents from the h2 headings.
    toc = []
    def anchor(m):
        title = m.group(1)
        slug = "s" + str(len(toc))
        toc.append((slug, re.sub(r"<[^>]+>", "", title)))
        return f'<h2 id="{slug}">{title}</h2>'
    body = re.sub(r"<h2>(.*?)</h2>", anchor, body)

    cover, rest = body.split("<h2", 1)
    rest = "<h2" + rest
    rest = rest.replace('<h2 id="s0">', '<h2 class="first" id="s0">', 1)
    toc_html = '<nav class="toc"><h2>Contents</h2><ol>' + "".join(
        f'<li><a href="#{s}">{t}</a></li>' for s, t in toc) + "</ol></nav>"

    html = (f'<!DOCTYPE html><html lang="en"><head><meta charset="utf-8">'
            f"<title>Real-Time IoT Fall Detection and Monitoring</title><style>{CSS}</style></head>"
            f'<body><section class="cover">{cover}</section>{toc_html}{rest}</body></html>')
    out_html = HERE / "report.html"
    out_html.write_text(html, encoding="utf-8")

    out_pdf = HERE / "report.pdf"
    subprocess.run([CHROME, "--headless=new", "--disable-gpu", "--no-pdf-header-footer",
                    f"--print-to-pdf={out_pdf}", out_html.as_uri()],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("wrote", out_pdf)


if __name__ == "__main__":
    sys.exit(main())
