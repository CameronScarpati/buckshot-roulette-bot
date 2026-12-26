// The module Emscripten builds from bridge.cpp. The page loads it from js/,
// where it is absent until a build is copied there, so its import is matched
// by this pattern and the built file is never read (tsconfig.json). The
// pattern matches any folder, so the path in the import is not checked.

declare module '*/engine.mjs' {
  /** The functions EMSCRIPTEN_BINDINGS names. Each returns JSON text. */
  export interface Engine {
    newRound(mode: string, seed: number, charges: number, seat: string): string;
    act(id: string, slot: number): string;
    advance(): string;
    rank(): string;
    advise(notation: string, opponent: string, reloads: number): string;
  }

  export default function createEngine(): Promise<Engine>;
}
