#!/usr/bin/env python3
"""
AmiWave - the manual in the Amiga archives (AmiWave.readme), made from README.md

README.md is Markdown in UTF-8, for GitHub: read on an Amiga it is full of
asterisks, and its special characters come out as garbage. This writes the
same text plain: ASCII only, LF, lines of at most 76 characters. The parts
about building AmiWave are left out.

Run from the top drawer after changing README.md:
  python3 tools/mkreadme.py            writes docs/AmiWave.readme
  python3 tools/mkreadme.py --check    fails if that file is out of date
"""
import re, sys, textwrap

OUT = "docs/AmiWave.readme"
WIDTH = 76
SKIP = {"Building", "The DSP3210 modules", "The 68060 code"}
CHARS = {"\u25b8": ">", "\u2013": "-", "\u2014": "-", "\u2019": "'", "\u2192": "Right", "\u2190": "Left",
         "\u2191": "Up", "\u2193": "Down", "\u00b0": " degrees ", "\u00e9": "e",
         "\u23ee": "Previous", "\u23ef": "Play", "\u23ed": "Next", "\u2605": "Star", "\u2715": "Close gadget",
         "\u266a": "Music note"}


def chars(s):
    s = s.replace("Releases \u2192 ", "Releases, ").replace(" \u00b0C", " degrees C")
    s = s.replace("\u2191 \u2193", "Up, Down")
    s = "".join(CHARS.get(c, c) for c in s)
    bad = sorted({c for c in s if ord(c) > 126})
    if bad:
        sys.exit("mkreadme.py: no plain form for %r - add it to CHARS" % bad)
    return s


def link(m):
    text, url = m.group(1), m.group(2)
    if url.startswith("#"):
        return text
    return text if text in url else "%s (%s)" % (text, url)


def inline(s):
    """one paragraph, its lines joined: Markdown's marks out, code left as it is"""
    out = []
    for i, part in enumerate(re.split(r"`([^`]*)`", re.sub(r"\[([^\]]*)\]\(([^)]*)\)", link, s))):
        if i % 2 == 0:
            part = re.sub(r"\*\*(.+?)\*\*", r"\1", part)
            part = re.sub(r"(?<![\w*])\*(?!\s)([^*]+?)\*(?![\w*])", r"\1", part)
            part = re.sub(r"<(https?://[^>]*)>", r"\1", part)
        elif " " in part.strip() and not (out and out[-1].endswith('"')):
            part = '"%s"' % part            # a label or command of several words
        out.append(part)
    return chars("".join(out))


def strip_bold(s):
    """**bold** with `code` inside it: the marks out before the code is split off"""
    return re.sub(r"\*\*(.+?)\*\*", r"\1", s, flags=re.S)


def wrap(s, first="", rest=""):
    return textwrap.fill(inline(strip_bold(" ".join(s.split()))), WIDTH, initial_indent=first, subsequent_indent=rest,
                         break_long_words=False, break_on_hyphens=False)


def table(rows):
    cells = [[c.strip() for c in r.strip().strip("|").split("|")] for r in rows]
    head, body = cells[0], cells[2:]
    out = []
    keys = head[0].startswith("Button")
    for r in body:
        term = inline(r[0]) + (" (%s)" % inline(r[1]) if len(r) == 3 else "")
        if keys and len(term) <= 26:
            out.append(wrap(r[-1], "  " + term.ljust(28), " " * 30))
        elif keys:
            out.append("  " + term + "\n" + wrap(r[-1], " " * 30, " " * 30))
        else:
            out.append("  " + term + "\n" + wrap(r[-1], "      ", "      "))
    return "\n".join(out)


def convert(md):
    out, para, first, rest, skipping = [], [], "", "", False
    lines = md.split("\n")

    def flush():
        nonlocal para
        if para:
            out.append(wrap(" ".join(para), first, rest))
            para = []

    i = 0
    while i < len(lines):
        ln = lines[i]
        h = re.match(r"(#+) (.*)", ln)
        if h:
            flush()
            t = inline(h.group(2))
            skipping = t in SKIP
            if not skipping:
                out.append(("" if len(h.group(1)) == 1 else "\n") + t + "\n" + ("=" if len(h.group(1)) == 1 else "-") * len(t))
                out.append("")
            i += 1
            continue
        if skipping:
            i += 1
            continue
        if ln.startswith("|"):
            flush()
            j = i
            while j < len(lines) and lines[j].startswith("|"):
                j += 1
            out.append(table(lines[i:j]))
            i = j
            continue
        if not ln.strip():
            flush()
            if out and out[-1] != "":
                out.append("")
            first = rest = ""
        elif ln.startswith("!["):
            flush()
        elif re.match(r" {4,}\S", ln) and not para:         # a command to type
            out.append(chars(ln))
        elif re.match(r"- ", ln):
            flush()
            first, rest = "- ", "  "
            para = [ln[2:]]
        else:
            if not para:
                first = rest = "  " if ln.startswith("  ") else ""
            para.append(ln.strip())
        i += 1
    flush()
    text = re.sub(r"\n{3,}", "\n\n", "\n".join(out)).strip() + "\n"
    text += "\nThe source, and how to build it: https://github.com/DarrenHD23/AmiWave\n"
    for l in text.split("\n"):
        assert len(l) <= WIDTH + 2 or "://" in l or l.startswith("    "), l
    assert "**" not in text and "`" not in text and "](" not in text, "Markdown left over"
    assert all(32 <= ord(c) < 127 or c == "\n" for c in text)
    return text


text = convert(open("README.md", encoding="utf-8").read())
if "--check" in sys.argv:
    try:
        same = open(OUT, encoding="ascii").read() == text
    except OSError:
        same = False
    if not same:
        sys.exit(OUT + " is out of date: run python3 tools/mkreadme.py and commit it")
    print(OUT, "is up to date")
else:
    with open(OUT, "w", encoding="ascii", newline="\n") as f:
        f.write(text)
    print(OUT, len(text), "bytes")
