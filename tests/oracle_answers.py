#!/usr/bin/env python3
"""Answer many positions with the independent solver in tools/oracle.

    python3 -B tests/oracle_answers.py tools/oracle <questions >answers

Each question is one line, "mode|opponent|reloads|items|floor|seat|position",
and gets one line back: the value, then every move with its value, separated by
"|". The oracle's notation has no `tally=` or `load=` token, so both are read
here and handed to it as the state they describe.
"""

import re
import sys

sys.path.insert(0, sys.argv[1])
import oracle

TALLY = re.compile(r" tally=p(\d+):(\S+)")
GAP = re.compile(r"([a-z]+)([+-]\d+)")
LOAD = re.compile(r" load=(\d)(?::(\d+)L(\d+)B:(\d+))?")


def answer(line: str) -> str:
    mode, opponent, reloads, items, floor, seat, text = line.split("|")
    gaps = [
        (int(owner) - 1, oracle.ITEM_TOKENS[token], int(by))
        for owner, listed in TALLY.findall(text)
        for token, by in GAP.findall(listed)
    ]
    load = LOAD.search(text)
    text = LOAD.sub("", TALLY.sub("", text))
    position = oracle.parse_position(text, int(reloads))
    position = position._replace(state=position.state._replace(gaps=tuple(sorted(gaps))))
    solver = oracle.Solver(int(seat) - 1, mode, opponent, int(items))
    if load and load.group(2):
        # Every load after the fifth repeats its shells and its item count.
        solver.loads = [((int(load.group(2)), int(load.group(3))), 1.0)]
        solver.per_load = int(load.group(4))
    with oracle.heal_floor(int(floor)):
        value, rows = 0.0, {}  # type: float, dict[str, float]
        starts, _, _ = oracle.root_starts(position, int(seat) - 1, mode, opponent)
        for weight, start, memory in starts:
            worth, moves, _ = solver.analyze(start, memory)
            value += weight * worth
            for move, each in moves:
                rows[move] = rows.get(move, 0.0) + weight * each
    if rows and starts[0][1].turn == int(seat) - 1:
        value = max(rows.values())
    return "|".join([repr(value)] + [f"{move}={each!r}" for move, each in rows.items()])


for question in sys.stdin:
    print(answer(question.rstrip("\n")))
