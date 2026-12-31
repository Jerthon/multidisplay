// A mesa da abertura: um monitor e um tablet que se encaixam com as mesmas regras do programa
// (core/src/arrangement.cpp), e uma janela que passa de um para o outro. As medidas são pontos da
// área de trabalho, com a origem no canto do monitor; o desenho está em assets/css/site.css.
const SCENE = { width: 560, height: 330 };
const MONITOR = { x: 0, y: 0, width: 320, height: 190 };
const TABLET = { width: 208, height: 134 };
// Trecho mínimo de borda em comum: só pela quina, o ponteiro não passaria de uma tela para a outra.
const CONTACT = 0.125;
const MAGNET = 9;
// No teclado, manter a linha pesa mais do que a distância.
const DEVIATION = 100;
// Até aqui, a mão só tremeu: foi um toque, e não um arrasto.
const TREMOR = 5;

const SIDES = {
  right: 'à direita do computador',
  left: 'à esquerda do computador',
  above: 'acima do computador',
  below: 'abaixo do computador',
};
const AROUND = ['right', 'below', 'left', 'above'];
const ARROWS = { ArrowRight: 'right', ArrowLeft: 'left', ArrowUp: 'above', ArrowDown: 'below' };

const desk = document.querySelector('.desk');
const scene = desk.querySelector('.scene');
const tablet = scene.querySelector('.tablet');
const grip = scene.querySelector('.grip');
const marks = scene.querySelectorAll('.mark');
const caption = desk.querySelector('figcaption');

let place = { side: 'right', start: 0 };
let chat = { on: 'tablet', x: 42, y: 21 }; // o lugar dela dentro da tela em que está

const clamp = (value, low, high) => Math.min(Math.max(value, low), high);
const sideways = side => side === 'right' || side === 'left';

// ---- O encaixe ----

function areaAt({ side, start }) {
  const corner = {
    right: { x: MONITOR.width, y: start },
    left: { x: -TABLET.width, y: start },
    above: { x: start, y: -TABLET.height },
    below: { x: start, y: MONITOR.height },
  }[side];
  return { ...corner, ...TABLET };
}

// O comprimento das duas bordas que se encostam.
function edges(side) {
  return sideways(side)
    ? { edge: MONITOR.height, own: TABLET.height, scene: SCENE.height }
    : { edge: MONITOR.width, own: TABLET.width, scene: SCENE.width };
}
function alignments(side) {
  const { edge, own } = edges(side);
  return [0, (edge - own) / 2, edge - own];
}

// O conjunto fica sempre no meio da cena, qualquer que seja o lado do tablet.
function origin(area) {
  const middle = (low, high, size) => (size - Math.min(0, low) - high) / 2;
  return {
    x: middle(area.x, Math.max(MONITOR.width, area.x + area.width), SCENE.width),
    y: middle(area.y, Math.max(MONITOR.height, area.y + area.height), SCENE.height),
  };
}

// Onde o tablet precisa começar, ao longo da borda, para ser desenhado neste ponto da cena. Quando
// ele passa da ponta do monitor, o conjunto se recentra e ele só anda a metade do caminho.
function startFor(drawn, side) {
  const { edge, own, scene: size } = edges(side);
  const rest = drawn - (size - edge) / 2;
  const spare = edge - own;
  if (rest < 0) return 2 * rest;
  return rest > spare ? spare + 2 * (rest - spare) : rest;
}

// O lugar permitido mais perto de onde a mão está, preso ao alinhamento que estiver por perto.
function nearest(hand) {
  let best;
  for (const side of Object.keys(SIDES)) {
    const { edge, own } = edges(side);
    const free = startFor(sideways(side) ? hand.y : hand.x, side);
    const kept = clamp(free, CONTACT * own - own, edge - CONTACT * own);
    const start = alignments(side).find(line => Math.abs(kept - line) <= MAGNET) ?? kept;
    const area = areaAt({ side, start });
    const at = origin(area);
    const distance = Math.hypot(at.x + area.x - hand.x, at.y + area.y - hand.y);
    if (!best || distance < best.distance) best = { side, start, distance };
  }
  return best;
}

function next(direction) {
  const from = areaAt(place);
  let best;
  for (const side of Object.keys(SIDES)) {
    for (const start of alignments(side)) {
      const area = areaAt({ side, start });
      const across = area.x - from.x;
      const down = area.y - from.y;
      const ahead = { right: across, left: -across, below: down, above: -down }[direction];
      const cost = ahead + DEVIATION * Math.abs(sideways(direction) ? down : across);
      if (ahead > 1 && (!best || cost < best.cost)) best = { side, start, cost };
    }
  }
  return best ?? place;
}

// Só quando muda: o leitor de tela lê a legenda a cada troca.
function say(text) {
  if (caption.textContent !== text) caption.textContent = text;
}

function whereabouts() {
  const names = sideways(place.side)
    ? ['alinhada em cima', 'centralizada', 'alinhada embaixo']
    : ['alinhada à esquerda', 'centralizada', 'alinhada à direita'];
  const name = names[alignments(place.side).indexOf(place.start)];
  return `Tela do tablet ${SIDES[place.side]}${name ? `, ${name}` : ''}.`;
}

// ---- O desenho ----

function set(element, values) {
  for (const [name, value] of Object.entries(values)) element.style.setProperty(`--${name}`, value);
}
const home = on => (on === 'tablet' ? areaAt(place) : MONITOR);

function draw() {
  const area = areaAt(place);
  const at = origin(area);
  const screen = home(chat.on);
  // O trecho em comum, por onde o ponteiro atravessa.
  const left = Math.max(0, area.x), right = Math.min(MONITOR.width, area.x + area.width);
  const top = Math.max(0, area.y), bottom = Math.min(MONITOR.height, area.y + area.height);
  const contact = sideways(place.side)
    ? { cx: left - 3, cy: top + 14, cw: 6, ch: bottom - top - 28 }
    : { cx: left + 14, cy: top - 3, cw: right - left - 28, ch: 6 };
  set(scene, { ox: at.x, oy: at.y, tx: area.x, ty: area.y, wx: screen.x + chat.x, wy: screen.y + chat.y, ...contact });
}

// As marcas nas duas pontas do conjunto, na linha em que o ímã alinhou as telas.
function drawMarks(visible) {
  const { side, start } = place;
  const which = alignments(side).indexOf(start);
  const { edge } = edges(side);
  const area = areaAt(place);
  const at = origin(area);
  const line = (edge * which) / 2;
  const ends = sideways(side)
    ? [Math.min(0, area.x) - 13, Math.max(MONITOR.width, area.x + area.width) + 5]
    : [Math.min(0, area.y) - 13, Math.max(MONITOR.height, area.y + area.height) + 5];
  marks.forEach((mark, i) => {
    const [x, y] = sideways(side) ? [ends[i], line] : [line, ends[i]];
    mark.style.opacity = visible && which >= 0 ? 1 : 0;
    mark.style.width = sideways(side) ? 'calc(8 * var(--u))' : '2px';
    mark.style.height = sideways(side) ? '2px' : 'calc(8 * var(--u))';
    mark.style.translate = `calc(${at.x + x} * var(--u)) calc(${at.y + y} * var(--u))`;
  });
}

// ---- Arrastar ----

function point(event) {
  const box = scene.getBoundingClientRect();
  const scale = SCENE.width / box.width;
  return { x: (event.clientX - box.left) * scale, y: (event.clientY - box.top) * scale };
}

function draggable(element, { grab, move, drop, cancel, press }) {
  let held = null;
  let from = null;
  let dragged = false;
  element.addEventListener('pointerdown', event => {
    if (event.button !== 0 || !event.isPrimary) return;
    stopIntro();
    element.setPointerCapture(event.pointerId);
    from = point(event);
    dragged = false;
    held = grab(from);
    element.classList.add('holding');
  });
  element.addEventListener('pointermove', event => {
    if (!held) return;
    const at = point(event);
    dragged ||= Math.hypot(at.x - from.x, at.y - from.y) > TREMOR;
    if (dragged) move(at, held);
  });
  const finish = done => () => {
    if (!held) return;
    const was = held;
    held = null;
    element.classList.remove('holding');
    done(was);
    // O navegador ainda transforma o fim do arrasto em clique; o próximo já é outro gesto.
    setTimeout(() => (dragged = false));
  };
  element.addEventListener('pointerup', finish(drop));
  // O navegador tomou o gesto para rolar a página.
  element.addEventListener('pointercancel', finish(cancel));
  // Sem arrastar também funciona: com um toque, com Enter e pelo leitor de tela, que aciona com um clique.
  const activate = () => {
    stopIntro();
    press();
  };
  element.addEventListener('click', () => {
    if (!dragged) activate();
  });
  element.addEventListener('keydown', event => {
    if (event.key !== 'Enter' && event.key !== ' ') return;
    event.preventDefault();
    activate();
  });
}

draggable(tablet, {
  grab(at) {
    const area = areaAt(place);
    const corner = origin(area);
    return { x: at.x - corner.x - area.x, y: at.y - corner.y - area.y, before: place };
  },
  move(at, held) {
    place = nearest({ x: at.x - held.x, y: at.y - held.y });
    draw();
    drawMarks(true);
    say(whereabouts());
  },
  drop: () => drawMarks(false),
  cancel(held) {
    place = held.before;
    drawMarks(false);
    draw();
  },
  press() {
    const side = AROUND[(AROUND.indexOf(place.side) + 1) % AROUND.length];
    place = { side, start: alignments(side)[1] };
    draw();
    say(whereabouts());
  },
});

// O ponteiro não sai das telas: entre uma e outra, só passa pelo trecho em que elas se encostam.
function onScreen(at) {
  const reach = on => {
    const screen = home(on);
    const x = clamp(at.x, screen.x, screen.x + screen.width);
    const y = clamp(at.y, screen.y, screen.y + screen.height);
    return { on, x, y, distance: Math.hypot(at.x - x, at.y - y) };
  };
  return ['monitor', 'tablet'].map(reach).sort((a, b) => a.distance - b.distance)[0];
}
const pointer = at => {
  const corner = origin(areaAt(place));
  return onScreen({ x: at.x - corner.x, y: at.y - corner.y });
};
function announceChat() {
  say(chat.on === 'tablet' ? 'A conversa está na tela do tablet.' : 'A conversa está no monitor do computador.');
}

draggable(grip, {
  grab(at) {
    const { on, x, y } = pointer(at);
    const screen = home(chat.on);
    desk.classList.add('moving-window');
    return { on, x: x - screen.x - chat.x, y: y - screen.y - chat.y, before: chat };
  },
  move(at, held) {
    const { on, x, y } = pointer(at);
    const screen = home(on);
    chat = { on, x: x - held.x - screen.x, y: y - held.y - screen.y };
    draw();
  },
  drop() {
    desk.classList.remove('moving-window');
    announceChat();
  },
  cancel(held) {
    desk.classList.remove('moving-window');
    chat = held.before;
    draw();
  },
  press: toOtherScreen,
});

// ---- Setas ----

tablet.addEventListener('keydown', event => {
  const direction = ARROWS[event.key];
  if (!direction || event.altKey || event.ctrlKey || event.metaKey) return;
  event.preventDefault();
  stopIntro();
  place = next(direction);
  draw();
  say(whereabouts());
});
grip.addEventListener('keydown', event => {
  if (!ARROWS[event.key] || event.altKey || event.ctrlKey || event.metaKey) return;
  event.preventDefault();
  stopIntro();
  toOtherScreen();
});
function toOtherScreen() {
  send(chat.on === 'tablet' ? 'monitor' : 'tablet');
  announceChat();
}

// Leva a conversa ao meio livre da outra tela.
function send(on) {
  chat = on === 'tablet' ? { on, x: 42, y: 21 } : { on, x: 182, y: 40 };
  desk.classList.add('crossing');
  draw();
  setTimeout(() => desk.classList.remove('crossing'), 1100);
}

// ---- Abertura ----

function describe(element, label, help) {
  element.tabIndex = 0;
  element.setAttribute('role', 'button');
  element.setAttribute('aria-roledescription', 'peça que se arrasta');
  element.setAttribute('aria-label', label);
  element.setAttribute('aria-description', help);
}
describe(tablet, 'Tela do tablet', 'Acione para levá-la ao próximo lado do computador, ou escolha o lado com as setas.');
describe(grip, 'Janela da conversa', 'Acione para levá-la à outra tela.');
caption.setAttribute('aria-live', 'polite');
caption.textContent = 'Arraste o tablet para onde ele fica na sua mesa, ou leve a conversa de uma tela à outra.';
desk.classList.add('live');

// Uma vez só: a conversa sai do monitor e vai para o tablet.
let intro;
function stopIntro() {
  clearTimeout(intro);
}
if (!matchMedia('(prefers-reduced-motion: reduce)').matches) {
  chat = { on: 'monitor', x: 182, y: 40 };
  draw();
  intro = setTimeout(() => send('tablet'), 1200);
}
