// Checks the WebAssembly engine that the web page runs.
//
//   node web/test/smoke.mjs <folder holding engine.mjs> <advisor binary> [rounds]
//
// It checks the first load of six pinned seeds, plays the given number of
// seeded rounds (50 by default) in each mode with the solver in seat 1,
// replays each round to check that a seed always gives the same round and
// that advance() plays the move rank() puts first, plays rounds with and
// without rankings to check that rank() leaves the round alone, checks every
// value against the shapes the page reads (here, and again with the page's
// own checks in web/js/contract.js), checks the errors and refusals, checks
// what the page itself makes of positions, command lines, key presses and
// late answers, and compares advise() at reloads 0 with the native advisor's
// --json answer to 1e-9.

import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
import { resolve } from 'node:path';

import { createAdvise } from '../js/advise.js';
import * as page from '../js/contract.js';
import { readWritten } from '../js/knowledge.js';
import {
  clonePosition,
  formatCommand,
  formatNotation,
  parseNotation,
  readPaste,
  validatePosition,
} from '../js/notation.js';
import { createPlay } from '../js/play.js';
import { app } from '../js/state.js';
import { createWatch } from '../js/watch.js';
import { element, enterBrowser, field, panel, roundForm } from './browser.mjs';

const [folder, advisor, roundsArg] = process.argv.slice(2);
if (!folder || !advisor) {
  console.error('usage: node web/test/smoke.mjs <folder holding engine.mjs> <advisor> [rounds]');
  process.exit(2);
}
const ROUNDS = roundsArg === undefined ? 50 : Number(roundsArg);
const { default: createEngine } = await import(pathToFileURL(resolve(folder, 'engine.mjs')).href);

let failures = 0;
let checks = 0;
// How often each kind of move and event was met, so that a quiet run cannot
// pass by never meeting a steal or a skipped turn.
const seen = {};
const meet = (what) => {
  seen[what] = (seen[what] ?? 0) + 1;
};
function expect(condition, message) {
  checks += 1;
  if (!condition) {
    failures += 1;
    if (failures <= 40) console.error(`FAIL ${message}`);
  }
}

// ---------------------------------------------------------------------------
// The engine, as the worker calls it.
// ---------------------------------------------------------------------------

function wrap(module) {
  const answer = (text) => {
    const value = JSON.parse(text);
    const keys = Object.keys(value);
    expect(
      keys.length === 1 && (keys[0] === 'ok' || keys[0] === 'error'),
      `an answer is {ok} or {error}: ${text.slice(0, 120)}`,
    );
    return value;
  };
  return {
    newRound: (mode, seed, charges, seat) => answer(module.newRound(mode, seed, charges, seat)),
    act: (id, slot = -1) => answer(module.act(id, slot)),
    advance: () => answer(module.advance()),
    rank: () => answer(module.rank()),
    advise: (text, opponent, reloads) => answer(module.advise(text, opponent, reloads)),
  };
}

// ---------------------------------------------------------------------------
// Shapes.
// ---------------------------------------------------------------------------

const SEATS = ['p1', 'p2'];
const MODES = ['don', 'story1', 'story2', 'story3'];
const TOKENS = ['mg', 'beer', 'cig', 'cuff', 'saw', 'phone', 'adr', 'inv', 'med'];
const isInt = (n) => Number.isInteger(n);
const isObj = (o) => o !== null && typeof o === 'object' && !Array.isArray(o);

/** The page's own checks (web/js/contract.js) on one value. */
function pageReads(where, problems) {
  expect(problems.length === 0, `the page reads the ${where}: ${problems.slice(0, 3).join(' ')}`);
}

function keysWithin(object, allowed, where) {
  for (const key of Object.keys(object)) {
    expect(allowed.includes(key), `${where} has an unexpected field ${key}`);
  }
}

function voice(text, where) {
  if (typeof text !== 'string') return;
  expect(!/[\u2013\u2014]/.test(text), `${where} uses a dash: ${text}`);
  expect(
    !/n[’']t\b|\b(I|you|we|they|it|that|there|he|she)[’'](re|ve|ll|d|m|s)\b/i.test(text),
    `${where} runs two words together: ${text}`,
  );
}

function sameItems(a, b) {
  return [...a].sort().join() === [...b].sort().join();
}

function checkMove(move, view, where) {
  keysWithin(move, ['id', 'kind', 'label', 'item', 'target', 'slot', 'from'], where);
  expect(typeof move.id === 'string' && /^\d+$/.test(move.id), `${where}.id is ${move.id}`);
  expect(typeof move.label === 'string' && move.label.length > 0, `${where}.label is empty`);
  voice(move.label, `${where}.label`);
  const [mine, theirs] = view.seats;
  if (move.kind === 'shoot') {
    meet(move.target === 'p1' ? 'shoot yourself' : 'shoot the other seat');
    expect(SEATS.includes(move.target), `${where} shoots no seat`);
    expect(move.item === undefined && move.slot === undefined, `${where} is a shot with an item`);
    return;
  }
  expect(move.kind === 'item', `${where}.kind is ${move.kind}`);
  expect(TOKENS.includes(move.item), `${where}.item is ${move.item}`);
  expect(isInt(move.slot) && move.slot >= 0 && move.slot < 8, `${where}.slot is ${move.slot}`);
  if (move.from !== undefined) {
    meet('steal');
    expect(move.from === 'p2' && move.target === 'p2', `${where} steals from ${move.from}`);
    expect(theirs.items[move.slot] === move.item, `${where} steals from an empty slot`);
    expect(
      /^Use Adrenaline to take /.test(move.label),
      `${where} is a steal labelled ${move.label}`,
    );
    expect(move.item !== 'adr', `${where} steals an Adrenaline`);
  } else if (move.item === 'adr') {
    meet('Adrenaline alone');
    expect(move.label === 'Use Adrenaline and take nothing', `${where} is labelled ${move.label}`);
    expect(move.target === undefined, `${where} aims an Adrenaline used alone`);
    expect(mine.items[move.slot] === 'adr', `${where} names a slot without an Adrenaline`);
  } else {
    meet(`use ${move.item}`);
    expect(mine.items[move.slot] === move.item, `${where} names a slot without its item`);
    expect((move.item === 'cuff') === (move.target !== undefined), `${where} has a stray target`);
  }
}

/** The shells a notation says `seat` has seen, as 0L or 2B. */
function knownFacts(notation, seat) {
  return new RegExp(` known=${seat}:(\\S+)`).exec(notation)?.[1].split(',') ?? [];
}

function checkView(view) {
  if (!isObj(view)) {
    expect(false, 'the view is not an object');
    return;
  }
  pageReads('view', page.checkView(view));
  keysWithin(
    view,
    [
      'mode',
      'stageLabel',
      'seed',
      'seats',
      'tube',
      'toMove',
      'over',
      'winner',
      'loadNumber',
      'legal',
      'notation',
    ],
    'view',
  );
  expect(MODES.includes(view.mode), `view.mode is ${view.mode}`);
  expect(
    typeof view.stageLabel === 'string' && view.stageLabel.length > 0,
    'view.stageLabel is empty',
  );
  expect(isInt(view.seed) && view.seed >= 0, 'view.seed is not a whole number');
  expect(
    typeof view.notation === 'string' && /^p1=/.test(view.notation),
    `view.notation is ${view.notation}`,
  );
  expect(Array.isArray(view.seats) && view.seats.length === 2, 'view.seats is not two seats');
  view.seats.forEach((seat, i) => {
    const where = `view.seats[${i}]`;
    keysWithin(
      seat,
      ['id', 'name', 'charges', 'max', 'faded', 'items', 'hand', 'restraint'],
      where,
    );
    expect(seat.id === SEATS[i], `${where}.id is ${seat.id}`);
    expect(typeof seat.name === 'string' && seat.name.length > 0, `${where}.name is empty`);
    expect(isInt(seat.max) && seat.max >= 1, `${where}.max is ${seat.max}`);
    expect(
      isInt(seat.charges) && seat.charges >= 0 && seat.charges <= seat.max,
      `${where}.charges`,
    );
    expect(isInt(seat.faded) && seat.faded >= 0 && seat.faded < seat.max, `${where}.faded`);
    expect(
      Array.isArray(seat.items) && seat.items.length === 8,
      `${where}.items is not eight slots`,
    );
    expect(
      seat.items.every((t) => t === null || TOKENS.includes(t)),
      `${where}.items has a bad token`,
    );
    expect(Array.isArray(seat.hand) && seat.hand.every((t) => TOKENS.includes(t)), `${where}.hand`);
    expect(
      sameItems(
        seat.hand,
        seat.items.filter((t) => t !== null),
      ),
      `${where}.hand and items disagree`,
    );
    expect([null, 'cuffed', 'lost a turn'].includes(seat.restraint), `${where}.restraint`);
  });
  const tube = view.tube;
  keysWithin(tube, ['live', 'blank', 'total', 'sawed', 'shells'], 'view.tube');
  expect(isInt(tube.live) && isInt(tube.blank) && tube.live >= 0 && tube.blank >= 0, 'tube counts');
  expect(tube.live + tube.blank === tube.total && tube.total <= 8, 'tube total');
  expect(typeof tube.sawed === 'boolean', 'tube.sawed');
  expect(Array.isArray(tube.shells) && tube.shells.length === tube.total, 'tube.shells');
  tube.shells.forEach((shell, i) => {
    keysWithin(shell, ['offset', 'known', 'knownBy'], `view.tube.shells[${i}]`);
    expect(shell.offset === i, `shell ${i} offset`);
    expect([null, 'live', 'blank'].includes(shell.known), `shell ${i} known`);
    expect(
      Array.isArray(shell.knownBy) && shell.knownBy.every((s) => SEATS.includes(s)),
      `shell ${i} knownBy`,
    );
    expect((shell.known === null) === (shell.knownBy.length === 0), `shell ${i} known and knownBy`);
  });
  const written = parseNotation(view.notation);
  expect(
    written.ok && formatNotation(written.pos) === view.notation,
    `the page reads ${view.notation} back: ${written.errors.join(' ')}`,
  );
  // The notation is what seat 1 can tell: every shell it has seen, and of the
  // other seat's knowledge only the shells seat 1 has seen as well.
  const seenBySeat1 = tube.shells
    .filter((shell) => shell.knownBy.includes('p1'))
    .map((shell) => `${shell.offset}${shell.known === 'live' ? 'L' : 'B'}`);
  expect(
    knownFacts(view.notation, 'p1').join() === seenBySeat1.join(),
    `the notation gives what seat 1 has seen: ${view.notation}`,
  );
  expect(
    knownFacts(view.notation, 'p2').every((fact) => seenBySeat1.includes(fact)),
    `the notation keeps to what seat 1 has seen: ${view.notation}`,
  );
  expect([null, 'p1', 'p2'].includes(view.toMove), `view.toMove is ${view.toMove}`);
  expect(typeof view.over === 'boolean', 'view.over');
  expect(view.over === (view.winner !== null), 'view.over and view.winner disagree');
  expect(!view.over || view.toMove === null, 'a move is due after the round is over');
  expect(tube.total > 0 || view.toMove === null, 'a move is due with an empty tube');
  expect(isInt(view.loadNumber) && view.loadNumber >= 0, 'view.loadNumber');
  expect(Array.isArray(view.legal), 'view.legal');
  const shouldList = !view.over && view.toMove === 'p1' && tube.total > 0;
  expect(shouldList === view.legal.length > 0, 'view.legal is listed when seat 1 is to move');
  view.legal.forEach((move, i) => {
    expect(move.id === String(i), `view.legal[${i}].id is ${move.id}`);
    checkMove(move, view, `view.legal[${i}]`);
  });
}

const EVENT_KEYS = {
  load: ['kind', 'live', 'blank', 'dealt', 'first', 'freed'],
  shot: ['kind', 'by', 'target', 'shell', 'damage'],
  item: ['kind', 'by', 'item', 'target', 'text'],
  learned: ['kind', 'by', 'offset', 'shell', 'private'],
  rule: ['kind', 'by', 'text'],
  skip: ['kind', 'seat'],
  over: ['kind', 'winner'],
};

function checkEvent(event, before, after) {
  const keys = EVENT_KEYS[event.kind];
  expect(keys !== undefined, `an event has kind ${event.kind}`);
  if (keys === undefined) return;
  meet(`${event.kind} event`);
  keysWithin(event, keys, `${event.kind} event`);
  switch (event.kind) {
    case 'load': {
      expect(event.live + event.blank >= 2 && event.live >= 1 && event.blank >= 1, 'load counts');
      expect(SEATS.includes(event.first), 'load.first');
      // The reload takes the handcuffs off every seat the view showed cuffed,
      // and off no other.
      expect(
        Array.isArray(event.freed) && event.freed.every((s) => SEATS.includes(s)),
        'load.freed',
      );
      for (const [i, seat] of SEATS.entries()) {
        expect(
          (before.seats[i].restraint === 'cuffed') === (event.freed ?? []).includes(seat),
          `load.freed and ${seat}'s restraint ${before.seats[i].restraint}`,
        );
        expect(after.seats[i].restraint === null, `${seat} keeps a restraint past a reload`);
      }
      if (event.freed?.length) meet('a reload that takes handcuffs off');
      const most = { don: 5, story1: 0, story2: 2, story3: 4 }[after.mode];
      const least = { don: 2, story1: 0, story2: 2, story3: 4 }[after.mode];
      for (const [i, seat] of SEATS.entries()) {
        const dealt = event.dealt[seat];
        expect(
          Array.isArray(dealt) && dealt.every((t) => TOKENS.includes(t)),
          `load.dealt.${seat}`,
        );
        const room = 8 - before.seats[i].hand.length;
        expect(
          dealt.length <= Math.min(most, room),
          `${after.mode} deals ${dealt.length} to ${seat}`,
        );
        expect(
          dealt.length >= Math.min(least, room),
          `${after.mode} deals ${dealt.length} to ${seat}`,
        );
      }
      break;
    }
    case 'shot':
      expect(SEATS.includes(event.by) && SEATS.includes(event.target), 'shot seats');
      expect(['live', 'blank'].includes(event.shell), 'shot.shell');
      expect(isInt(event.damage) && event.damage >= 0 && event.damage <= 2, 'shot.damage');
      expect(event.shell === 'live' || event.damage === 0, 'a blank dealt damage');
      break;
    case 'item':
      expect(SEATS.includes(event.by), 'item.by');
      expect(TOKENS.includes(event.item), `item.item is ${event.item}`);
      expect(event.target === undefined || SEATS.includes(event.target), 'item.target');
      expect(typeof event.text === 'string' && event.text.trim().length > 0, 'item.text');
      expect(
        event.item !== 'beer' || /\b(live|blank)\b/.test(event.text),
        'a Beer names its shell',
      );
      voice(event.text, 'item.text');
      break;
    case 'learned':
      expect(SEATS.includes(event.by), 'learned.by');
      expect(isInt(event.offset) && event.offset >= 0 && event.offset <= 7, 'learned.offset');
      expect(['live', 'blank'].includes(event.shell), 'learned.shell');
      expect(event.private === true, 'learned.private');
      break;
    case 'rule':
      expect(event.by === 'p2', 'rule.by');
      expect(typeof event.text === 'string' && event.text.trim().length > 0, 'rule.text');
      voice(event.text, 'rule.text');
      break;
    case 'skip':
      expect(SEATS.includes(event.seat), 'skip.seat');
      break;
    case 'over':
      expect(SEATS.includes(event.winner), 'over.winner');
      break;
    default:
  }
}

/** Checks a result of act() or advance() taken from `before`. */
function checkStep(result, before) {
  keysWithin(result, ['events', 'view'], 'a step');
  expect(Array.isArray(result.events), 'step events');
  for (const event of result.events) {
    checkEvent(event, before, result.view);
    pageReads(`${event.kind} event`, page.checkEvent(event));
  }
  checkView(result.view);
  // The damage a shot reports is what its target lost, so the charges add up
  // unless something else in the step changed them.
  const changers = new Set(['cig', 'med']);
  if (
    !result.events.some((e) => e.kind === 'load' || (e.kind === 'item' && changers.has(e.item)))
  ) {
    for (const [i, seat] of SEATS.entries()) {
      const lost = result.events
        .filter((e) => e.kind === 'shot' && e.target === seat)
        .reduce((sum, e) => sum + e.damage, 0);
      expect(
        before.seats[i].charges - result.view.seats[i].charges === lost,
        `${seat} lost charges no shot reported`,
      );
    }
  }
}

function checkRanking(ranking, view) {
  pageReads('ranking', page.checkRanking(ranking, view ?? null));
  keysWithin(
    ranking,
    ['mover', 'opponent', 'refused', 'moves', 'stopped', 'assumptions'],
    'ranking',
  );
  expect(SEATS.includes(ranking.mover), 'ranking.mover');
  expect(['solver', 'dealer'].includes(ranking.opponent), 'ranking.opponent');
  expect(ranking.refused === null || typeof ranking.refused === 'string', 'ranking.refused');
  voice(ranking.refused, 'ranking.refused');
  expect(Array.isArray(ranking.moves), 'ranking.moves');
  expect((ranking.refused === null) === ranking.moves.length > 0, 'refused and moves agree');
  ranking.moves.forEach((move, i) => {
    keysWithin(move, ['id', 'label', 'win', 'note'], `ranking.moves[${i}]`);
    expect(typeof move.id === 'string' && move.id.length > 0, 'ranking move id');
    expect(typeof move.label === 'string' && move.label.length > 0, 'ranking move label');
    voice(move.label, 'ranking move label');
    expect(typeof move.win === 'number' && move.win >= 0 && move.win <= 1, `win is ${move.win}`);
    // A move that only spends an item goes after the moves it ties with, and
    // rounding can leave it a hair above them.
    expect(i === 0 || move.win <= ranking.moves[i - 1].win + 1e-9, 'the ranking is best first');
    expect(
      move.note === null ||
        (typeof move.note === 'string' && /^Only spends the item/.test(move.note)),
      `ranking move note ${move.note}`,
    );
    voice(move.note, 'ranking move note');
  });
  expect(
    ranking.stopped === null ||
      (/^The search stopped/.test(ranking.stopped) && ranking.moves.length > 0),
    'ranking.stopped',
  );
  voice(ranking.stopped, 'ranking.stopped');
  expect(Array.isArray(ranking.assumptions), 'ranking.assumptions');
  ranking.assumptions.forEach((sentence) => voice(sentence, 'an assumption'));
  expect(!ranking.assumptions.some((a) => /stopped/.test(a)), 'the stop sentence stands apart');
  if (view !== null && ranking.refused === null) {
    // In a round every legal move is ranked once, under its own id and label.
    const ids = ranking.moves.map((m) => m.id).sort();
    expect(
      ids.join() ===
        view.legal
          .map((m) => m.id)
          .sort()
          .join(),
      'the ranking covers view.legal',
    );
    for (const move of ranking.moves) {
      expect(view.legal[Number(move.id)]?.label === move.label, `ranked label ${move.label}`);
    }
  }
}

// ---------------------------------------------------------------------------
// The pinned first loads.
// ---------------------------------------------------------------------------

const engine = wrap(await createEngine());

const PINNED = {
  1: 'p1=3/3[phone,med] p2=3/3[beer,cig] tube=2L3B turn=p1 load=1',
  2: 'p1=2/2[mg,inv,cuff] p2=2/2[cig,inv,adr] tube=2L3B turn=p1 load=1',
  4: 'p1=3/3[cig,beer,mg,med,phone] p2=3/3[adr,mg,saw,med,inv] tube=4L4B turn=p1 load=1',
  // docs/images/web-watch.jpg shows this round in its second load. When the
  // deal changes, take the picture again.
  5: 'p1=4/4[cuff,inv,inv,mg,beer] p2=4/4[adr,beer,beer,inv,saw] tube=3L4B turn=p1 load=1',
  6: 'p1=4/4[cig,cuff,mg,med,mg] p2=4/4[beer,mg,phone,beer,cuff] tube=1L1B turn=p1 load=1',
  7: 'p1=2/2[inv,cuff,adr] p2=2/2[med,beer,cuff] tube=4L4B turn=p1 load=1',
};

// The most of each type Double or Nothing deals a seat (docs/RULES.md, entry
// 5). A round starts with an empty table, so every hand of a first load keeps
// within them; a type missing here is not dealt in the mode.
const DON_CAPS = { saw: 3, mg: 3, beer: 2, adr: 2, cig: 1, cuff: 1, med: 1, phone: 1, inv: 8 };

function withinCaps(notation) {
  for (const [, list] of notation.matchAll(/p[12]=\d+\/\d+\[([a-z,]*)\]/g)) {
    const counts = {};
    for (const type of list.split(',').filter(Boolean)) counts[type] = (counts[type] ?? 0) + 1;
    for (const [type, count] of Object.entries(counts)) {
      if (count > (DON_CAPS[type] ?? 0)) return false;
    }
  }
  return true;
}

for (const [seed, first] of Object.entries(PINNED)) {
  expect(withinCaps(first), `seed ${seed} pinned load keeps within the caps`);
  const start = engine.newRound('don', Number(seed), 0, 'human').ok;
  checkView(start);
  expect(start.loadNumber === 0 && start.tube.total === 0 && start.toMove === null, 'a new round');
  const load = engine.advance().ok;
  checkStep(load, start);
  expect(load.view.notation === first, `seed ${seed} loads ${load.view.notation}`);
  expect(withinCaps(load.view.notation), `seed ${seed} dealt within the caps`);
  const ranking = engine.rank().ok;
  checkRanking(ranking, load.view);
}

// ---------------------------------------------------------------------------
// Rounds with the solver in seat 1, each played twice: once with advance()
// for the solver's moves and once with act() on the move rank() puts first.
// ---------------------------------------------------------------------------

function playRound(mode, seed, useAct, firstDecisions) {
  const steps = [];
  let view = engine.newRound(mode, seed, 0, 'solver').ok;
  checkView(view);
  steps.push(JSON.stringify(view));
  let first = true;
  for (let n = 0; n < 2000 && !view.over; n += 1) {
    let result;
    if (view.toMove === 'p1') {
      const ranking = engine.rank().ok;
      checkRanking(ranking, view);
      steps.push(JSON.stringify(ranking));
      if (first && firstDecisions !== null) firstDecisions.push(view.notation);
      first = false;
      result = useAct ? engine.act(ranking.moves[0].id) : engine.advance();
    } else {
      result = engine.advance();
    }
    expect(result.ok !== undefined, `${mode} seed ${seed}: ${result.error}`);
    if (result.ok === undefined) break;
    checkStep(result.ok, view);
    steps.push(JSON.stringify(result.ok));
    view = result.ok.view;
  }
  expect(view.over, `${mode} seed ${seed} ends`);
  const after = engine.advance().ok;
  expect(after.events.length === 0 && after.view.over, 'advance after the end changes nothing');
  return { steps, winner: view.winner };
}

const started = performance.now();
const donDecisions = [];
const record = {};
for (const mode of MODES) {
  const wins = { p1: 0, p2: 0 };
  for (let seed = 1; seed <= ROUNDS; seed += 1) {
    const one = playRound(mode, seed, seed % 2 === 0, mode === 'don' ? donDecisions : null);
    const two = playRound(mode, seed, seed % 2 !== 0, null);
    const same =
      one.steps.length === two.steps.length && one.steps.every((s, i) => s === two.steps[i]);
    expect(same, `${mode} seed ${seed} plays the same round twice`);
    wins[one.winner] += 1;
  }
  record[mode] = wins;
}
// A person in seat 1 picks moves by a fixed rule. Asking for a ranking before
// each pick must not change the round, since rank() draws nothing from the
// round's random numbers.
function playByRule(mode, seed, askFirst) {
  const steps = [];
  let view = engine.newRound(mode, seed, 0, 'human').ok;
  for (let n = 0; n < 2000 && !view.over; n += 1) {
    let result;
    if (view.toMove === 'p1') {
      if (askFirst) checkRanking(engine.rank().ok, view);
      result = engine.act(view.legal[(n * 7) % view.legal.length].id);
    } else {
      result = engine.advance();
    }
    expect(result.ok !== undefined, `${mode} seed ${seed} by rule: ${result.error}`);
    if (result.ok === undefined) break;
    checkStep(result.ok, view);
    steps.push(JSON.stringify(result.ok));
    view = result.ok.view;
  }
  expect(view.over, `${mode} seed ${seed} by rule ends`);
  return steps;
}
for (const mode of MODES) {
  for (let seed = 1; seed <= 10; seed += 1) {
    const plain = playByRule(mode, seed, false);
    const asked = playByRule(mode, seed, true);
    const same = plain.length === asked.length && plain.every((s, i) => s === asked[i]);
    expect(same, `${mode} seed ${seed}: a ranking changed the round`);
  }
}
const roundSeconds = (performance.now() - started) / 1000;
const MET = [
  'shoot yourself',
  'shoot the other seat',
  'steal',
  'Adrenaline alone',
  'a reload that takes handcuffs off',
  ...TOKENS.filter((t) => t !== 'adr').map((t) => `use ${t}`),
  ...Object.keys(EVENT_KEYS).map((kind) => `${kind} event`),
];
for (const what of MET) expect((seen[what] ?? 0) > 0, `the rounds never met: ${what}`);
const metInRounds = MET.map((what) => `${what} ${seen[what] ?? 0}`).join(', ');

// ---------------------------------------------------------------------------
// Errors and refusals.
// ---------------------------------------------------------------------------

const DEALER_HAS_NO_CHOICE =
  'The Dealer is to move and follows its script, so it has no choice to rank.';
const NOTHING_TO_RANK = 'There is no move to rank right now.';

{
  const fresh = wrap(await createEngine());
  expect(fresh.act('0').error === 'No round has been started.', 'act with no round');
  expect(fresh.advance().error === 'No round has been started.', 'advance with no round');
  expect(fresh.rank().ok.refused === NOTHING_TO_RANK, 'rank with no round');
}
expect(engine.newRound('endless', 1, 0, 'human').error !== undefined, 'an unknown mode');
for (const seed of [-1, 1.5, 2 ** 32, Number.NaN]) {
  expect(engine.newRound('don', seed, 0, 'human').error !== undefined, `seed ${seed}`);
}
for (const charges of [1, 5, -3]) {
  expect(engine.newRound('don', 1, charges, 'human').error !== undefined, `charges ${charges}`);
}
expect(engine.newRound('don', 1, 0, 'nobody').error !== undefined, 'an unknown seat');
for (const charges of [2, 3, 4]) {
  const view = engine.newRound('don', 9, charges, 'human').ok;
  expect(
    view.seats.every((s) => s.max === charges),
    `Double or Nothing on ${charges} charges`,
  );
}
expect(engine.newRound('story3', 9, 2, 'human').ok.seats[0].max === 5, 'story 3 sets its charges');

{
  let view = engine.newRound('don', 3, 0, 'human').ok;
  expect(engine.rank().ok.refused === NOTHING_TO_RANK, 'rank before the first load');
  expect(engine.act('0').error !== undefined, 'act before the first load');
  view = engine.advance().ok.view;
  expect(view.toMove === 'p1', 'seed 3 starts with seat 1');
  expect(
    engine.advance().error === 'Seat 1 is to move. Call act with one of view.legal.',
    'advance on a person in seat 1',
  );
  for (const id of ['', 'x', '-1', '1.0', String(view.legal.length), '0000']) {
    expect(engine.act(id).error !== undefined, `act with id ${JSON.stringify(id)}`);
  }
  const item = view.legal.find(
    (m) => m.kind === 'item' && m.item !== 'adr' && m.from === undefined,
  );
  if (item !== undefined) {
    const empty = view.seats[0].items.indexOf(null);
    expect(engine.act(item.id, empty).error !== undefined, 'act with an empty tray slot');
    expect(engine.act('0', 0).error !== undefined, 'a shot given a tray slot');
    const played = engine.act(item.id, item.slot).ok;
    checkStep(played, view);
    expect(played.view.seats[0].items[item.slot] === null, 'the move empties the slot it names');
  }
  // Seed 5 deals seat 1 two Inverters side by side, which are one move, and
  // the slot given with it says which of them goes.
  view = engine.newRound('don', 5, 0, 'human').ok;
  view = engine.advance().ok.view;
  const inverter = view.legal.find((m) => m.item === 'inv' && m.from === undefined);
  const other = view.seats[0].items.lastIndexOf('inv');
  expect(inverter !== undefined && other !== inverter.slot, 'seed 5 deals seat 1 two Inverters');
  const spent = engine.act(inverter.id, other).ok;
  checkStep(spent, view);
  expect(spent.view.seats[0].items[other] === null, 'the move empties the slot it is given');
  expect(spent.view.seats[0].items[inverter.slot] === 'inv', 'the move leaves its own slot');
  // Shoot the Dealer until it is the Dealer's turn, then ask for a ranking.
  for (let n = 0; n < 40; n += 1) {
    const current = engine.advance();
    if (current.ok !== undefined && current.ok.view.toMove === 'p2') {
      const ranking = engine.rank().ok;
      expect(
        ranking.refused === DEALER_HAS_NO_CHOICE && ranking.mover === 'p2',
        'rank on the Dealer',
      );
      expect(engine.act('0').error !== undefined, 'act on the Dealer');
      break;
    }
    if (current.ok !== undefined && current.ok.view.over) break;
    if (current.error !== undefined) engine.act('1');
  }
}

{
  const ranking = engine.advise('p1=3/4[saw] p2=3/4[mg,beer] tube=2L2B turn=p2', 'dealer', 0).ok;
  expect(
    ranking.refused ===
      `${DEALER_HAS_NO_CHOICE} Choose the solver as the opponent, or give the turn to seat 1.`,
    'advise on the Dealer',
  );
  const deep = engine.advise('p1=2/4[saw,mg] p2=4/4[beer,cuff] tube=2L3B turn=p1', 'solver', 2).ok;
  expect(deep.refused !== null && deep.moves.length === 0, 'advise past one reload');
  const bad = engine.advise('p1=3/4 p2=9/4 tube=2L2B turn=p1', 'solver', 0).ok;
  expect(/^The position cannot be used: /.test(bad.refused), 'advise on a bad position');
  expect(
    engine.advise('p1=3/4 p2=3/4 tube=2L2B turn=p1', 'nobody', 0).error !== undefined,
    'advise opponent',
  );
  const cuffed = engine.advise(
    'p1=3/4[saw] p2=3/4[mg,adr] tube=2L2B turn=p1 cuffed=p1',
    'dealer',
    0,
  ).ok;
  expect(
    cuffed.refused !== null && cuffed.mover === 'p2',
    'advise with seat 1 cuffed against the Dealer',
  );
  // Full trays through one reload reach the node limit, and the ranking says so.
  const heavy = engine.advise(
    'p1=3/4[saw,mg,beer,adr,cuff] p2=4/4[saw,beer,cig,adr,inv] tube=3L4B turn=p1',
    'solver',
    1,
  ).ok;
  expect(heavy.refused === null && heavy.stopped !== null, 'advise at the node limit');
  const light = engine.advise('p1=3/4 p2=3/4 tube=2L2B turn=p1', 'solver', 1).ok;
  expect(light.refused === null && light.stopped === null, 'advise within the node limit');
  for (const r of [deep, bad, ranking, cuffed, heavy, light]) checkRanking(r, null);
}

// ---------------------------------------------------------------------------
// The page's own reader of positions, against the engine's.
// ---------------------------------------------------------------------------

{
  const INVERTED =
    'A chamber a seat has seen cannot also be marked inverted. Name the type it fires as and clear Inverted.';
  const unclosed = (seat) => `The item list of ${seat} is not closed. End it with ], as in ${seat}=4/4[saw,beer].`;
  const refusedTexts = [
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 inverted flipped known=p1:0L', INVERTED],
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 inverted known=p2:0B', INVERTED],
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 known=p1:0L known=p1:0B', 'Shell 1 is named as both live and blank.'],
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 known=p2:1L,1B', 'Shell 2 is named as both live and blank.'],
    ['p1=4/4[saw p2=4/4 tube=2L3B turn=p1', unclosed('p1')],
    ['p1=4/4[saw p2=4/4[mg] tube=2L3B turn=p1', unclosed('p1')],
    ['p1=4/4 p2=4/4[ tube=2L3B turn=p1', unclosed('p2')],
    ['p1=4/4 tube=2L3B turn=p1 p2=4/4[saw,beer', unclosed('p2')],
    ...['load=0', 'load=5', 'load=2:2L3B:4', 'load=5:0L3B:4', 'load=5:2L3B:9'].map((token) => [
      `p1=4/4 p2=4/4 tube=2L3B turn=p1 ${token}`,
      `load must look like load=3, or load=5:2L3B:4 for the fifth load or a later one, not "${token}".`,
    ]),
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 load=2 load=3', 'load is given twice.'],
    ...['tally=p1:cig', 'tally=p3:cig-1', 'tally=p1:cig-0', 'tally=p1:cig-1,cig+1'].map((token) => [
      `p1=4/4 p2=4/4 tube=2L3B turn=p1 ${token}`,
      `tally must look like tally=p1:cig-1 or tally=p2:adr+1,cig-1, not "${token}".`,
    ]),
    ['p1=4/4 p2=4/4 tube=2L3B turn=p1 tally=p1:cig-1 tally=p1:adr+1', 'tally is given twice for p1.'],
  ];
  for (const [text, why] of refusedTexts) {
    const read = parseNotation(text);
    expect(!read.ok, `the page refuses ${text}`);
    expect(
      read.errors.length === 1 && read.errors[0] === why,
      `the page says why it refuses ${text}: ${read.errors.join(' ')}`,
    );
    voice(why, 'a refusal by the page');
    const ranking = engine.advise(text, 'solver', 0).ok;
    expect(/^The position cannot be used: /.test(ranking.refused), `the engine refuses ${text}`);
  }
  for (const text of [
    'p1=4/4[saw,beer] p2=4/4 tube=2L3B turn=p1 inverted',
    'p1=4/4 p2=4/4[mg] tube=2L3B turn=p1 inverted known=p1:1L',
    'p1=4/4 p2=4/4 tube=2L3B turn=p1 flipped known=p1:0L',
    'p1=4/4[cig,saw] p2=4/4 tube=2L3B turn=p1 listcigs load=3 tally=p1:cig-1',
    'p1=4/4[cig] p2=4/4[mg] tube=2L3B turn=p1 load=5:2L3B:4 tally=p1:cig-1,adr+2 tally=p2:beer+1 phoned=p2@5',
  ]) {
    const read = parseNotation(text);
    expect(read.ok && formatNotation(read.pos) === text, `the page reads ${text} back`);
    expect(engine.advise(text, 'solver', 0).ok.refused === null, `the engine reads ${text}`);
  }
  expect(parseNotation('p1=4/4[saw, beer] p2=4/4[] tube=2L3B').ok, 'the page reads a spaced list');

  // Edits on the table that the engine refuses. The page says so before it asks.
  for (const [text, why] of [
    ['p1=4/4 p2=4/4 tube=2L2B turn=p1 phoned=p2@3', /^Seat 2 used a Burner Phone at 3 shells \(phoned=p2@3\), but the tube holds 4\./],
    ['p1=4/4 p2=4/4 tube=2L2B turn=p2 skipped=p2', /^The seat to move has its turn back/],
  ]) {
    const problems = validatePosition(parseNotation(text).pos);
    expect(problems.length === 1 && why.test(problems[0]), `the page names one problem in ${text}: ${problems.join(' ')}`);
    problems.forEach((problem) => voice(problem, 'a problem the page names'));
    expect(/^The position cannot be used: /.test(engine.advise(text, 'solver', 0).ok.refused), `the engine refuses ${text}`);
  }
  for (const text of ['p1=4/4 p2=4/4 tube=1L2B turn=p1 phoned=p2@3', 'p1=4/4 p2=4/4 tube=2L2B turn=p1 skipped=p2']) {
    expect(validatePosition(parseNotation(text).pos).length === 0, `the page names no problem in ${text}`);
  }

  // Emptying a tray in the editor leaves the tally of the item that was in it.
  const text = 'p1=4/4[cig] p2=4/4 tube=2L3B turn=p1 load=2 tally=p1:cig-1';
  const read = parseNotation(text).pos;
  const edited = clonePosition(read);
  edited.seats[0].items.fill(null);
  edited.tally.p1.adr = 1;
  expect(formatNotation(read) === text, 'an edit leaves the position it was copied from');
  expect(
    engine.advise(formatNotation(edited), 'dealer', 0).ok.refused === null,
    `the engine answers ${formatNotation(edited)}`,
  );
}

// ---------------------------------------------------------------------------
// Pasted command lines, read with the advisor's own defaults.
// ---------------------------------------------------------------------------

{
  const TEXT = 'p1=3/4[saw] p2=3/4[mg,beer] tube=2L2B turn=p1';
  const line = (options, text = TEXT) => readPaste(`./build/advisor --position "${text}"${options}`);
  const told = (read, count, what) => {
    expect(read.errors.length === 0, `${what} is read: ${read.errors.join(' ')}`);
    expect(read.notes.length === count, `${what} gives ${count} notes: ${read.notes.join(' ')}`);
    read.notes.forEach((note) => voice(note, 'a note on a command line'));
  };
  const plain = line(' --reloads 0');
  expect(plain.opponent === 'solver' && plain.reloads === 0, 'no --opponent means the solver');
  told(plain, 0, 'a line without --opponent');
  const short = line(' --opponent dealer');
  expect(short.opponent === 'dealer' && short.reloads === 1, 'no --reloads sets 1 reload');
  told(short, 1, 'a line without --reloads');
  const older = line(' --reloads 0 --opponent optimal');
  expect(older.opponent === 'solver', '--opponent optimal means the solver');
  told(older, 0, 'a line with --opponent optimal');
  const auto = line(' --opponent dealer --reloads auto');
  expect(auto.opponent === 'dealer' && auto.reloads === 1, '--reloads auto sets 1 reload');
  told(auto, 1, 'a line with --reloads auto');
  expect(line(' --reloads some').errors.length === 1, 'a reload count that is no number');
  const second = TEXT.replace('turn=p1', 'turn=p2');
  told(line(' --reloads 0 --seat 1'), 0, '--seat 1 with seat 1 to move');
  told(line(' --reloads 0 --seat 2'), 1, '--seat 2 with seat 1 to move');
  told(line(' --reloads 0 --seat 2', second), 0, '--seat 2 with seat 2 to move');
  told(line(' --reloads 0 --seat 1', second), 1, '--seat 1 with seat 2 to move');
  told(line(' --reloads 0', second), 1, 'no --seat with seat 2 to move');
  told(line(' --reloads 0 --opponent dealer', second), 0, 'no --seat against the dealer');
  const alone = readPaste(TEXT);
  expect(alone.opponent === null && alone.reloads === null, 'a position alone sets no option');
  told(alone, 0, 'a position alone');
}

// ---------------------------------------------------------------------------
// What the seat to move can tell of the shells in a written position.
// ---------------------------------------------------------------------------

{
  const read = (tokens) => {
    const { pos } = parseNotation(`p1=4/4 p2=4/4 turn=p1 ${tokens}`);
    const shells = Array.from({ length: pos.live + pos.blank }, (_, offset) => {
      const knownBy = SEATS.filter((seat) => pos.known[seat][offset]);
      return { offset, known: pos.known[knownBy[0]]?.[offset] ?? null, knownBy };
    });
    return readWritten({ live: pos.live, blank: pos.blank, shells }, pos.turn, pos);
  };
  const near = (a, b) => a !== null && Math.abs(a - b) <= 1e-9;
  for (const [tokens, chance] of [
    ['tube=2L3B', 0.4],
    ['tube=2L3B inverted', 0.6],
    ['tube=2L3B known=p2:0L', 0.4],
    ['tube=2L3B known=p1:0L flipped', 1],
    ['tube=2L3B known=p2:0L flipped', 0.8],
    ['tube=3L1B known=p2:0B flipped', 0],
    ['tube=0L5B known=p2:0B flipped', 0.8],
  ]) {
    expect(near(read(tokens).chance, chance), `${tokens}: the chamber is ${read(tokens).chance}`);
  }
  expect(
    read('tube=0L5B known=p2:0B flipped').shells.every((shell) => shell.how === null),
    'a flip seat 1 cannot see through settles no shell',
  );
}

// The shell dialog says that a shell only the other seat has seen counts for
// the answer without its type.
{
  const wins = (known) =>
    engine
      .advise(`p1=2/4[mg,saw] p2=4/4[beer,cuff] tube=2L3B turn=p1${known}`, 'solver', 0)
      .ok.moves.map((move) => [move.label, move.win.toFixed(9)].join(' '))
      .join();
  expect(wins(' known=p2:1L') === wins(' known=p2:1B'), 'the type only the other seat has seen');
  expect(wins(' known=p2:1L') !== wins(''), 'the other seat knowing a shell');
  const dialog = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
  expect(
    dialog.includes('but the answer counts on the other seat knowing it.'),
    'the shell dialog says what the other seat knowing a shell does',
  );
}

// ---------------------------------------------------------------------------
// The page's Watch and Play modes on a stand-in for the browser.
// ---------------------------------------------------------------------------

{
  const browser = enterBrowser((method, args) => {
    if (method === 'newRound') {
      const [{ mode, seed, charges, seat }] = args;
      return engine.newRound(mode, seed, charges ?? 0, seat);
    }
    if (method === 'act') return engine.act(args[0], args[1] ?? -1);
    return engine[method]();
  });
  const GAP = 1100; // the wait between two steps at normal speed
  const steps = () => browser.calls.filter((c) => c === 'act' || c === 'advance').length;
  const gaps = () => browser.waits.filter((ms) => ms === GAP).length;
  const SWITCH = field('input', 'checkbox');
  const SPEED = field('input', 'radio');
  const SEED = field('input', 'text');

  app.mode = 'watch';
  const watchForm = roundForm('don', 5);
  const watchPanel = panel({
    '#w-form': watchForm,
    'input[name="w-speed"]:checked': element({ value: 'normal' }),
  });
  const watch = createWatch({ table: element(), panel: watchPanel });
  const watched = watch.state;
  const idle = () => Boolean(watched.view) && !watched.busy && !watched.rankBusy;
  watch.enter();
  expect(await browser.until(idle), 'Watch deals its round');
  for (const [name, target] of [
    ['a switch', SWITCH],
    ['a speed', SPEED],
  ]) {
    const before = steps();
    await browser.press('s', target);
    expect(await browser.until(idle), 'a step in Watch ends');
    expect(steps() === before + 1, `S steps after a click on ${name}`);
    await browser.press('p', target);
    expect(watched.playing, `P plays after a click on ${name}`);
    await browser.press('p', target);
    expect(!watched.playing, `P pauses after a click on ${name}`);
    expect(await browser.until(idle), 'a paused step in Watch ends');
  }
  {
    const before = steps();
    await browser.press('s', SEED);
    await browser.press('p', SEED);
    expect(steps() === before && !watched.playing, 'S and P only type in the seed box');
  }

  // Pause and Play pressed three times each while one wait runs.
  await browser.press('p');
  const waited = gaps();
  expect(await browser.until(() => gaps() > waited), 'Watch waits between its steps');
  for (let n = 0; n < 6; n += 1) await browser.press('p');
  expect(watched.playing, 'Watch plays on after an even number of presses');
  const settled = steps() + 2;
  expect(await browser.until(() => steps() >= settled), 'Watch goes on stepping');
  const from = { steps: steps(), gaps: gaps() };
  expect(await browser.until(() => steps() >= from.steps + 5), 'Watch takes five more steps');
  expect(
    gaps() - from.gaps === steps() - from.steps,
    `Watch takes one step a wait: ${steps() - from.steps} steps, ${gaps() - from.gaps} waits`,
  );
  await browser.press('p');
  const last = steps();
  await browser.until(() => false);
  expect(steps() === last && !watched.playing, 'Pause stops the steps');

  // New round pressed while the ranking of the old one is still out.
  const deal = (form, seed) => {
    form.elements.seed.value = String(seed);
    for (const handler of form.on.submit) handler({ preventDefault() {} });
  };
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  deal(watchForm, 5);
  expect(await browser.until(idle), 'Watch deals another round');
  await browser.press('s');
  browser.hold();
  expect(await browser.until(() => watched.rankBusy), 'the ranking after a step is out');
  watched.restoring = 'Restoring this round.';
  deal(watchForm, 7);
  expect(watched.restoring === '', 'New round in Watch ends the word on a replay');
  await browser.release();
  expect(watched.ranking === null, 'a late ranking stays off the new round');
  expect(await browser.until(() => idle() && watched.ranking), 'the new round is loaded and ranked');
  expect(same(watched.ranking, engine.rank().ok), 'the ranking shown is of the new round');
  expect(watchPanel.querySelector('#w-step').disabled === false, 'Step can be pressed on the new round');
  {
    const before = steps();
    await browser.press('s');
    expect(await browser.until(idle), 'a step on the new round ends');
    expect(steps() === before + 1, 'Step plays on the new round');
  }
  watch.leave();

  app.mode = 'play';
  const board = element();
  const playForm = roundForm('don', 5);
  const playPanel = panel({ '#p-form': playForm });
  const play = createPlay({ table: board, panel: playPanel });
  const played = play.state;
  const myTurn = () => played.view?.toMove === 'p1' && !played.busy;
  play.enter();
  expect(await browser.until(myTurn), 'Play deals its round');
  await browser.press('g', SEED);
  await browser.press('h', SEED);
  expect(played.sel === null && played.hint === null, 'G and H only type in the seed box');
  await browser.press('g', SWITCH);
  expect(played.sel?.kind === 'gun', 'G picks up the shotgun after a click on the switch');
  await browser.press('Escape', SWITCH);
  await browser.press('h', SWITCH);
  expect(played.hint?.moves.length > 0, 'H gives a hint after a click on the switch');

  // A move made while a hint is still being worked out.
  const move = (item) => played.view.legal.find((m) => m.item === item && !m.from);
  board._onAction('move', { id: move('inv').id });
  expect(await browser.until(myTurn), 'seat 1 moves again after an Inverter');
  expect(played.hint === null, 'a move clears the hint');
  browser.hold();
  await browser.press('h');
  expect(played.hintBusy, 'the hint is being worked out');
  board._onAction('move', { id: move('beer').id });
  await browser.release();
  expect(await browser.until(myTurn), 'seat 1 moves again after a Beer');
  expect(played.hint === null && !played.hintBusy, 'a late hint stays off the next position');
  await browser.press('h');
  expect(played.hint?.moves.length === played.view.legal.length, 'the next hint is shown');

  // New round pressed while a hint is still being worked out.
  browser.hold();
  await browser.press('h');
  expect(played.hintBusy, 'another hint is being worked out');
  played.restoring = 'Restoring this round.';
  deal(playForm, 1);
  expect(played.restoring === '', 'New round in Play ends the word on a replay');
  await browser.release();
  expect(await browser.until(myTurn), 'Play deals another round');
  expect(played.hint === null, 'a late hint stays off the new round');
  expect(playPanel.querySelector('#p-hint').disabled === false, 'Hint can be pressed on the new round');
  await browser.press('h');
  expect(same(played.hint, engine.rank().ok), 'the hint shown is of the new round');
  play.leave();

  // In Advise, a flipped chamber is cleared and marked as seen again.
  app.mode = 'advise';
  const dialog = element({}, () => null);
  const form = element({ elements: { kind: element(), seenP1: element(), seenP2: element() } });
  dialog.querySelector = (selector) => (selector === 'form' ? form : null);
  document.getElementById = (id) => (id === 'dlg-shell' ? dialog : element());
  const advise = createAdvise({ table: element(), panel: panel({ '#a-ask': element({}, () => element()) }) });
  const markChamber = (kind) => {
    advise.state.editShell = 0;
    form.elements.kind.value = kind;
    form.elements.seenP2.checked = true;
    dialog.returnValue = 'save';
    for (const handler of dialog.on.close) handler();
    return formatNotation(advise.state.pos);
  };
  advise.open('p1=3/4 p2=3/4 tube=2L3B turn=p1 flipped known=p2:0L');
  expect(/ flipped /.test(markChamber('blank')), 'a flipped chamber stays flipped when its type is edited');
  expect(!/flipped/.test(markChamber('unknown')), 'a chamber nobody has seen is not flipped');
  expect(!/flipped/.test(markChamber('live')), 'a chamber that was cleared and seen again is not flipped');
  browser.leave();
}

// ---------------------------------------------------------------------------
// The contrast of an answer that is out of date, which the page fades.
// ---------------------------------------------------------------------------

{
  const css = readFileSync(new URL('../style.css', import.meta.url), 'utf8').replace(/\/\*[^]*?\*\//g, '');
  /** The last value a top-level rule for `selector` gives `property`. */
  const style = (selector, property) => {
    let value = null;
    for (const [, selectors, body] of css.matchAll(/^([^\s@}][^{}]*)\{([^}]*)\}/gm)) {
      if (!selectors.split(',').some((s) => s.trim() === selector)) continue;
      for (const [, name, given] of body.matchAll(/([\w-]+):\s*([^;]+);/g)) {
        if (name === property) value = given.trim();
      }
    }
    return value?.replace(/^var\((--[\w-]+)\)$/, (_, name) => style(':root', name)) ?? null;
  };
  const rgb = (hex) => [1, 3, 5].map((i) => Number.parseInt(hex.slice(i, i + 2), 16));
  const mix = (top, under, share) => top.map((c, i) => share * c + (1 - share) * under[i]);
  const light = (colour) => {
    const [r, g, b] = colour.map((c) =>
      c / 255 <= 0.04045 ? c / 255 / 12.92 : ((c / 255 + 0.055) / 1.055) ** 2.4,
    );
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  };
  const contrast = (a, b) => {
    const [dark, bright] = [light(a), light(b)].sort((x, y) => x - y);
    return (bright + 0.05) / (dark + 0.05);
  };
  const share = Number(style('.rank__list.is-stale', 'opacity'));
  expect(share > 0 && share < 1, `an answer out of date is faded: ${share}`);
  // The card runs from the one colour to the other, top to bottom.
  for (const card of [style(':root', '--card-2'), style(':root', '--card')].map(rgb)) {
    for (const [selector, own] of [
      ['body', false], // the name of a move
      ['.rank__val', false],
      ['.rank__item.is-best .rank__val', false],
      ['.rank__gap', false],
      ['.rank__item.is-best .rank__gap', false],
      ['.tag--best', true],
      ['.tag--plays', true],
      ['.tag--played', true],
    ]) {
      const under = own ? mix(rgb(style(selector, 'background')), card, share) : card;
      const ratio = contrast(mix(rgb(style(selector, 'color')), card, share), under);
      expect(ratio >= 4.5, `${selector} in an answer out of date is at ${ratio.toFixed(2)} to 1`);
    }
  }
}

// ---------------------------------------------------------------------------
// advise() against the native advisor.
// ---------------------------------------------------------------------------

function native(text, opponent, seat) {
  const args = ['--position', text, '--reloads', '0', '--json', '--seat', String(seat + 1)];
  if (opponent === 'dealer') args.push('--opponent', 'dealer');
  try {
    return JSON.parse(
      execFileSync(advisor, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }),
    );
  } catch {
    return null;
  }
}

/** A move's kind and item, which the native text and the page's label both name. */
function nativeMove(text) {
  if (text === 'shoot self') return 'shoot self';
  if (text.startsWith('shoot ')) return 'shoot other';
  if (text === 'use Adrenaline') return 'adrenaline alone';
  const steal = /^steal (.+?)(?: #\d+)? from p\d and use it/.exec(text);
  if (steal) return `steal ${steal[1]}`;
  const use = /^use (.+?)(?: #\d+)?(?: on p\d)?$/.exec(text);
  return use ? `use ${use[1]}` : text;
}

function pageMove(label) {
  if (label === 'Shoot yourself') return 'shoot self';
  if (label.startsWith('Shoot ')) return 'shoot other';
  if (label === 'Use Adrenaline and take nothing') return 'adrenaline alone';
  const steal = /^Use Adrenaline to take (?:your|the \w+’s) (.+?)(?: in slot \d)?$/.exec(label);
  if (steal) return `steal ${steal[1]}`;
  const use = /^Use the (.+?)(?: in slot \d)?(?: on .+)?$/.exec(label);
  return use ? `use ${use[1]}` : label;
}

const FIXED = [
  'p1=2/4[saw,mg] p2=4/4[beer,cuff] tube=2L3B turn=p1',
  'p1=2/4[saw] p2=3/4[mg,beer] tube=2L2B turn=p1',
  'p1=4/4[mg] p2=4/4 tube=2L3B turn=p1',
  'p1=3/4[saw] p2=3/4[mg,beer] tube=2L2B turn=p2',
  'p1=3/4[saw] p2=3/4[mg,adr] tube=2L2B turn=p1 cuffed=p1',
  'p1=2/2[adr] p2=2/2[cig,beer] tube=1L2B turn=p1',
  'p1=2/3[cig,adr,cig] p2=2/3[adr,mg,cuff,saw] tube=3L2B turn=p1 known=p1:1L',
  // Cigarettes at full charges, tied with moves that do something, and leading
  // them while the dealer holds an Adrenaline that could take it.
  'p1=4/4[cig,saw] p2=4/4 tube=1L1B turn=p1',
  'p1=4/4[cig] p2=3/4[adr] tube=2L1B turn=p1',
];
const positions = [...FIXED, ...donDecisions];
let compared = 0;
let refusedBoth = 0;
const adviseStarted = performance.now();
for (const text of positions) {
  for (const opponent of ['solver', 'dealer']) {
    const ours = engine.advise(text, opponent, 0).ok;
    checkRanking(ours, null);
    const turn = / turn=p2/.test(text) ? 1 : 0;
    if (opponent === 'dealer' && turn === 1) continue;
    let theirs = native(text, opponent, turn);
    if (theirs !== null && theirs.mover !== SEATS[turn] && opponent === 'solver') {
      theirs = native(text, opponent, SEATS.indexOf(theirs.mover));
    }
    if (theirs === null || theirs.refused || theirs.actions.length === 0) {
      expect(ours.refused !== null, `${opponent} ${text}: the advisor gives no ranking`);
      refusedBoth += 1;
      continue;
    }
    expect(ours.refused === null, `${opponent} ${text}: refused ${ours.refused}`);
    if (ours.refused !== null) continue;
    expect(ours.mover === theirs.mover, `${opponent} ${text}: mover ${ours.mover}`);
    expect(ours.moves.length === theirs.actions.length, `${opponent} ${text}: move count`);
    theirs.actions.forEach((action, i) => {
      const move = ours.moves[i];
      expect(
        move !== undefined && Math.abs(move.win - action.value) <= 1e-9,
        `${opponent} ${text}: row ${i}`,
      );
      expect(
        move !== undefined && pageMove(move.label) === nativeMove(action.action),
        `${opponent} ${text}: ${move?.label} is ${action.action}`,
      );
      expect(
        move !== undefined && (move.note !== null) === action.spendsOnly,
        `${opponent} ${text}: ${move?.label} and the advisor agree on spending only`,
      );
    });
    compared += 1;
  }
}

// The command line the page shows gives the page's own answer when it is run,
// and reads back as it was asked.
const example = /'(\.\/build\/advisor [^']*)'/.exec(
  readFileSync(new URL('../js/advise.js', import.meta.url), 'utf8'),
)?.[1];
const asked = FIXED.flatMap((text) =>
  ['solver', 'dealer'].map((opponent) => ({ text, opponent, reloads: 0 })),
)
  .filter(({ text }) => validatePosition(parseNotation(text).pos).length === 0)
  .filter(({ text, opponent }) => opponent === 'solver' || !text.includes('turn=p2'))
  .map((one) => ({ ...one, line: formatCommand(one.text, one) }));
expect(example !== undefined, 'Advise shows a command line among its examples');
if (example !== undefined) {
  const { notation, opponent, reloads } = readPaste(example);
  asked.push({ text: notation, opponent, reloads, line: example });
}
for (const { text, opponent, reloads, line } of asked) {
  const back = readPaste(line);
  expect(back.errors.length === 0 && back.notes.length === 0, `${line} reads back without notes`);
  expect(
    back.notation === text && back.opponent === opponent && back.reloads === reloads,
    `${line} reads back as it was asked`,
  );
  const ours = engine.advise(text, opponent, reloads).ok;
  const run = line.replace(/^\.\/build\/advisor/, '"$ADVISOR" --json');
  const theirs = JSON.parse(
    execFileSync('sh', ['-c', run], { encoding: 'utf8', env: { ...process.env, ADVISOR: resolve(advisor) } }),
  );
  expect(
    ours.mover === theirs.mover &&
      ours.moves.length === theirs.actions.length &&
      ours.moves.every((move, i) => Math.abs(move.win - theirs.actions[i].value) <= 1e-9),
    `${line} gives the page's answer`,
  );
}
const adviseSeconds = (performance.now() - adviseStarted) / 1000;

console.log(`rounds: ${ROUNDS} a mode, each played twice, in ${roundSeconds.toFixed(1)} s`);
for (const mode of MODES) console.log(`  ${mode}: seat 1 won ${record[mode].p1} of ${ROUNDS}`);
console.log(`  met in the rounds: ${metInRounds}`);
console.log(
  `advise: ${compared} answers matched the advisor, ${refusedBoth} refused by both, in ${adviseSeconds.toFixed(1)} s`,
);
console.log(`${checks} checks, ${failures} failed`);
process.exit(failures === 0 ? 0 : 1);
