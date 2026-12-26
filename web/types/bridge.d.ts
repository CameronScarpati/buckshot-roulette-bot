// The values that cross the bridge, as bridge.cpp writes them. README.md says
// what each field means; the comments here add only what it leaves out.

export type SeatId = 'p1' | 'p2';
export type ItemToken = 'mg' | 'beer' | 'cig' | 'cuff' | 'saw' | 'phone' | 'adr' | 'inv' | 'med';
export type ShellKind = 'live' | 'blank';
export type GameMode = 'don' | 'story1' | 'story2' | 'story3';
export type Opponent = 'dealer' | 'solver';

export interface View {
  mode: GameMode;
  stageLabel: string;
  seed: number;
  seats: [Seat, Seat];
  tube: Tube;
  toMove: SeatId | null;
  over: boolean;
  winner: SeatId | null;
  loadNumber: number;
  legal: Move[];
  notation: string;
}

export interface Seat {
  id: SeatId;
  name: string;
  charges: number;
  max: number;
  faded: number;
  items: (ItemToken | null)[];
  hand: ItemToken[];
  restraint: 'cuffed' | 'lost a turn' | null;
}

export interface Tube {
  live: number;
  blank: number;
  total: number;
  sawed: boolean;
  shells: Shell[];
}

export interface Shell {
  offset: number;
  known: ShellKind | null;
  knownBy: SeatId[];
}

export type Move = ShootMove | ItemMove;

export interface ShootMove {
  id: string;
  kind: 'shoot';
  label: string;
  target: SeatId;
  item?: undefined;
  slot?: undefined;
  from?: undefined;
}

export interface ItemMove {
  id: string;
  kind: 'item';
  label: string;
  item: ItemToken;
  slot: number;
  target?: SeatId;
  from?: SeatId;
}

export interface Step {
  events: EngineEvent[];
  view: View;
}

/** One entry of a Step's `events`, told apart by `kind`. */
export type EngineEvent = LoadEvent | ShotEvent | ItemEvent | LearnedEvent | RuleEvent | SkipEvent | OverEvent;

export interface LoadEvent {
  kind: 'load';
  live: number;
  blank: number;
  dealt: Record<SeatId, ItemToken[]>;
  first: SeatId;
  freed: SeatId[];
}

export interface ShotEvent {
  kind: 'shot';
  by: SeatId;
  target: SeatId;
  shell: ShellKind;
  damage: number;
}

export interface ItemEvent {
  kind: 'item';
  by: SeatId;
  item: ItemToken;
  target?: SeatId;
  text: string;
}

export interface LearnedEvent {
  kind: 'learned';
  by: SeatId;
  offset: number;
  shell: ShellKind;
  /** Set on every learned event: the other seat is not told of it, though it may know the shell already. */
  private: true;
}

export interface RuleEvent {
  kind: 'rule';
  /** Always the Dealer, the only seat that follows a script. */
  by: 'p2';
  text: string;
}

export interface SkipEvent {
  kind: 'skip';
  seat: SeatId;
}

export interface OverEvent {
  kind: 'over';
  /** bridge.cpp would write null for a round with no seat left standing. With two seats one always is. */
  winner: SeatId;
}

export interface Ranking {
  mover: SeatId;
  opponent: Opponent;
  refused: string | null;
  moves: RankedMove[];
  stopped: string | null;
  assumptions: string[];
}

export interface RankedMove {
  id: string;
  label: string;
  win: number;
  note: string | null;
}

/** A round's game and seed. `charges` is null where the seed or the stage sets them. */
export interface RoundSettings {
  mode: GameMode;
  seed: number;
  charges: number | null;
}

export interface RoundOptions extends RoundSettings {
  seat: 'human' | 'solver';
}

export interface AdviseOptions {
  opponent: Opponent;
  reloads: number;
}

/** What each call to the engine takes. */
export interface CallArguments {
  newRound: [options: RoundOptions];
  act: [moveId: string, slot: number | null];
  advance: [];
  rank: [];
  advise: [notation: string, options: AdviseOptions];
}

/** What each call to the engine resolves to. */
export interface Answers {
  newRound: View;
  act: Step;
  advance: Step;
  rank: Ranking;
  advise: Ranking;
}
