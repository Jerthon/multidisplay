// Desenha os diagramas dos documentos com o Mermaid. Ele pesa mais do que o resto da página, e por isso
// só vem quando o primeiro diagrama está para aparecer.
const diagrams = [...document.querySelectorAll('.diagram')];
const sources = diagrams.map(diagram => diagram.textContent);
const dark = matchMedia('(prefers-color-scheme: dark)');

function loadLibrary() {
  return new Promise((resolve, reject) => {
    const script = document.createElement('script');
    script.src = diagrams[0].dataset.library;
    script.onload = resolve;
    script.onerror = reject;
    document.head.append(script);
  });
}

async function drawAll() {
  const style = getComputedStyle(document.documentElement);
  const color = name => style.getPropertyValue(`--${name}`).trim();
  mermaid.initialize({
    startOnLoad: false,
    securityLevel: 'strict',
    theme: 'base',
    look: 'classic',
    fontFamily: getComputedStyle(document.body).fontFamily,
    themeVariables: {
      darkMode: dark.matches,
      background: color('bg'),
      primaryColor: color('surface'),
      primaryTextColor: color('text'),
      primaryBorderColor: color('muted'),
      secondaryColor: color('surface'),
      tertiaryColor: color('bg'),
      lineColor: color('muted'),
      textColor: color('text'),
      noteBkgColor: color('surface'),
      noteTextColor: color('text'),
      noteBorderColor: color('line'),
    },
  });
  for (const [i, diagram] of diagrams.entries()) {
    const { svg } = await mermaid.render(`diagrama-${i}`, sources[i]);
    diagram.innerHTML = svg;
  }
}

const watcher = new IntersectionObserver(async entries => {
  if (!entries.some(entry => entry.isIntersecting)) return;
  watcher.disconnect();
  await loadLibrary();
  await drawAll();
  dark.addEventListener('change', drawAll);
}, { rootMargin: '600px' });
diagrams.forEach(diagram => watcher.observe(diagram));
