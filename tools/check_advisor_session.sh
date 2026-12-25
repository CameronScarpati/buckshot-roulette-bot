#!/usr/bin/env bash
# Narrated sessions piped into the advisor, each held to the exact position it
# must print afterwards: fresh loads, which copy of an item leaves a hand, steals
# in both directions, phone reads nobody else heard, the shells a phone can
# name, medicine that heals nothing, turn and restraint edits, and the dealer's
# memory part-way through its turn.
#
#     tools/check_advisor_session.sh [path-to-build-directory]
#
# A line given as ~text only has to appear somewhere in the output; every other
# line has to appear as a whole line. The first session that falls short prints
# what the advisor said, and the script exits 1 once every session has run.

set -euo pipefail

BUILD=${1:-build}
ADVISOR="$BUILD/advisor"

if [ ! -x "$ADVISOR" ]; then
  echo "no advisor in $BUILD; build first" >&2
  exit 2
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0

# session NAME "ARGUMENTS" "INPUT" LINE...
session() {
  local name=$1 arguments=$2 input=$3
  shift 3
  local out="$work/out"
  # The arguments are split on spaces on purpose; none of them holds one.
  # shellcheck disable=SC2086
  printf '%b' "$input" | "$ADVISOR" $arguments > "$out" 2>&1 || true
  local line
  for line in "$@"; do
    if [ "${line:0:1}" = "~" ]; then
      grep -Fq -- "${line:1}" "$out" && continue
    else
      grep -Fxq -- "$line" "$out" && continue
    fi
    echo "FAIL $name: expected the line" >&2
    echo "  $line" >&2
    echo "in:" >&2
    sed 's/^/  | /' "$out" >&2
    failures=$((failures + 1))
    return 0
  done
  echo "ok   $name"
}

# answer NAME "POSITION" "ARGUMENTS" LINE...: one written position, no session.
answer() {
  local name=$1 position=$2 arguments=$3
  shift 3
  local out="$work/out"
  # shellcheck disable=SC2086
  "$ADVISOR" --position "$position" $arguments > "$out" 2>&1 || true
  local line
  for line in "$@"; do
    grep -Fq -- "$line" "$out" && continue
    echo "FAIL $name: expected" >&2
    echo "  $line" >&2
    echo "in:" >&2
    sed 's/^/  | /' "$out" >&2
    failures=$((failures + 1))
    return 0
  done
  echo "ok   $name"
}

PLAIN="--reloads 0"
DEALER="--reloads 0 --opponent dealer"
STORY="--reloads 0 --opponent dealer --mode story2"

# A fresh load: p1 moves first, cuffs go, a sawed barrel stays, and the stale
# item list stays while phone reads go.
session "a load after a shot hands p1 the turn" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=1L0B turn=p1\nshot p2 live\nload 1L1B\nstate\n" \
  "p1=2/2 p2=1/2 tube=1L1B turn=p1" "p1 is to move."
session "a load clears cuffs and the restraint used this turn" "$PLAIN" \
  "set p1=2/2[cuff,cuff,beer] p2=2/2 tube=1L0B turn=p1\nuse cuff p2\neject live\nload 1L1B\nstate\nadvise\n" \
  "p1=2/2[cuff] p2=2/2 tube=1L1B turn=p1" "~use Handcuffs on p2"
session "a barrel sawed before a Beer emptied the tube stays sawed" "$PLAIN" \
  "set p1=2/2[saw,beer] p2=2/2 tube=1L0B turn=p1\nuse saw\neject live\nload 1L1B\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p1 sawed"
session "a load after the dealer's blank hands p1 the turn" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=0L1B turn=p2\nshot self blank\nload 1L1B\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p1"
session "a load keeps the stale list and drops phone reads" "$PLAIN" \
  "set p1=2/2[cig] p2=2/2 tube=0L1B turn=p1 listcigs phoned=p2@3\nshot self blank\nload 1L1B\nstate\n" \
  "p1=2/2[cig] p2=2/2 tube=1L1B turn=p1 listcigs"
session "a load counts on from a known load number" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=0L1B turn=p1 load=3\nshot self blank\nload 1L1B\nstate\nshot self blank\nshot self live\nload 2L3B\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p1 load=4" \
  "p1=1/2 p2=2/2 tube=2L3B turn=p1 load=5:2L3B:4"
session "a load with no load number given counts nothing" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=0L1B turn=p1\nshot self blank\nload 1L1B\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p1"

# Which copy leaves a hand.
session "give appends and take removes the copy named" "$PLAIN" \
  "set p1=2/2[beer,mg] p2=2/2 tube=1L1B turn=p1\ngive p1 beer\nstate\nboard\ntake p1 beer #2\nstate\n" \
  "p1=2/2[beer,mg,beer] p2=2/2 tube=1L1B turn=p1" \
  "~items: Beer #1, Magnifying Glass, Beer #2" \
  "p1=2/2[beer,mg] p2=2/2 tube=1L1B turn=p1"
session "take without a copy removes the first" "$PLAIN" \
  "set p1=2/2[beer,mg,beer] p2=2/2 tube=1L1B turn=p1\ntake p1 beer\nstate\n" \
  "p1=2/2[mg,beer] p2=2/2 tube=1L1B turn=p1"
session "give stops at eight items and takes no copy" "$PLAIN" \
  "set p1=2/2[mg,mg,mg,mg,mg,mg,mg,mg] p2=2/2 tube=1L1B turn=p1\ngive p1 beer\ngive p1 mg #2\n" \
  "a seat holds at most 8 items" \
  "give adds the item at the end of the hand, so it takes no copy number."
session "a Beer names its copy" "$PLAIN" \
  "set p1=2/2[beer,mg,beer] p2=2/2 tube=1L2B turn=p1\neject blank #2\nstate\n" \
  "p1=2/2[beer,mg] p2=2/2 tube=1L1B turn=p1"
session "an Adrenaline used alone takes nothing" "$PLAIN" \
  "set p1=2/2[adr,adr] p2=2/2 tube=1L1B turn=p1\nuse adr\nstate\n" \
  "p1=2/2[adr] p2=2/2 tube=1L1B turn=p1"
session "a steal names the victim's copy" "$PLAIN" \
  "set p1=1/2[adr] p2=2/2[cig,mg,cig] tube=1L1B turn=p1\nuse adr p2 cig #2\nstate\n" \
  "p1=2/2 p2=2/2[cig,mg] tube=1L1B turn=p1 tally=p1:cig-1"
session "the dealer steals p1's second glass" "$DEALER" \
  "set p1=2/2[mg,beer,mg] p2=2/2[adr] tube=2L2B turn=p2\nuse adr p1 mg unseen #2\nstate\n" \
  "p1=2/2[mg,beer] p2=2/2 tube=2L2B turn=p2 known=p2:0L tally=p1:mg+1 tally=p2:mg-1,adr+1 dealer=seen"
session "the dealer steals p1's phone" "$DEALER" \
  "set p1=2/2[phone] p2=2/2[adr] tube=2L2B turn=p2\nuse adr p1 phone unseen\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L2B turn=p2 tally=p1:phone+1 tally=p2:phone-1,adr+1 phoned=p2@4"

# Another seat's phone.
session "another seat's phone is recorded unseen" "$PLAIN" \
  "set p1=2/2 p2=2/2[phone,phone] tube=2L3B turn=p2\nphone unseen\nstate\nphone 3 unseen\nphone 3 live\n" \
  "p1=2/2 p2=2/2[phone] tube=2L3B turn=p2 phoned=p2@5" \
  "the game never shows which shell another seat's phone named; type phone unseen"
session "a seat makes at most eight phone reads in one load" "$PLAIN" \
  "set p1=2/2 p2=2/2[phone] tube=2L3B turn=p2 phoned=p2@8,8,8,8,8,8,8,8\nphone unseen\n" \
  "a seat makes at most 8 phone reads in one load"

# The player's phone moves a pick of the eighth shell to the seventh, so with
# eight loaded it names shells 2 to 7; the dealer's names any of 2 to 8
# (BurnerPhone.gd 13-15, DealerIntelligence.gd 187-194).
session "the player's phone never names shell 8 of 8" "$PLAIN" \
  "set p1=2/2[phone] p2=2/2 tube=4L4B turn=p1\nphone 8 live\nstate\nphone 7 live\nstate\n" \
  "This phone never names shell 8 when 8 shells are loaded: it names shells 2 to 7." \
  "p1=2/2[phone] p2=2/2 tube=4L4B turn=p1" \
  "p1=2/2 p2=2/2 tube=4L4B turn=p1 known=p1:6L"
session "the dealer's phone can name shell 8 of 8" "$PLAIN --seat 2" \
  "set p1=2/2 p2=2/2[phone] tube=4L4B turn=p2\nphone 8 live\nstate\n" \
  "p1=2/2 p2=2/2 tube=4L4B turn=p2 known=p2:7L"

# With one shell left a phone names nothing (BurnerPhone.gd 13, 32), so any
# seat's use is recorded with no result, and an example names a shell that
# can still be there.
session "a phone on the last shell names nothing" "$PLAIN" \
  "set p1=2/2[phone,phone] p2=2/2 tube=1L0B turn=p1\nphone 2 live\nphone\nstate\nphone unseen\nstate\n" \
  "With one shell left a burner phone names nothing, so type phone on its own." \
  "p1=2/2[phone] p2=2/2 tube=1L0B turn=p1" \
  "p1=2/2 p2=2/2 tube=1L0B turn=p1"
session "another seat's phone on the last shell" "$PLAIN" \
  "set p1=2/2 p2=2/2[phone] tube=1L0B turn=p2\nphone\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L0B turn=p2"
session "with two shells left the example names shell 2" "$PLAIN" \
  "set p1=2/2[phone] p2=2/2 tube=1L1B turn=p1\nphone\nphone unseen\n" \
  "~as in phone 2 blank, or phone unseen for another seat's phone." \
  "You heard what your own phone said, so say which, as in phone 2 live."

# The dealer's script uses a phone, its own or a stolen one, only with more
# than two shells in the tube (DealerIntelligence.gd 187). The solver's p2 is
# not held to that.
session "the dealer never uses a phone on two shells" "$DEALER" \
  "set p1=2/2[phone] p2=2/2[phone,adr] tube=1L1B turn=p2\nphone unseen\nuse adr p1 phone unseen\nstate\n" \
  "The dealer uses a burner phone only with more than two shells in the tube." \
  "p1=2/2[phone] p2=2/2[phone,adr] tube=1L1B turn=p2"
session "the solver's p2 may use a phone on two shells" "$PLAIN" \
  "set p1=2/2 p2=2/2[phone] tube=1L1B turn=p2\nphone unseen\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p2 phoned=p2@2"
answer "a dealer read on two shells cannot happen" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p2 phoned=p2@2" "$DEALER" \
  "Not solved: phoned=p2@2 cannot happen: the dealer uses a burner phone only with more than two shells in the tube"

# Expired Medicine that works heals nothing at full charges or in the faded
# band, and a failure always costs a charge (MedicineManager.gd 17-38,
# HealthCounter.gd 141-153), so the two outcomes stay apart there too.
session "medicine at full charges" "$PLAIN" \
  "set p1=4/4[med] p2=4/4 tube=1L1B turn=p1\nuse med ok\nstate\nset p1=4/4[med] p2=4/4 tube=1L1B turn=p1\nuse med bad\nstate\n" \
  "p1=4/4 p2=4/4 tube=1L1B turn=p1" \
  "p1=3/4 p2=4/4 tube=1L1B turn=p1"
session "medicine in the faded band" "--reloads 0 --opponent dealer --mode story3" \
  "set p1=1/5[med] p2=4/5 tube=1L1B turn=p1\nuse med ok\nstate\nset p1=1/5[med] p2=4/5 tube=1L1B turn=p1\nuse med bad\nstate\n" \
  "p1=1/5 p2=4/5 tube=1L1B turn=p1" \
  "p1=0/5 p2=4/5 tube=1L1B turn=p1"
session "stolen medicine at full charges" "$PLAIN" \
  "set p1=4/4[adr] p2=3/4[med] tube=1L1B turn=p1\nuse adr p2 med ok\nstate\n" \
  "p1=4/4 p2=3/4 tube=1L1B turn=p1 tally=p1:med-1"

# A seat handed the turn has its lost turn behind it, and a seat marked as
# restrained is still waiting to lose a turn, so it has not lost one.
session "handing the turn to a seat that lost one" "$PLAIN" \
  "set p1=2/2 p2=2/2[cuff] tube=1L2B turn=p2 skipped=p1\nturn p1\nstate\n" \
  "p1=2/2 p2=2/2[cuff] tube=1L2B turn=p1"
session "restraining a seat that lost a turn" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=1L2B turn=p1 skipped=p2\ncuff p2\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L2B turn=p1 cuffed=p2"

# The dealer's memory part-way through its turn.
session "a glass then a Beer on a blank leaves the endless dealer aiming at itself" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,beer] tube=2L2B turn=p2\nmg blank\nstate\neject blank\nstate\n" \
  "p1=2/2 p2=2/2[beer] tube=2L2B turn=p2 known=p2:0B dealer=seen" \
  "p1=2/2 p2=2/2 tube=2L1B turn=p2 dealer=aim:self"
session "the story dealer keeps believing in a blank" "$STORY" \
  "set p1=2/2 p2=2/2[mg,beer] tube=2L2B turn=p2\nmg blank\neject blank\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L1B turn=p2 dealer=believes:B"
session "a Beer on a chamber the counts gave away" "$DEALER" \
  "set p1=2/2 p2=2/2[beer] tube=0L2B turn=p2\neject blank\nstate\n" \
  "p1=2/2 p2=2/2 tube=0L1B turn=p2 dealer=aim:self"
session "a Beer on a chamber the counts did not give away" "$DEALER" \
  "set p1=2/2 p2=2/2[beer] tube=1L2B turn=p2\neject blank\nstate\n" \
  "p1=2/2 p2=2/2 tube=1L1B turn=p2"
session "a Beer after the dealer's own phone reads" "$DEALER" \
  "set p1=2/2 p2=2/2[beer] tube=1L3B turn=p2 phoned=p2@4\neject blank\nstate\n" \
  "The dealer may have worked out that shell from its phone reads; its memory after the Beer is taken as fresh." \
  "p1=2/2 p2=2/2 tube=1L2B turn=p2 phoned=p2@4"
session "the saw coin aims at p1" "$DEALER" \
  "set p1=2/2 p2=2/2[saw,cig] tube=2L2B turn=p2\nuse saw\nstate\nshot p1 blank\nstate\n" \
  "p1=2/2 p2=2/2[cig] tube=2L2B turn=p2 sawed dealer=aim:p1" \
  "p1=2/2 p2=2/2[cig] tube=2L1B turn=p1"
# The dealer saws only a chamber it knows is live (DealerIntelligence.gd 181),
# so its saw after its own glass shows p1 the chamber too.
session "a saw on a live chamber the dealer saw keeps what it saw" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,saw] tube=2L2B turn=p2\nmg live\nuse saw\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L2B turn=p2 sawed known=p1:0L known=p2:0L dealer=seen"
session "a saw after an unseen glass leaves p1 nothing" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,saw] tube=2L2B turn=p2\nmg unseen\nuse saw\nadvise\n" \
  "~Your chance of being the last player standing: 0.0000"
session "a saw after an unseen glass at one charge leaves p1 nothing" "$DEALER" \
  "set p1=1/2 p2=2/2[mg,saw] tube=1L2B turn=p2\nmg unseen\nuse saw\nadvise\n" \
  "~Your chance of being the last player standing: 0.0000"
session "the dealer never saws a chamber it believes blank" "$STORY" \
  "set p1=2/2 p2=2/2[mg,beer,saw] tube=2L2B turn=p2\nmg blank\neject blank\nuse saw\nstate\n" \
  "The dealer saws only a chamber it takes to be live, and it takes this one to be blank." \
  "p1=2/2 p2=2/2[saw] tube=2L1B turn=p2 dealer=believes:B"
session "medicine is remembered for the rest of the turn" "$DEALER" \
  "set p1=4/4 p2=2/4[med] tube=2L2B turn=p2\nuse med ok\nstate\n" \
  "p1=4/4 p2=4/4 tube=2L2B turn=p2 dealer=med"
# The dealer's Inverter writes a live shell into a chamber it knows is blank
# (DealerIntelligence.gd 195-201), and p1 sees it used, so every seat knows
# the chamber is live and the counts move by one blank to live.
session "the dealer's Inverter turns a blank it saw live" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,inv] tube=2L2B turn=p2\nmg blank\nuse inv\nstate\nshot p1 live\nstate\n" \
  "p1=2/2 p2=2/2 tube=3L1B turn=p2 known=p1:0L known=p2:0L dealer=seen" \
  "p1=1/2 p2=2/2 tube=2L1B turn=p1"
session "the dealer's Inverter shows p1 a live chamber" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,inv] tube=2L2B turn=p2\nmg unseen\nuse inv\nadvise\n" \
  "~Your chance of being the last player standing: 0.3333"
session "the dealer's Inverter after a glass p1 did not see" "$DEALER" \
  "set p1=2/2 p2=2/2[mg,inv] tube=1L2B turn=p2\nmg unseen\nuse inv\nstate\nadvise\n" \
  "p1=2/2 p2=2/2 tube=2L1B turn=p2 known=p1:0L known=p2:0L dealer=seen" \
  "~Your chance of being the last player standing: 0.2500"
# The counts alone tell p1 the chamber is blank, so the Inverter changes
# nothing p1 could not foresee.
session "a dealer Inverter the counts foretold keeps the value" "$DEALER" \
  "set p1=2/2 p2=2/2[inv] tube=0L3B turn=p2\nadvise\nuse inv\nstate\nadvise\n" \
  "p1=2/2 p2=2/2 tube=1L2B turn=p2 known=p1:0L known=p2:0L dealer=seen" \
  "~Your chance of being the last player standing: 0.3333"
session "p1 flips the live chamber the dealer's Inverter wrote" "$DEALER" \
  "set p1=2/2[inv] p2=2/2[mg,inv] tube=2L2B turn=p2\nmg blank\nuse inv\nturn p1\nuse inv\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L2B turn=p1 flipped known=p1:0B known=p2:0B"
# The story rules keep a blank the dealer saw before its Beer, so it can
# invert a chamber it never looked at; a live one stays live.
session "the dealer's Inverter keeps a live chamber it believed blank" "$STORY" \
  "set p1=2/2 p2=2/2[mg,beer,inv] tube=2L2B turn=p2 known=p1:1L\nmg blank\neject blank\nuse inv\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L1B turn=p2 known=p1:0L known=p2:0L dealer=seen"
# The model line names the charges of the round on the table.
session "the model line names a round of two charges" "$PLAIN" \
  "set p1=2/2 p2=2/2 tube=1L1B turn=p1\nadvise\nrule item-limit 5\n" \
  "~Model: double or nothing, 2 charges" "~double or nothing, 2 charges, 2 to 5 items"
session "undo brings back the charges of the round before" "$PLAIN" \
  "set p1=4/4 p2=4/4 tube=1L1B turn=p1\nset p1=2/2 p2=2/2 tube=1L1B turn=p1\nadvise\nundo\nadvise\n" \
  "~Model: double or nothing, 2 charges" "~Model: double or nothing, 4 charges"

# An inversion typed by hand moves the memory of a chamber the dealer knew.
session "a flip the dealer can follow turns its memory" "$PLAIN --seat 2" \
  "set p1=2/2 p2=2/2[beer] tube=2L2B turn=p2 known=p2:0B dealer=seen,med\ninvert\nstate\n" \
  "p1=2/2 p2=2/2[beer] tube=3L1B turn=p2 flipped known=p2:0L dealer=seen,med"
session "a flip the dealer cannot follow leaves only its medicine" "$DEALER" \
  "set p1=2/2 p2=2/3[mg,med] tube=2L2B turn=p2\nuse med ok\nmg unseen\ninvert\nstate\nadvise\n" \
  "p1=2/2 p2=3/3 tube=2L2B turn=p2 inverted dealer=med" \
  "~Your chance of being the last player standing"
session "a flip of a chamber p1 knows too turns the dealer's memory" "$DEALER" \
  "set p1=2/2 p2=2/2 tube=2L2B turn=p2 known=p1:0L known=p2:0L dealer=seen\ninvert\nstate\nadvise\n" \
  "p1=2/2 p2=2/2 tube=1L3B turn=p2 flipped known=p1:0B known=p2:0B dealer=seen" \
  "~Your chance of being the last player standing"
session "a flip leaves a belief left by a Beer" "$PLAIN --seat 2 --mode story2" \
  "set p1=2/2 p2=2/2 tube=2L2B turn=p2 known=p2:0B dealer=believes:B\nstate\ninvert\nstate\n" \
  "p1=2/2 p2=2/2 tube=2L2B turn=p2 known=p2:0B dealer=believes:B" \
  "p1=2/2 p2=2/2 tube=3L1B turn=p2 flipped known=p2:0L dealer=believes:B"
session "an Inverter on a chamber nobody saw is refused" "$STORY" \
  "set p1=2/2 p2=2/2[mg,beer,inv] tube=2L2B turn=p2\nmg blank\neject blank\nuse inv\nstate\n" \
  "~The advisor cannot follow that." \
  "p1=2/2 p2=2/2[inv] tube=2L1B turn=p2 dealer=believes:B"
session "the dealer's pass writes the stale list" "$DEALER" \
  "set p1=2/3[cig] p2=2/3[adr,mg] tube=2L2B turn=p2\nmg unseen\nstate\nuse adr p1 cig\nstate\n" \
  "p1=2/3[cig] p2=2/3[adr] tube=2L2B turn=p2 known=p2:0L listcigs dealer=seen" \
  "p1=2/3 p2=3/3 tube=2L2B turn=p2 known=p2:0L tally=p1:cig+1 tally=p2:cig-1,adr+1 dealer=seen"

# Written positions.
answer "a written memory is taken as the turn under way" \
  "p1=2/2 p2=2/2 tube=2L2B turn=p2 dealer=aim:self" "$DEALER" \
  "Its turn is taken to be under way, with dealer=aim:self."
answer "a chamber flipped after a seat saw it is named on the board" \
  "p1=2/2 p2=2/2 tube=1L2B turn=p1 flipped known=p2:0L" "$PLAIN" \
  "  the chamber was inverted after a seat saw it; the tube counts it as it now fires"
session "a flip told to a session is named on the board" "$PLAIN" \
  "set p1=2/2[inv] p2=2/2 tube=2L2B turn=p1 known=p1:0L\nuse inv\nboard\n" \
  "  the chamber was inverted after a seat saw it; the tube counts it as it now fires"
answer "an inverted chamber is not a sign of the dealer's turn" \
  "p1=2/2 p2=2/2 tube=1L2B turn=p2 inverted" "$DEALER" \
  "Its turn is taken to start here."
answer "a sawed barrel asks for the dealer's memory" \
  "p1=2/2 p2=2/2 tube=1L2B turn=p2 sawed" "$DEALER" \
  "looks like the middle of a dealer turn" "dealer=aim:p1"
answer "a node limit stops the search and says so" \
  "p1=1/1[mg,beer] p2=1/1[beer] tube=2L2B turn=p1" "$PLAIN --node-limit 1" \
  "stopped at the node limit; values may be wrong"
answer "the JSON answer reports the node limit" \
  "p1=1/1[mg,beer] p2=1/1[beer] tube=2L2B turn=p1" "$PLAIN --node-limit 1 --json" \
  '"truncated": true, "budgetReached": false, "nodeLimitHit": true, '

if [ "$failures" -gt 0 ]; then
  echo "$failures session(s) printed something else" >&2
  exit 1
fi
