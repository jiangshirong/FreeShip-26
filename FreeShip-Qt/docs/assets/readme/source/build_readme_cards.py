"""Render the README cards from the editable Markdown in the three root READMEs.

Edit each README's text edition, then run this script from any directory.
Requires beautifulsoup4, markdown-it-py, Pillow, Playwright and Chromium.
Use --browser to point at an installed Chromium/Edge instead of Playwright's.
For consistent glyphs use Segoe UI, Microsoft YaHei UI, Georgia and Consolas.
"""
import argparse
import html
import io
import re
from pathlib import Path
from urllib.parse import urlsplit

from bs4 import BeautifulSoup
from markdown_it import MarkdownIt
from PIL import Image
from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
ASSETS = HERE.parent.relative_to(ROOT).as_posix()
BEGIN = '<!-- readme-text:begin -->'
END = '<!-- readme-text:end -->'
SECTIONS = ('appearance', 'new', 'fixes', 'install', 'credits')
LANGUAGES = {
    'en': ('README.md', 'Read the text edition', 'Open the full-size screenshot'),
    'zh-CN': ('README.zh-CN.md', '展开文字版', '查看原尺寸截图'),
    'ru': ('README.ru.md', 'Читать текстовую версию', 'Открыть снимок в полном размере'),
}
MD = MarkdownIt('commonmark', {'html': True})


def blocks(markdown):
    dom = BeautifulSoup(MD.render(markdown), 'html.parser')
    return [node for node in dom.find_all(recursive=False) if node.get_text(strip=True) or node.img]


def groups(nodes, tag):
    result = [[]]
    for node in nodes:
        if node.name == tag:
            result.append([])
        result[-1].append(node)
    return result


def text(node):
    return ' '.join(node.get_text().split())


def fragment(node):
    return ''.join(str(child) for child in node.contents if getattr(child, 'name', None) != 'img')


def centered(content):
    return f'<p align="center">{content}</p>'


def icon(src):
    return f'<img src="{html.escape(src, quote=True)}" alt="">'


def header(node, klass=''):
    tag = node.name
    mark = icon(node.img['src']) if node.img else ''
    return f'<div class="header {klass}">{mark}<{tag}>{fragment(node)}</{tag}></div>'


def paragraph_links(nodes):
    return [a for node in nodes for a in node.select('a[href]')]


def body(nodes, klass='body'):
    return f'<div class="{klass}">' + ''.join(str(n) for n in nodes) + '</div>' if nodes else ''


def link_row(links, screenshot_label):
    parts = []
    shots = sum(a.img is not None for a in links)
    ordinal = 0
    for a in links:
        if a.img:
            ordinal += 1
            label = screenshot_label + (f' {ordinal}' if shots > 1 else '')
            parts.append(f'<a href="{html.escape(a["href"], quote=True)}" title="{html.escape(a.img["alt"], quote=True)}">{label}</a>')
        else:
            parts.append(str(a))
    return ' · '.join(parts)


def figures(nodes):
    result = []
    while nodes:
        shot, caption, *nodes = nodes
        assert shot.name == caption.name == 'p' and shot.img and caption.em
        result.append(f'<figure>{shot.img}<figcaption>{fragment(caption).removeprefix("<em>").removesuffix("</em>")}</figcaption></figure>')
    return ''.join(result)


class Edition:
    def __init__(self, lang, page):
        filename, self.text_label, self.screenshot_label = LANGUAGES[lang]
        self.path = ROOT / filename
        original = self.path.read_text(encoding='utf-8')
        source = original.split(BEGIN, 1)[1].split(END, 1)[0] if BEGIN in original else original
        self.source = re.sub(r'^<a name="fs26-[a-z]+"></a>\s*', '', source, flags=re.M).strip()
        self.page = page
        self.lang = lang
        self.cards = ROOT / ASSETS / 'visual' / lang
        self.cards.mkdir(parents=True, exist_ok=True)
        self.outputs = set()
        self.lines = ['<a name="fs26-top"></a>']
        self.styles = (HERE / 'readme_cards.css').read_text(encoding='utf-8')

    def card(self, key, alt, content, klass=''):
        rendered = (f'<!doctype html><html lang="{self.lang}"><meta charset="utf-8">'
                    f'<base href="{ROOT.as_uri()}/"><style>{self.styles}</style>'
                    f'<div class="card {klass}">{content}</div></html>')
        # All image inputs must be local and all on-card links are inert text.
        markup = BeautifulSoup(rendered, 'html.parser')
        for anchor in markup.find_all('a'):
            anchor.unwrap()
        for image in markup.find_all('img'):
            src = image['src']
            assert not urlsplit(src).scheme and (ROOT / src).is_file(), src
        self.page.set_content(str(markup), wait_until='load')
        self.page.evaluate('''async () => { await document.fonts.ready;
            await Promise.all([...document.images].map(image => image.decode())); }''')
        card = self.page.locator('.card')
        width, overflow = card.evaluate('(card) => [card.clientWidth, card.scrollWidth]')
        assert overflow <= width, (self.lang, key, width, overflow)
        raw = card.screenshot(animations='disabled', omit_background=True)
        out = self.cards / f'{key}.webp'
        self.outputs.add(out)
        with Image.open(io.BytesIO(raw)) as im:
            assert im.width == 1080 and 0 < im.height < 2700, (key, im.size)
            im.save(out, lossless=True, method=4)
        self.lines.append(centered(f'<img src="{out.relative_to(ROOT).as_posix()}" width="540" alt="{html.escape(alt, quote=True)}">'))

    def links(self, nodes):
        row = link_row(paragraph_links(nodes), self.screenshot_label)
        if row:
            self.lines.append(centered(row))

    def heading(self, section, title, lead=()):
        self.lines.append(f'<a name="fs26-{section}"></a>')
        self.card(section, text(title), header(title) + body(lead), 'card-head')

    def appearance(self, title, *nodes):
        self.heading('appearance', title)
        assert len(nodes) % 2 == 0
        for index in range(0, len(nodes), 2):
            pair = nodes[index:index + 2]
            self.card(f'interface-{index // 2 + 1}', text(pair[1]), figures(pair))
            self.links(pair[:1])

    def features(self, title, *nodes):
        self.heading('new', title)
        empty, *items = groups(nodes, 'h3')
        assert not empty
        for index, (name, description, *shots) in enumerate(items, 1):
            self.card(f'feature-{index:02}', text(name), header(name) + body([description]) + figures(shots))
            self.links(shots)

    def fixes(self, title, *nodes):
        lead, *categories = groups(nodes, 'h3')
        self.heading('fixes', title, [n for n in lead if not links_only(n)])
        self.links(lead)
        marks = ('action', 'impact')
        seen = set()
        for category_index, (category, *entries) in enumerate(categories, 1):
            empty, *entries = groups(entries, 'h4')
            assert not empty
            for start in range(0, len(entries), 2):
                pieces, titles, evidence = ([header(category, 'fix-group')] if start == 0 else []), [], []
                for name, changes, refs in entries[start:start + 2]:
                    titles.append(text(name))
                    evidence.append(refs)
                    number = re.search(r'\d{2}', text(refs.a))[0]
                    assert number not in seen, number
                    seen.add(number)
                    pieces.append(f'<div class="fix"><h4><span class="number">{number}</span><span>{fragment(name)}</span></h4>')
                    descriptions = changes.find_all('li', recursive=False)
                    assert len(descriptions) == len(marks)
                    for cls, item in zip(marks, descriptions):
                        label, sep, desc = fragment(item).partition(' — ')
                        assert sep and item.img, item
                        pieces.append(f'<p class="fix-line {cls}">{icon(item.img["src"])}<span>{label}{desc}</span></p>')
                    pieces.append('</div>')
                self.card(f'fix-{category_index}-{start // 2 + 1}', '; '.join(titles), ''.join(pieces))
                self.links(evidence)
        assert seen == {f'{i:02}' for i in range(1, 24)}, seen

    def install(self, title, *nodes):
        self.heading('install', title)
        empty, *items = groups(nodes, 'h3')
        assert not empty
        for name, *instructions in items:
            chunks = []
            for n in instructions:
                if links_only(n):
                    continue
                if n.name == 'blockquote':
                    p = BeautifulSoup(str(n.p), 'html.parser').p
                    p.a.extract()  # The Apple support link is represented by the real link beneath the card.
                    chunks.append(f'<blockquote>{icon(p.img["src"])}<span>{fragment(p)}</span></blockquote>')
                else:
                    chunks.append(str(n))
            self.card(text(name).lower(), text(name), header(name) + f'<div class="body">{"".join(chunks)}</div>')
            # Keep original link text, including links inside the source blockquote.
            self.links(instructions)

    def credits(self, title, upstream, credit, shot, caption, footer, links):
        self.lines.append('<a name="fs26-credits"></a>')
        self.card('credits', text(title), header(title, 'section') + header(upstream) + body([credit])
                  + figures([shot, caption]) + body([footer], 'footer'), 'credits')
        self.links([shot, links])

    def render(self):
        front, *content = groups(blocks(self.source), 'h2')
        assert len(content) == len(SECTIONS) and len(front) == 6
        title, lang_links, subtitle, description, cta, nav = front
        self.lines.append(centered(fragment(lang_links)))
        self.card('cover', text(title) + ' — ' + text(subtitle), header(title)
                  + f'<div class="subtitle">{fragment(subtitle)}</div>' + body([description]), 'hero')
        self.lines.extend(centered(fragment(node)) for node in (cta, nav))
        text_position = len(self.lines)
        for method, section in zip((self.appearance, self.features, self.fixes, self.install, self.credits), content):
            method(*section)
        # Every link in the source must have a clickable equivalent in the visual edition.
        before = {a['href'] for a in paragraph_links(blocks(self.source))}
        after = {a['href'] for a in paragraph_links(blocks('\n\n'.join(self.lines)))}
        assert before == after, (self.lang, before - after, after - before)
        # Keep the text edition editable and accessible directly below the contents links.
        self.lines.insert(text_position, f'<details>\n<summary>{self.text_label}</summary>\n\n'
                          + BEGIN + '\n\n' + self.source + '\n\n' + END + '\n\n</details>')
        self.path.write_text('\n\n'.join(self.lines) + '\n', encoding='utf-8', newline='\r\n')
        # Remove only obsolete generated files in this edition's own directory.
        for old in self.cards.glob('*.webp'):
            if old not in self.outputs:
                old.unlink()
        print(f'{self.lang}: {len(self.outputs)} cards, {sum(p.stat().st_size for p in self.outputs):,} bytes')


def links_only(node):
    copy = BeautifulSoup(str(node), 'html.parser')
    if not copy.a:
        return False
    for a in copy.find_all('a'):
        a.decompose()
    return not copy.get_text().strip(' ·\n\t\xa0')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--browser')
    args = parser.parse_args()
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(executable_path=args.browser)
        context = browser.new_context(device_scale_factor=2, viewport={'width': 560, 'height': 1390}, offline=True)
        page = context.new_page()
        page.goto((HERE / 'readme_cards.css').as_uri())  # Permit local file inputs.
        for lang in LANGUAGES:
            Edition(lang, page).render()
        browser.close()


if __name__ == '__main__':
    main()
