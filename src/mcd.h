#pragma once
#include <cstdint>
#include <string>
#include <vector>

// .mcd message databases (the game's ui text)
namespace mcd {

// name hash the game looks messages up by: crc32 of the lowercased name, top bit cleared
uint32_t NameHash(const char* name);

// name of the i-th added label: MGRRFIX_RES_00..
std::string LabelName(int i);

// a copy of the database with one single-line message per label appended, built from the glyphs
// of its 1920x1080 label (digits, x, brackets, colon, space). empty when anything is unexpected.
std::vector<uint8_t> AddLabels(const uint8_t* db, const std::vector<std::string>& labels);

} // namespace mcd
