// Shapes the page's own modules share. The ones that cross the bridge are in
// bridge.d.ts.

import type { EngineEvent, ItemToken, Move, RoundSettings, Seat, SeatId, Shell, ShellKind, Tube, View } from './bridge.d.ts';

/** A value read as a T whose fields may still hold anything. A union has the fields of all its kinds. */
export type Unchecked<T> = Record<T extends unknown ? keyof T : never, any>;

export type PageMode = 'watch' | 'play' | 'advise';

/** The modes that play a round. */
export type RoundMode = 'watch' | 'play';

/** The parts of index.html a mode is built on. */
export interface ModeParts {
  table: TableRoot;
  panel: HTMLElement;
  /** Shows a written position in Advise. */
  openInAdvise?: (notation: string) => void;
}

/** The form that deals a round: Game and Seed. */
export interface RoundForm extends HTMLFormElement {
  readonly elements: HTMLFormControlsCollection & { game: HTMLSelectElement; seed: HTMLInputElement };
}

/** What the log takes: the engine's events, and the page's own notes. */
export type LogEvent = EngineEvent | { kind: 'note'; text: string };

/** Whom the log speaks to and what it may tell (log.js). */
export interface LogContext {
  human: boolean;
  rules: boolean;
  secrets: boolean;
}

/** The fields that name a seat or a shell, each on some kinds of event only. */
export interface EventFields {
  by?: SeatId;
  target?: SeatId;
  seat?: SeatId;
  shell?: ShellKind;
}

export type SpentShell = ShellKind | 'unknown' | 'live inverted' | 'blank inverted';

/** The spent shells of one load. `inverted` says that the chamber is flipped now. */
export interface SpentShells extends Array<SpentShell> {
  inverted?: boolean;
}

/** The Dealer's last action. `adr` is set while the item its Adrenaline took is still to come. */
export interface DealerNote {
  last: string;
  why: string;
  adr: boolean;
}

/** How a reader knows a shell: it saw it, the counts settle it, or not at all. */
export type Knowing = 'seen' | 'deduced' | null;

/** The part of a Tube that says what a seat can tell. */
export type TubeCounts = Pick<Tube, 'live' | 'blank' | 'shells'>;

/** What the table shows: a round's View or a written position. */
export interface TableModel {
  info: string[];
  seats: Record<SeatId, TableSeat>;
  tube: Tube;
  toMove: SeatId | null;
  over: boolean;
  winner: SeatId | null;
}

export type TableSeat = Omit<Seat, 'hand'>;

/** A move as a button. `use` is the tray slot to pass to act(), `key` the key that presses it. */
export type MoveButton = Move & { use: number | null; key?: string };

/** What seat 1 holds up while it chooses a target. */
export type Selection =
  | { kind: 'gun'; slot?: undefined; token?: undefined }
  | { kind: 'slot'; slot: number; token: ItemToken };

/**
 * `data` is the data-* values of the element pressed or changed, `el` that
 * element: a button for a press, an input or a select for a change.
 */
export type TableAction = (act: string, data: DOMStringMap, el: HTMLElement, event: Event) => void;

/** The element the table is drawn in, with the handlers of the last render. */
export interface TableRoot extends HTMLElement {
  _onAction?: TableAction | null;
  _onKey?: ((event: KeyboardEvent) => void) | null;
}

/** The options of renderTable(), which describes them (table.js). */
export interface TableOptions {
  context: PageMode;
  names: Record<SeatId, string>;
  seenMark: Record<SeatId, string>;
  reveal: (shell: Shell) => { kind: ShellKind | null; by: SeatId[]; how: Knowing };
  inverted?: boolean;
  chance: { text: string | null; label: string } | null;
  dnote?: DealerNoteOptions | null;
  edit?: {
    restraint: Record<SeatId, '' | 'cuffed' | 'skipped'>;
    sawed: boolean;
    inverted: boolean;
    restraintUsed: boolean;
  };
  playSeat?: SeatId;
  slotEnabled?: (slot: number) => boolean;
  selected?: Selection | null;
  targets?: Record<SeatId, MoveButton[]>;
  stealSlots?: StealSlots;
  gunButton?: boolean;
  overlay?: {
    title: string;
    text: string;
    actions?: { act: string; label: string; primary?: boolean }[];
  } | null;
  spent?: SpentShells;
  legend?: string;
  note?: string;
  selectionBar?: string;
  onAction?: TableAction;
  onKey?: (event: KeyboardEvent) => void;
}

/** The Dealer's slots an Adrenaline can take from, by slot. */
export interface StealSlots {
  p1?: undefined;
  p2: Record<number, MoveButton>;
}

export interface DealerNoteOptions {
  last: string;
  why: string;
  showWhy: boolean;
}

/** The state of one round: the parts Watch and Play share. */
export interface RoundState {
  view: View | null;
  settings: RoundSettings | null;
  busy: boolean;
  /** The line shown while the round is replayed, or ''. */
  restoring: string;
  spent: SpentShells;
  /** The chamber is flipped now. */
  inv: boolean;
  dnote: DealerNote | null;
  /** The number of the newest round. An answer for an older one is dropped. */
  gen: number;
}

/** Called while a round is replayed, with the steps done and their number. */
export interface ReplayHooks {
  onRestore?: (done: number, total: number) => void;
}

/** A written position, as notation.js reads it. */
export interface Position {
  seats: [PositionSeat, PositionSeat];
  live: number;
  blank: number;
  turn: SeatId;
  cuffed: SeatId | null;
  skipped: SeatId | null;
  restraintUsed: boolean;
  sawed: boolean;
  inverted: boolean;
  flipped: boolean;
  known: Record<SeatId, ShellsSeen>;
  listCigs: boolean;
  load: string | null;
  tally: Record<SeatId, Tally>;
  /** For each seat, the tube sizes at which it used a Burner Phone. */
  phoned: Record<SeatId, number[]>;
  dealer: string | null;
}

export interface PositionSeat {
  charges: number;
  max: number;
  items: (ItemToken | null)[];
}

/** The shells a seat has seen, by offset. */
export type ShellsSeen = Partial<Record<number, ShellKind>>;

/** How far the game's count of each item stands from the tray. */
export type Tally = Partial<Record<ItemToken, number>>;
