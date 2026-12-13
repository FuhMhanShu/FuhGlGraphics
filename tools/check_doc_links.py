#!/usr/bin/env python3
"""Checks relative links in the markdown files: target file exists, #anchor exists in it.
Usage: python3 tools/check_doc_links.py [--quiet]   (exit 1 on any broken link)"""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINK = re.compile(r'(?<!\!)\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)|!\[[^\]]*\]\(([^)\s]+)\)')
FENCE = re.compile(r'^\s*(```|~~~)')

def slug(h):
    h = re.sub(r'[`*]', '', h.strip().lower())
    h = re.sub(r'[^\w\- ]', '', h, flags=re.UNICODE)
    return h.replace(' ', '-')

def anchors(path, cache={}):
    if path not in cache:
        out, fence = set(), False
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            if FENCE.match(line): fence = not fence; continue
            if not fence and line.startswith('#'):
                out.add(slug(line.lstrip('#')))
            if not fence:
                out.update(re.findall(r'<a id="([^"]+)"', line))  # explicit HTML anchors
        cache[path] = out
    return cache[path]

files = [p for p in ROOT.rglob('*.md') if not any(x in p.parts for x in ('build', '_deps', '.git', 'node_modules'))]
bad = 0
for md in sorted(files):
    fence = False
    for n, line in enumerate(md.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
        if FENCE.match(line): fence = not fence; continue
        if fence: continue
        line = re.sub(r'`[^`]*`', '', line)           # ignore inline code
        for m in LINK.finditer(line):
            target = m.group(1) or m.group(2)
            if re.match(r'^[a-z]+:', target) or target.startswith('#') and False: continue
            path, _, frag = target.partition('#')
            dest = md if not path else (md.parent / path).resolve()
            if not dest.exists():
                print(f'{md.relative_to(ROOT)}:{n}: missing file {target}'); bad += 1; continue
            if frag and dest.suffix == '.md' and slug(frag) not in anchors(dest) and frag not in anchors(dest):
                print(f'{md.relative_to(ROOT)}:{n}: missing anchor {target}'); bad += 1
print(f'{len(files)} markdown files checked, {bad} broken link(s)')
sys.exit(1 if bad else 0)
