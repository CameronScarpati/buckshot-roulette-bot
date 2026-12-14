#pragma once

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <string>

namespace bsr {
namespace cli {

/// Read a whole number, refusing anything that is not all digits and anything
/// outside the range the caller can use. The standard shortcuts for this are
/// undefined out of range and cannot report a bad string at all, so a mistyped
/// option used to be silently replaced by whatever it wrapped to.
inline bool parseWholeNumber(const std::string& text, long low, long high, long* out) {
  if (text.empty() || text.size() > 18) return false;
  for (char c : text) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  errno = 0;
  char* end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (errno != 0 || end == text.c_str() || *end != '\0') return false;
  if (value < low || value > high) return false;
  *out = value;
  return true;
}

/// The same for a range wider than a `long` holds on every platform.
inline bool parseWholeNumber(const std::string& text, long long low, long long high,
                             long long* out) {
  if (text.empty() || text.size() > 18) return false;
  for (char c : text) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  errno = 0;
  char* end = nullptr;
  const long long value = std::strtoll(text.c_str(), &end, 10);
  if (errno != 0 || end == text.c_str() || *end != '\0') return false;
  if (value < low || value > high) return false;
  *out = value;
  return true;
}

/// A word that names one copy of an item, as `#2` names the second copy of its
/// type counting from the front of the hand. Returns the copy counted from
/// zero. A hand holds at most 8 items, so a copy past the eighth is refused.
inline bool parseCopySelector(const std::string& text, int* ordinal) {
  if (text.size() < 2 || text[0] != '#') return false;
  long value = 0;
  if (!parseWholeNumber(text.substr(1), 1, 8, &value)) return false;
  *ordinal = static_cast<int>(value) - 1;
  return true;
}

/// The value that follows a flag. Fails when the flag is last on the line or is
/// followed by another flag, rather than quietly swallowing it. A minus sign
/// followed by a digit is a value, so that a negative number reaches the range
/// check and is refused there with the range in the message.
inline bool nextValue(int argc, char** argv, int* index, const std::string& flag,
                      std::string* out) {
  const char* next = *index + 1 < argc ? argv[*index + 1] : nullptr;
  const bool negative =
      next != nullptr && next[0] == '-' && std::isdigit(static_cast<unsigned char>(next[1])) != 0;
  if (next == nullptr || (next[0] == '-' && !negative)) {
    std::cerr << flag << " needs a value\n";
    return false;
  }
  ++*index;
  *out = argv[*index];
  return true;
}

/// A seat named the way every command names one: p1, p2, and so on, counting
/// from one, or self and me for the seat to move. Returns the seat's index,
/// counting from zero. The digits are checked before the range is, so a number
/// too large for an int is refused rather than wrapped into a seat that is
/// really at the table.
inline bool parseSeatToken(const std::string& text, int playerCount, int currentSeat, int* seat) {
  if (text == "self" || text == "me") {
    *seat = currentSeat;
    return true;
  }
  if (text.size() >= 2 && (text[0] == 'p' || text[0] == 'P')) {
    long value = 0;
    if (parseWholeNumber(text.substr(1), 1, playerCount, &value)) {
      *seat = static_cast<int>(value) - 1;
      return true;
    }
  }
  return false;
}

/// A flag whose value is a whole number in a stated range.
inline bool nextNumber(int argc, char** argv, int* index, const std::string& flag, long low,
                       long high, long* out) {
  std::string text;
  if (!nextValue(argc, argv, index, flag, &text)) return false;
  if (!parseWholeNumber(text, low, high, out)) {
    std::cerr << flag << " takes a number between " << low << " and " << high << ", not " << text
              << "\n";
    return false;
  }
  return true;
}

/// The same for a range wider than a `long` holds on every platform.
inline bool nextNumber(int argc, char** argv, int* index, const std::string& flag, long long low,
                       long long high, long long* out) {
  std::string text;
  if (!nextValue(argc, argv, index, flag, &text)) return false;
  if (!parseWholeNumber(text, low, high, out)) {
    std::cerr << flag << " takes a number between " << low << " and " << high << ", not " << text
              << "\n";
    return false;
  }
  return true;
}

/// The value of --reloads: a number from 0 to 6, or auto, which deepens one
/// reload at a time up to 6 and stops once the best move holds.
inline bool nextReloads(int argc, char** argv, int* index, const std::string& flag, int* budget,
                        bool* deepen) {
  std::string text;
  if (!nextValue(argc, argv, index, flag, &text)) return false;
  if (text == "auto") {
    *budget = 6;
    *deepen = true;
    return true;
  }
  long value = 0;
  if (!parseWholeNumber(text, 0L, 6L, &value)) {
    std::cerr << flag << " takes a number between 0 and 6, or auto, not " << text << "\n";
    return false;
  }
  *budget = static_cast<int>(value);
  *deepen = false;
  return true;
}

/// The value of --deals: 0 for the one fixed spread, or how many random deals
/// to average over at every load, 1 to 64.
inline bool nextDeals(int argc, char** argv, int* index, const std::string& flag, int* samples) {
  long value = 0;
  if (!nextNumber(argc, argv, index, flag, 0L, 64L, &value)) return false;
  *samples = static_cast<int>(value);
  return true;
}

}  // namespace cli
}  // namespace bsr
