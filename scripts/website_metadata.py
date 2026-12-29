"""Supply page-specific descriptions, social metadata and discovery references."""
from pathlib import Path
from html import escape
from html.parser import HTMLParser
import re
import sys
import xml.etree.ElementTree as ET

ORIGIN = "https://ruchirchawdhry.github.io/wintray/"
PAGES = {
    "": ("WinTray — Native Windows system tray for Lua", "Native Windows notification-area icons, menus, tooltips and notifications for Lua and embedded Lua hosts."),
    "installation/": ("Install WinTray on Windows", "Build and install the WinTray Lua extension with LuaRocks, MSVC and the matching Lua ABI."),
    "api/": ("WinTray Lua API reference", "Create tray icons, native popup menus, notifications and poll Windows events with WinTray."),
    "embedding/": ("Embed WinTray in C and .NET applications", "Use WinTray with an embedded Lua VM, native DLL loading and owner-thread event handling."),
    "releases/": ("WinTray release notes and compatibility", "Track Windows WinTray releases, supported Lua runtime ABIs and verified compatibility."),
}
class Metadata(HTMLParser):
    def __init__(self):
        super().__init__()
        self.meta = {}
        self.links = []
    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == "meta":
            k = a.get("name") or a.get("property")
            if k:
                self.meta[k] = a.get("content")
        elif tag == "link":
            self.links.append(a)

def inject(path, route, title, description):
    text = path.read_text(encoding="utf-8")
    text = re.sub(r"<title>.*?</title>", f"<title>{escape(title)}</title>", text, count=1, flags=re.S)
    values = {"description":description, "og:title":title, "og:description":description,
              "og:type":"website", "og:url":ORIGIN+route, "og:image":ORIGIN+"social-preview.png",
              "twitter:card":"summary_large_image", "twitter:title":title,
              "twitter:description":description, "twitter:image":ORIGIN+"social-preview.png"}
    for key in values:
        text = re.sub(r'<meta\b(?=[^>]*(?:name|property)=["\']'+re.escape(key)+r'["\'])[^>]*>', "", text, flags=re.I)
    tags = []
    for key, value in values.items():
        attr = "property" if key.startswith("og:") else "name"
        tags.append(f'<meta {attr}="{key}" content="{escape(value, quote=True)}">')
    tags.append(f'<link rel="alternate" type="application/rss+xml" title="WinTray releases" href="{ORIGIN}feed.rss">')
    tags.append(f'<link rel="icon" type="image/svg+xml" href="{ORIGIN}icon.svg">')
    text = text.replace("</head>", "".join(tags)+"</head>", 1)
    path.write_text(text, encoding="utf-8")
    parsed = Metadata()
    parsed.feed(text)
    assert all(parsed.meta.get(k)==v for k,v in values.items()), path
    assert any(l.get("rel")=="canonical" and l.get("href")==ORIGIN+route for l in parsed.links), path
    assert 'application/ld+json' in text, path

def main(dist):
    for route,(title,description) in PAGES.items():
        inject(dist/route/"index.html", route, title, description)
    for file in ("llms.txt","llms-all.txt","robots.txt","sitemap.xml","feed.rss","pinterest.rss","social-preview.png"):
        assert (dist/file).is_file(), file
    for file in ("sitemap.xml","feed.rss","pinterest.rss"):
        ET.parse(dist/file)
    assert (dist/"llms-all.txt").read_bytes() == (dist/"llms-full.txt").read_bytes()
    print("Verified five unique titles/descriptions, canonicals, social cards, and all discovery files.")

if __name__ == "__main__":
    main(Path(sys.argv[1]))
