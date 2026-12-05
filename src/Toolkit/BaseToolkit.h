#ifndef BASETOOLKIT_H
#define BASETOOLKIT_H

#include <cstdint>
#include <list>
#include <string>
#include <vector>

namespace BaseToolkit
{

// get integer with unique id
uint64_t uniqueId();

// proposes a name that is not already in the list
std::string uniqueName(const std::string &basename, std::list<std::string> existingnames);

// get a transliteration to Latin of any string
std::string transliterate(const std::string &input);

// characters removed from names by validName: '/' separates OSC addresses,
// '#' and '*' are reserved by OSC, '~' separates nested names in OSC addresses (e.g. Bundle~Source)
#define NAME_RESERVED_CHARACTERS "!#$*%~/"

// get a valid name for sources or kinetics (OSC addressable):
// transliterated, without NAME_RESERVED_CHARACTERS. NB: spaces are kept
std::string validName(const std::string &input);

// replaces spaces by delim in a string
std::string unspace(const std::string &input, char delim = '_');

// get a string to display memory size with unit KB, MB, GB, TB
std::string byte_to_string(long b);

// get a string to display bit size with unit Kbit, MBit, Gbit, Tbit
std::string bits_to_string(long b);

// cut a string to display the right most N characters (e.g. /home/me/toto.mpg -> ...ome/me/toto.mpg)
std::string truncated(const std::string& str, int N);

// split a string into list of strings separated by delimitor (e.g. /home/me/toto.mpg -> {home, me, toto.mpg} )
std::list<std::string> splitted(const std::string& str, char delim);

// rebuilds a splitted string
std::string joinned(std::list<std::string> strlist, char separator = ' ');

// returns true if the string contains an integer
bool is_a_number(const std::string& str, int *val);
bool is_a_number(const std::string& str, uint64_t *val);

// returns true if the string contains a float value
bool is_a_value(const std::string& str, float *val);

// find common parts in a list of strings
std::string common_prefix(const std::list<std::string> &allStrings);
std::string common_suffix(const std::list<std::string> &allStrings);

// form a pattern "prefix*suffix" (e.g. file list)
std::string common_pattern(const std::list<std::string> &allStrings);

// form a pattern "prefix%03dsuffix" (e.g. numbered file list)
std::string common_numbered_pattern(const std::list<std::string> &allStrings, int *min, int *max);

// get all possible grid combinations for N elements
std::vector<std::pair<int, int>> getGridCombinations(int N);
std::vector<std::string> getGridCombinationDescriptions(int N);

}


#endif // BASETOOLKIT_H
