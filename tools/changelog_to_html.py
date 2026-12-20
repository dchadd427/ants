#!/usr/bin/env python3
"""Turns the changelog (Markdown) into a standalone page of the beta site: CHANGELOG.md into /changelog (changelog.html).

Usage: changelog_to_html.py IN.md OUT.html [REPO_BLOB_URL]
           [--version vX.Y.Z] [--build-id ID] [--whats-new OUT.json]

  --version, --build-id, --build-date   build stamps carried by the shared topbar as data-version, data-build and data-built

  --whats-new OUT.json    also writes the data file of the update notice (web/update_notice.js, docs/SITE_NAV.md "The update notice"): the live version (--version is required) and the newest
                          releases, each with only the bullets under **For players:** and **Fixes:** (see whats_new() below), never a title, a link or a commit

An HTML comment (<!-- ... -->, the template at the top of CHANGELOG.md) is dropped, and so is every paragraph of the label **Details:** (the commit range links; tools/public_changelog.py
is the one place that reads a paragraph of a label).

The page shares the lobby theme and topbar. Long lines scroll inside their own panels.

The page is the whole list of releases (a long page that works without JavaScript); a small inline script shows it in pages (PAGE_SIZE releases, PAGE_SIZE_PHONE on a phone), named by the versions
they hold, and the address of a release (#v0-12-30 or #v0.12.30) opens the page that has it. The script touches nothing it cannot put back: it hides the releases of the other pages and adds the page
bar at the top and the Newer / Older bar at the bottom, so tests/scripts/web_changelog_pages_check.js runs it on the generated page with a small fake of the DOM.

No dependencies (the Emscripten build image only has the standard library). It understands exactly the Markdown subset the changelog
uses: one `#` title, paragraphs, `##` version headings, `- ` bullets with indented continuation lines, `code`, **bold** and [links](url).
Relative links (README.md, docs/...) are pointed at the repository, because those files are not part of the site.
"""
import argparse
import html
import json
import os
import posixpath
import re
import sys

try:
    import public_changelog                 # the one place that knows what a paragraph of a label is (tools/public_changelog.py; the image copies it beside this file)
except ImportError:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import public_changelog

# The paragraphs that the page leaves out: the commit range links
PAGE_LEFT_OUT = ("Details",)
DEFAULT_REPO_BLOB = "https://github.com/dchadd427/ants/blob/main/"

# Releases to a page of the page (the script rounds the count of pages, so that the last page is never shorter than half a page), the same on a phone, and the width up to which the page is a phone's
PAGE_SIZE = 10
PAGE_SIZE_PHONE = 5
PHONE_WIDTH = 700

# Page-specific layout and controls use the shared site palette.
STYLE = """.pt { display: block; margin: 12px 0 20px; }
.pt h1 { color: var(--gold); font-size: clamp(28px, 4vw, 38px); letter-spacing: -.025em; }
.pt p { margin: 6px 0 0; color: var(--text-dim); line-height: 1.5; }
main { margin-bottom: 36px; }
.panel { margin-bottom: 18px; padding: 20px 24px; overflow-x: auto; overflow-wrap: anywhere;
    background: var(--card-surface); border: 1px solid var(--border); box-shadow: var(--shadow-card); color: var(--text); }
.panel > :last-child { margin-bottom: 0; }
.panel p, .panel li { font-size: 15px; line-height: 1.6; }
.panel p { margin: 0 0 10px; }
.panel ul { margin: 0 0 16px; padding-left: 22px; }
.panel li + li { margin-top: 8px; }
.panel li::marker { color: var(--gold); }
.panel strong { font-weight: 700; color: var(--text); }
.panel p > strong:first-child { color: var(--gold); }
.panel a { color: var(--link); text-underline-offset: 3px; }
.panel a:hover { color: var(--gold); }
.panel code { background: var(--input-bg); border: 1px solid var(--border-strong); color: var(--text); border-radius: 5px; padding: 1px 5px; }
.intro { background: var(--glass-card); color: var(--text-dim); }
.intro p { font-size: 14px; }
section.panel { scroll-margin-top: 16px; }
section:hover { border-color: var(--border-gold); }
section h2 { margin: 0 0 16px; padding-bottom: 14px; border-bottom: 1px solid var(--border);
    color: var(--text); font-size: 19px; font-weight: 700; line-height: 1.55; }
.rel { display: inline-block; vertical-align: middle; margin-right: 8px; padding: 3px 11px; border-radius: 999px;
    background: var(--gold); color: var(--on-gold); font-size: 14px; font-variant-numeric: tabular-nums; }
main:not(.paged) section:target { border-color: var(--gold); }
section.deep { border-color: var(--gold); }
details.versions { padding: 0; }
.versions summary { cursor: pointer; padding: 15px 20px; font-size: 15px; font-weight: 700; color: var(--gold); }
.versions summary:hover { background: var(--glass-hover); }
.versions nav { display: flex; flex-wrap: wrap; gap: 7px; padding: 4px 20px 16px; max-height: 18rem; overflow-y: auto; }
.versions a { padding: 6px 10px; background: var(--glass-card); color: var(--text-dim); border: 1px solid var(--border-strong);
    border-radius: 999px; font-size: 14px; text-decoration: none; }
.versions a.here { background: var(--accent-soft); color: var(--gold); border-color: var(--border-gold); font-weight: 700; }
.pager { display: flex; flex-wrap: wrap; align-items: center; gap: 10px; padding: 14px; }
.pager.tabs { display: grid; grid-template-columns: repeat(auto-fill, minmax(140px, 1fr)); }
.pager .tab { display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 3px; min-height: 52px;
    padding: 6px 8px; font-size: 15px; line-height: 1.2; color: var(--text); text-decoration: none;
    background: var(--glass-card); border: 1px solid var(--border-strong); border-radius: 8px; }
.pager .tab span { font-size: 13px; color: var(--text-dim); }
.versions a:hover, .pager .tab:hover { background: var(--glass-hover); border-color: var(--gold); color: var(--gold); }
.pager .tab.on { background: var(--gold); color: var(--on-gold); border-color: var(--gold); }
.pager .tab.on span { color: inherit; }
.pager.foot { justify-content: space-between; }
.pager .btn { min-height: 44px; min-width: 100px; color: var(--text); text-decoration: none; }
.pager .off { opacity: .45; cursor: default; pointer-events: none; box-shadow: none; }
.pager .where { color: var(--text-dim); font-size: 14px; text-align: center; }
.panel :focus-visible { outline: 2px solid var(--gold); outline-offset: 2px; }
.versions summary:focus-visible { outline-offset: -3px; }
@media (max-width: @PHONE_WIDTH@px) {
    .pt { margin: 4px 0 16px; }
    .panel { padding: 14px; margin-bottom: 14px; }
    section h2 { font-size: 17px; }
    .versions summary { padding: 14px; }
    .versions nav { padding: 4px 14px 12px; max-height: 12rem; }
    .pager { padding: 10px; gap: 8px; }
    .pager .prev, .pager .next { flex: 1 1 40%; min-height: 44px; }
    .pager .where { order: 1; flex: 1 1 100%; }
    .pager.tabs { grid-template-columns: repeat(3, minmax(0, 1fr)); }
    .pager .tab { padding: 6px 2px; font-size: 14px; }
    .pager .tab span { font-size: 12px; }
}""".replace("@PHONE_WIDTH@", str(PHONE_WIDTH))

# The page's one script: shows the releases in pages. Without it (or when it fails) the page is the whole list. It reads the sections of <main> and the labels of the version list (the details
# element with the id "versions"), hides the sections of the other pages, and puts a bar of page tabs above the list of versions and a Newer / Older bar below the last release. The address is the
# state: #<release id> (a dot in it is a dash: #v0.12.30 is #v0-12-30) is the page that holds the release and the release is framed in gold (the class "deep": :target would not match the dotted form),
# no address is the first page, so the browser's own Back and Forward move between pages; a link of the bars is an ordinary link to the first release of its page and frames nothing. Run by node, with a small fake of the DOM, in tests/scripts/web_changelog_pages_check.js.
SCRIPT = r"""(function () {
  var SIZE = @SIZE@, PHONE_SIZE = @PHONE_SIZE@, PHONE_QUERY = '(max-width: @PHONE_WIDTH@px)';
  var main = document.getElementsByTagName('main')[0], versions = document.getElementById('versions');
  var secs = [], index = {}, labels = {}, kids = main.children, chips = versions ? versions.getElementsByTagName('a') : [], i;
  for (i = 0; i < kids.length; i++) if (kids[i].tagName === 'SECTION') { index[kids[i].id] = secs.length; secs.push(kids[i]); }
  for (i = 0; i < chips.length; i++) labels[chips[i].getAttribute('href').slice(1)] = chips[i].textContent;
  var mq = window.matchMedia(PHONE_QUERY), size, pages, cur = 0, top = null, foot = null, tabs = [], prev, next, where, folded = false, clicked = null;
  function make(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text) e.textContent = text;
    return e;
  }
  function pageOf(k) { return Math.min(Math.floor(k / size), pages - 1); }
  function firstOf(p) { return p * size; }
  function lastOf(p) { return p === pages - 1 ? secs.length - 1 : (p + 1) * size - 1; }
  function label(k) { return labels[secs[k].id] || secs[k].id; }
  function endLabel(k) { return /^v\d/.test(label(k)) ? label(k) : 'older'; }
  function link(e, p) { e.setAttribute('href', '#' + secs[firstOf(p)].id); e.removeAttribute('aria-disabled'); e.classList.remove('off'); }
  function drop(e) { if (e && e.parentNode) e.parentNode.removeChild(e); }
  function noted(e) {
    var a = e.target;
    while (a && a.tagName !== 'A') a = a.parentNode;
    clicked = a ? a.getAttribute('href') : null;
  }
  function wanted() {
    var raw = location.hash.slice(1), id;
    if (!raw) return -2;
    try { id = decodeURIComponent(raw).toLowerCase().replace(/\./g, '-'); } catch (e) { return -1; }
    return index.hasOwnProperty(id) ? index[id] : -1;
  }
  function make_bars() {
    var p, a;
    top = make('nav', 'pager tabs panel');
    top.id = 'pages-top';
    top.setAttribute('aria-label', 'Release pages');
    tabs = [];
    for (p = 0; p < pages; p++) {
      a = make('a', 'tab');
      a.setAttribute('href', '#' + secs[firstOf(p)].id);
      a.setAttribute('aria-label', 'Page ' + (p + 1) + ', ' + label(firstOf(p)) + ' to ' + endLabel(lastOf(p)));
      a.appendChild(make('b', '', label(firstOf(p))));
      a.appendChild(make('span', '', 'to ' + endLabel(lastOf(p))));
      top.appendChild(a);
      tabs.push(a);
    }
    top.addEventListener('click', noted);
    main.insertBefore(top, versions || secs[0]);
    foot = make('nav', 'pager foot panel');
    foot.setAttribute('aria-label', 'Newer and older releases');
    prev = make('a', 'btn sm prev', '\u00ab Newer');
    prev.setAttribute('rel', 'prev');
    where = make('span', 'where');
    where.setAttribute('role', 'status');
    next = make('a', 'btn sm next', 'Older \u00bb');
    next.setAttribute('rel', 'next');
    foot.appendChild(prev);
    foot.appendChild(where);
    foot.appendChild(next);
    foot.addEventListener('click', noted);
    main.appendChild(foot);
  }
  function show(p) {
    var k, a, id;
    cur = p;
    for (k = 0; k < secs.length; k++) {
      secs[k].hidden = pageOf(k) !== p;
    }
    for (k = 0; k < tabs.length; k++) {
      tabs[k].classList.toggle('on', k === p);
      if (k === p) tabs[k].setAttribute('aria-current', 'page'); else tabs[k].removeAttribute('aria-current');
    }
    for (k = 0; k < chips.length; k++) {
      id = chips[k].getAttribute('href').slice(1);
      chips[k].classList.toggle('here', index.hasOwnProperty(id) && pageOf(index[id]) === p);
    }
    if (p > 0) link(prev, p - 1); else { prev.removeAttribute('href'); prev.setAttribute('aria-disabled', 'true'); prev.classList.add('off'); }
    if (p < pages - 1) link(next, p + 1); else { next.removeAttribute('href'); next.setAttribute('aria-disabled', 'true'); next.classList.add('off'); }
    where.textContent = 'Page ' + (p + 1) + ' of ' + pages;
  }
  function apply(keep) {
    var k;
    size = mq.matches ? PHONE_SIZE : SIZE;
    pages = Math.max(1, Math.round(secs.length / size));
    drop(top);
    drop(foot);
    top = foot = null;
    if (pages < 2) {
      for (k = 0; k < secs.length; k++) secs[k].hidden = false;
      main.classList.remove('paged');
      return;
    }
    main.classList.add('paged');
    make_bars();
    show(pageOf(keep));
    if (versions && !folded) { folded = true; versions.removeAttribute('open'); }
  }
  function frame(k) {
    for (var j = 0; j < secs.length; j++) secs[j].classList.toggle('deep', j === k);
  }
  function reveal(k) { if (k >= 0) (k === firstOf(cur) ? top : secs[k]).scrollIntoView(); }
  function route() {
    var k = wanted(), keep = clicked !== null && clicked === location.hash;
    clicked = null;
    if (!top || k === -1) return;
    show(k < 0 ? 0 : pageOf(k));
    frame(keep ? -1 : k);
    reveal(k);
    if (keep) tabs[cur].focus({ preventScroll: true });
  }
  function resized() { apply(top ? firstOf(cur) : 0); }
  var start = wanted();
  apply(Math.max(0, start));
  if (top) { frame(start); reveal(start); }
  window.addEventListener('hashchange', route);
  if (mq.addEventListener) mq.addEventListener('change', resized); else if (mq.addListener) mq.addListener(resized);
})();"""
SCRIPT = SCRIPT.replace("@SIZE@", str(PAGE_SIZE)).replace("@PHONE_SIZE@", str(PAGE_SIZE_PHONE)).replace("@PHONE_WIDTH@", str(PHONE_WIDTH))

PAGE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>What\u2019s new \u2014 Ants!</title>
<meta name="description" content="What changed in each version of Ants!: new features, fixes and changes to the rules, newest first.">
<meta name="robots" content="max-image-preview:large">
<link rel="canonical" href="@@SITE_ORIGIN@@/changelog">
<meta property="og:site_name" content="Ants!">
<meta property="og:type" content="website">
<meta property="og:title" content="What\u2019s new \u2014 Ants!">
<meta property="og:description" content="What changed in each version of Ants!: new features, fixes and changes to the rules, newest first.">
<meta property="og:url" content="@@SITE_ORIGIN@@/changelog">
<meta property="og:image" content="@@SITE_ORIGIN@@/front/og_banner.png">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta property="og:image:alt" content="Ants &amp; Uncles \u2014 3D Multiplayer RTS remake with four 3D ant classes">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:image" content="@@SITE_ORIGIN@@/front/og_banner.png">
<link rel="icon" type="image/png" sizes="96x96" href="/favicon-96.png?v=89fbbb1d">
<link rel="icon" type="image/png" sizes="48x48" href="/favicon-48.png?v=44b55c94">
<link rel="icon" type="image/png" sizes="32x32" href="/favicon.png?v=4ccaafcc">
<link rel="shortcut icon" href="/favicon.ico?v=b5583477">
<link rel="apple-touch-icon" sizes="180x180" href="/apple-touch-icon.png?v=4a497fc3">
<meta name="color-scheme" content="dark light">
<meta name="theme-color" content="#070b10">
<link rel="preload" href="/front/LibreFranklin-Medium.ttf" as="font" type="font/ttf" crossorigin>
<script src="/site_theme_sync.js"></script>
<link rel="stylesheet" href="/front/classic.css">
<link rel="stylesheet" href="/update_notice.css">
<link rel="stylesheet" href="/site_theme.css">
<link rel="stylesheet" href="/front/topnav.css">
<style>
{style}
</style>
</head>
<body>
<div class="screen">
<header class="topnav topnav--site" data-topnav-page="changelog"{stamps}></header>
<div class="wrap narrow">
<div class="pt"><h1>{title}</h1><p>Features, fixes and rule changes, newest first. Generated from {source} when the site image is built.</p></div>
<main>
{intro}
<details class="versions panel" id="versions" open><summary>Jump to a version</summary><nav aria-label="Versions">{nav}</nav></details>
{sections}
</main>
<script>
{script}
</script>
</div>
</div>
<script src="/site_topnav.js"></script>
<script src="/update_notice.js"></script>
<script src="/analytics.js"></script>
</body>
</html>
"""


def repo_path(url):
    """A relative link of the changelog (a file in the repository's root) as a path from the root: "./docs/BOTS.md" is "docs/BOTS.md" (./ and a leading / are dropped, a #anchor is kept)."""
    path = url.split("#", 1)[0]
    anchor = url[len(path):]
    if path.startswith("/"):
        joined = path.lstrip("/")
    else:
        joined = posixpath.normpath(path) if path else ""
    joined = joined.lstrip("./")
    if path.endswith("/") and joined and not joined.endswith("/"):
        joined += "/"
    return joined + anchor


def inline(text, repo_blob):
    """Escape, then turn `code`, **bold** and [text](url) into HTML. A relative link goes to the file of the repository (repo_blob + its path)."""
    text = html.escape(text, quote=False)
    codes = []

    def keep_code(m):
        codes.append("<code>" + m.group(1) + "</code>")
        return "\x00%d\x00" % (len(codes) - 1)

    text = re.sub(r"`([^`]+)`", keep_code, text)
    text = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", text)

    def link(m):
        label, url = m.group(1), m.group(2)
        if not re.match(r"^(https?://|#|mailto:)", url):
            url = repo_blob + repo_path(url)
        return '<a href="%s">%s</a>' % (html.escape(url, quote=True), label)

    text = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", link, text)
    return re.sub(r"\x00(\d+)\x00", lambda m: codes[int(m.group(1))], text)


def stamp_attributes(version, build_id, build_date=""):
    """Return escaped topbar attributes for the available build stamps."""
    out = ""
    for name, value in (("data-version", version), ("data-build", build_id), ("data-built", build_date)):
        if value:
            out += ' %s="%s"' % (name, html.escape(value, quote=True))
    return out


def slug(heading):
    m = re.match(r"^(v\d+(?:\.\d+)*)", heading)
    base = m.group(1) if m else heading.split("(")[0]
    return re.sub(r"[^a-z0-9]+", "-", base.lower()).strip("-") or "section"


def convert(md, repo_blob, version="", build_id="", build_date="", source="CHANGELOG.md"):
    md = re.sub(r"<!--.*?-->", "", md, flags=re.S)
    md = "\n".join(public_changelog.without_labels(md.split("\n"), PAGE_LEFT_OUT))
    title = "What\u2019s new"
    intro, sections, nav = [], [], []
    current = None                       # [id, heading html, blocks]
    paragraph, item = [], None

    def flush_paragraph():
        nonlocal paragraph
        if paragraph:
            block = "<p>" + inline(" ".join(paragraph), repo_blob) + "</p>"
            (current[2] if current else intro).append(block)
            paragraph = []

    def flush_item():
        nonlocal item
        if item is not None:
            target = current[2] if current else intro
            if not target or not target[-1].startswith("<ul>"):
                target.append("<ul>")
            elif target[-1].endswith("</ul>"):
                target[-1] = target[-1][:-len("</ul>")]                  # a bullet after a blank line goes on with the list (it was left outside it, with a stray </ul> at the end)
            target[-1] += "<li>" + inline(" ".join(item), repo_blob) + "</li>"
            item = None

    def close_lists(blocks):
        return [b + "</ul>" if b.startswith("<ul>") and not b.endswith("</ul>") else b for b in blocks]

    for raw in md.splitlines():
        line = raw.rstrip()
        if line.startswith("# "):
            flush_paragraph()
            flush_item()
            title = line[2:].strip()
        elif line.startswith("## "):
            flush_paragraph()
            flush_item()
            if current:
                current[2] = close_lists(current[2])
                sections.append(current)
            heading = BRACKETED_RELEASE.sub(r"## v\1 - \2", line)[3:].strip()
            m = re.match(r"^(v\d+(?:\.\d+)*)\s*(.*)$", heading)
            if m:
                rest = re.sub(r"^[-\s]+", "", m.group(2))
                head_html = '<span class="rel">%s</span>%s' % (html.escape(m.group(1)), (" " + inline(rest, repo_blob)) if rest else "")
                short = m.group(1)
            else:
                head_html = inline(heading, repo_blob)
                short = heading.split("(")[0].strip() or heading
            current = [slug(heading), head_html, []]
            nav.append('<a href="#%s">%s</a>' % (current[0], html.escape(short)))
        elif line.startswith("- "):
            flush_paragraph()
            flush_item()
            item = [line[2:].strip()]
        elif line.startswith("  ") and item is not None:
            item.append(line.strip())
        elif not line.strip():
            flush_paragraph()
            flush_item()
            if current and current[2] and current[2][-1].startswith("<ul>") and not current[2][-1].endswith("</ul>"):
                current[2][-1] += "</ul>"
        else:
            flush_item()
            if current is not None and current[2] and current[2][-1].startswith("<ul>") and not current[2][-1].endswith("</ul>"):
                current[2][-1] += "</ul>"
            paragraph.append(line.strip())
    flush_paragraph()
    flush_item()
    if current:
        current[2] = close_lists(current[2])
        sections.append(current)
    intro = close_lists(intro)

    body = "\n".join('<section id="%s" class="panel"><h2>%s</h2>\n%s\n</section>' % (sid, head, "\n".join(blocks)) for sid, head, blocks in sections)
    intro_html = '<div class="intro panel">%s</div>' % "\n".join(intro)
    return PAGE.format(style=STYLE, script=SCRIPT, title=html.escape(title), intro=intro_html, nav=" ".join(nav), sections=body, stamps=stamp_attributes(version, build_id, build_date), source=html.escape(source))


# ---- the data file of the update notice ---------------------------------------------------------------------------------------------------------
# What the "What's new" window shows is public text, so the file is made from the two labels that were written for players and from nothing else: the bullets under **For players:** and **Fixes:**
# of each release. Every other label (**Rules / network:**, **For operators:**, **Details:**, and any label that is not known) is never read, a release that has no bullet under the two labels is not in
# the file (its title with it: a title can name the operator's side), and the file has no title, link, code or commit at all. A shipped line that names the operator's side anyway is refused
# when the file is made, so the build stops and the line is moved under **For operators:** (the template at the top of CHANGELOG.md).
WHATS_NEW_KEPT = ("For players", "Fixes")
WHATS_NEW_RELEASES = 8                      # the newest releases that have lines (the window shows the newest five of them since the visitor's version: web/update_notice.js)
LABEL = re.compile(r"^\*\*([^*:]+):\*\*")
RELEASE_HEADING = re.compile(r"^## v(\d+\.\d+\.\d+) - (\d{4}-\d{2}-\d{2}) - \S")
OPERATOR_SIDE = re.compile(r"`[^`]*\bANTS_[A-Z0-9_]+|\bschema\b|\badmin(?:istration)? page\b|\bsite admins?\b|\benvironment variables?\b|\bdatabase\b", re.I)


class OperatorLine(Exception):
    """A shipped line that names the administration page, a setting, an environment variable or the database."""


def segments(text):
    """'**Bold lead.** rest `code` [label](url)' as [["b", "Bold lead."], ["t", " rest code label"]]: bold kept, a link is its label, code is plain text. Text only: the page makes elements from it."""
    text = re.sub(r"\[([^\]]+)\]\([^)\s]+\)", r"\1", text).replace("`", "")
    out, pos = [], 0
    for m in re.finditer(r"\*\*([^*]+)\*\*", text):
        if m.start() > pos:
            out.append(["t", text[pos:m.start()]])
        out.append(["b", m.group(1)])
        pos = m.end()
    if pos < len(text):
        out.append(["t", text[pos:]])
    return out


BRACKETED_RELEASE = re.compile(r"^## \[(\d+\.\d+\.\d+)\] - (\d{4}-\d{2}-\d{2})$")


def shipped_lines(md):
    """[(version, date, [For players lines], [Fixes lines])] of the released entries, in the file's order: the bullets under the two kept labels, a continuation line joined to its bullet."""
    md = re.sub(r"<!--.*?-->", "", md, flags=re.S)
    found, current, label, item = [], None, None, None

    def flush():
        nonlocal item
        if item is not None and current is not None and label in WHATS_NEW_KEPT:
            current[2 if label == "For players" else 3].append(" ".join(item))
        item = None

    for raw in md.splitlines():
        line = raw.rstrip()
        if line.startswith("## "):
            flush()
            m = RELEASE_HEADING.match(line) or BRACKETED_RELEASE.match(line)
            current = (m.group(1), m.group(2), [], []) if m else None
            if current:
                found.append(current)
            label = None
        elif current is None:
            continue
        elif LABEL.match(line):
            flush()
            label = LABEL.match(line).group(1)
        elif line.startswith("- "):
            flush()
            item = [line[2:].strip()]
        elif line.startswith("  ") and item is not None:
            item.append(line.strip())
        elif not line.strip():
            flush()
        else:
            flush()
            label = None                                    # (a paragraph that no label opened is not read)
    flush()
    return found


def operator_side(number, players, fixes):
    """['v1.2.3: 'schema' in: the line ...'] for each shipped line (under For players or Fixes) of a release that names the operator's side."""
    return ["v%s: %r in: %s" % (number, m.group(0), t[:90]) for t in players + fixes for m in [OPERATOR_SIDE.search(t)] if m]


def whats_new(md, version):
    """The data file as a dict: {"version": "0.17.12", "releases": [{"version", "date", "items": [segments...], "fixes": [segments...]}...]}, newest first. OperatorLine, naming every such line, when a
    shipped line of a release that the file would hold names the operator's side."""
    releases, refused = [], []
    for number, date, players, fixes in sorted(shipped_lines(md), key=lambda r: tuple(int(n) for n in r[0].split(".")), reverse=True):
        if not players and not fixes:
            continue
        refused += operator_side(number, players, fixes)
        releases.append({"version": number, "date": date, "items": [segments(t) for t in players], "fixes": [segments(t) for t in fixes]})
        if len(releases) == WHATS_NEW_RELEASES:
            break
    if refused:
        raise OperatorLine('a line under "For players" or "Fixes" names the operator\'s side: move it under "**For operators:**" (the template at the top of CHANGELOG.md)\n  ' + "\n  ".join(refused))
    return {"version": version.lstrip("v"), "releases": releases}


def main(argv):
    parser = argparse.ArgumentParser(description="Turns a changelog (Markdown) into a standalone page of the site.")
    parser.add_argument("input", help="the Markdown file")
    parser.add_argument("output", help="the HTML file to write")
    parser.add_argument("repo_blob", nargs="?", default=DEFAULT_REPO_BLOB, help="the address that relative links are pointed at")
    parser.add_argument("--version", default="", help="the game's version, shown under the title")
    parser.add_argument("--build-id", default="", help="the build id, shown under the title")
    parser.add_argument("--build-date", default="", help="the build date and time in Pacific time, shown after the build id")
    parser.add_argument("--whats-new", metavar="OUT.json", help="also write the data file of the update notice (needs --version)")
    args = parser.parse_args(argv[1:])
    repo_blob = args.repo_blob
    if not repo_blob.endswith("/"):
        repo_blob += "/"
    with open(args.input, encoding="utf-8") as f:
        md = f.read()
    source = args.input.replace("\\", "/").split("/")[-1]
    out = convert(md, repo_blob, version=args.version, build_id=args.build_id, build_date=args.build_date, source=source)
    data = None
    if args.whats_new:
        if not re.fullmatch(r"v?\d+\.\d+\.\d+", args.version):
            parser.error("--whats-new needs --version vX.Y.Z")
        try:
            data = whats_new(md, args.version)
        except OperatorLine as e:
            print("changelog_to_html: %s" % e, file=sys.stderr)
            return 2
    with open(args.output, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)
    if data is not None:
        with open(args.whats_new, "w", encoding="utf-8", newline="\n") as f:
            f.write(json.dumps(data, separators=(",", ":")) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
