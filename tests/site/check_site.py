"""Confere a página já montada: destinos que existem, nada carregado de fora e o básico de acessibilidade.

Uso: check_site.py <pasta montada>. Os endereços externos não são visitados.
"""
import re
import sys
from collections import Counter
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit

ROOT = Path(sys.argv[1]).resolve()


class Page(HTMLParser):
    """O que uma página aponta, carrega e oferece como destino."""

    def __init__(self, path):
        super().__init__()
        self.ids, self.links, self.resources = Counter(), [], []
        self.titles, self.address, self.unlabelled = 0, None, []
        self.feed(path.read_text(encoding="utf-8"))

    def handle_starttag(self, tag, attributes):
        found = dict(attributes)
        if "id" in found:
            self.ids[found["id"]] += 1
        if tag == "h1":
            self.titles += 1
        elif tag == "a" and "href" in found:
            self.links.append(found["href"])
        elif tag == "link" and found.get("rel") == "canonical":
            self.address = found["href"]
        elif tag == "link":
            self.resources.append(found["href"])
        elif tag == "meta" and found.get("property") == "og:image":
            self.resources.append(found["content"])
        elif tag == "img" and not found.get("alt"):
            self.unlabelled.append(found.get("src"))
        if tag in ("img", "script", "source") and found.get("src"):
            self.resources.append(found["src"])
        self.resources += [part.split()[0] for part in (found.get("srcset") or "").split(",") if part.strip()]


pages = {path: Page(path) for path in sorted(ROOT.rglob("*.html"))}
# O endereço da página inicial diz onde o site mora: /multidisplay/ no GitHub, / em um domínio próprio.
HOME = pages[ROOT / "index.html"].address
problems = []


def local_file(address):
    """Arquivo servido em um endereço deste site, ou None se ele é de fora."""
    if not address.startswith(HOME):
        return None
    path = ROOT / unquote(urlsplit(address).path[len(urlsplit(HOME).path):])
    return path / "index.html" if path.is_dir() else path


for path, page in pages.items():
    name = path.relative_to(ROOT)
    base = page.address or HOME
    for link in page.links:
        address = urljoin(base, link)
        file = local_file(address)
        anchor = unquote(urlsplit(address).fragment)
        if file is None:
            if urlsplit(address).scheme != "https":
                problems.append(f"{name}: link sem https: {link}")
        elif not file.is_file():
            problems.append(f"{name}: destino que não existe: {link}")
        elif anchor and anchor not in pages[file].ids:
            problems.append(f"{name}: a página existe, mas não o trecho: {link}")
    for resource in page.resources:
        file = local_file(urljoin(base, resource))
        if file is None or not file.is_file():
            problems.append(f"{name}: recurso de fora ou que não existe: {resource}")
    problems += [f"{name}: id repetido: {id}" for id, times in page.ids.items() if times > 1]
    problems += [f"{name}: imagem sem descrição: {image}" for image in page.unlabelled]
    if page.titles != 1:
        problems.append(f"{name}: {page.titles} títulos principais")

for sheet in ROOT.rglob("*.css"):
    for target in re.findall(r"""url\(["']?([^"')]+)""", sheet.read_text(encoding="utf-8")):
        address = urljoin(HOME + sheet.relative_to(ROOT).as_posix(), target)
        if not target.startswith("data:") and not (local_file(address) or ROOT / "?").is_file():
            problems.append(f"{sheet.relative_to(ROOT)}: recurso de fora ou que não existe: {target}")

print("\n".join(problems) or f"{len(pages)} páginas conferidas: nenhum link quebrado e nada carregado de fora")
sys.exit(1 if problems else 0)
