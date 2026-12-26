// A stand-in for the browser, enough for Node to run the page's Watch and
// Play modes (web/js/watch.js and web/js/play.js) against an engine: elements
// that keep what is set on them, a clock the test moves, a worker whose
// replies the test can hold back, and key presses.

const listening = () => {
  const on = {};
  return {
    on,
    addEventListener: (type, handler) => (on[type] ??= []).push(handler),
    removeEventListener: (type, handler) => {
      on[type] = (on[type] ?? []).filter((h) => h !== handler);
    },
  };
};

/** An element. It finds nothing inside itself unless `find` says otherwise. */
export function element(fields = {}, find = () => null) {
  return {
    ...listening(),
    dataset: {},
    style: {},
    innerHTML: '',
    textContent: '',
    checked: false,
    disabled: false,
    querySelector: find,
    setAttribute() {},
    getAttribute: () => null,
    removeAttribute() {},
    appendChild() {},
    contains: () => false,
    closest: () => null,
    focus() {},
    ...fields,
  };
}

/** A panel that makes each part the first time the page asks for it. */
export function panel(parts) {
  const made = new Map(Object.entries(parts));
  return element({}, (selector) => {
    if (!made.has(selector)) made.set(selector, element());
    return made.get(selector);
  });
}

/** A round form with its game and seed filled in. */
export function roundForm(game, seed) {
  return element({ elements: { game: element({ value: game }), seed: element({ value: String(seed) }) } });
}

/** A field that has the focus. It matches the simple selectors the page's keys look for. */
export function field(tag, type) {
  const matches = (selector) => {
    const [, name, rest] = /^([a-z]*)(.*)$/.exec(selector.trim());
    const not = [...rest.matchAll(/:not\(\[type="(\w+)"\]\)/g)].map((m) => m[1]);
    return name === tag && !not.includes(type);
  };
  return { closest: (list) => (list.split(',').some(matches) ? {} : null) };
}

/**
 * Put the stand-in in place of the browser. `answer(method, args)` gives the
 * engine's {ok} or {error}. Returns the handles a test drives it with; call
 * leave() at the end.
 */
export function enterBrowser(answer) {
  const realTimeout = globalThis.setTimeout;
  const document = {
    ...listening(),
    activeElement: null,
    querySelector: () => null,
    createElement: () => element(),
  };
  const calls = []; // every call that reached the engine, in order
  const waits = []; // the length of every wait the page has started
  const timers = [];
  let now = 0;
  let held = null;

  globalThis.document = document;
  globalThis.window = { matchMedia: () => ({ matches: false }), innerHeight: 800 };
  globalThis.Worker = class {
    postMessage({ id, method, args }) {
      calls.push(method);
      const reply = () => this.onmessage({ data: { id, ...answer(method, args) } });
      if (held) held.push(reply);
      else reply();
    }
  };
  globalThis.setTimeout = (run, ms = 0) => {
    waits.push(ms);
    timers.push({ at: now + ms, run });
  };

  /** Let every promise that can settle do so. */
  const settle = () => new Promise((resolve) => setImmediate(resolve));

  return {
    calls,
    waits,
    settle,
    /** Run the clock to the next timer. Returns false when nothing waits. */
    async tick() {
      await settle();
      if (timers.length === 0) return false;
      timers.sort((a, b) => a.at - b.at);
      const next = timers.shift();
      now = next.at;
      next.run();
      await settle();
      return true;
    },
    /** Run the clock until `done()` holds. Returns whether it came to hold. */
    async until(done) {
      for (let n = 0; n < 2000; n += 1) {
        await settle();
        if (done()) return true;
        if (!(await this.tick())) return done();
      }
      return false;
    },
    /** Press a key with `target` holding the focus. */
    async press(key, target = field('body')) {
      const event = { key, target, preventDefault() {} };
      // A browser calls only the listeners present when the key goes down. The
      // copy keeps out one that a handler adds, which would join this list.
      // oxlint-disable-next-line unicorn/no-useless-spread
      for (const handler of [...(document.on.keydown ?? [])]) handler(event);
      await settle();
    },
    /** Keep the engine's replies back until release(). */
    hold() {
      held = [];
    },
    async release() {
      const replies = held;
      held = null;
      for (const reply of replies) reply();
      await settle();
    },
    leave() {
      globalThis.setTimeout = realTimeout;
      delete globalThis.document;
      delete globalThis.window;
      delete globalThis.Worker;
    },
  };
}
