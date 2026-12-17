#pragma once

// Helipads: the AV landing pads found in the world sectors (tools/pads/pads.py,
// docs/design/landing-pads.md), loaded from helipads.tsv in the plugin folder.
//
// Positions are the deck the car rests on (not the car's centre). Read at plugin load; the pads of other mods' pad
// files join the list once the game has mounted its archives (ActivateExtra, before any game session), and the list is
// read-only afterwards, so queries need no locking.
//
// A pad file (pads/*.tsv in the plugin folder, docs/design/landing-pads.md "Pads from other mods") lists the pads a
// mod adds, one tab-separated line each, the first field saying what it is:
//   requires <resource path>                    the file counts only when the game has this resource (the mod's sector)
//   pad <helipads.tsv's fields>                 a landing pad, as a helipads.tsv line
//   solid <x> <y> <yaw> <halfX> <halfY> <bottom> <top>   a box the nav map lacks (the deck), as NavMap's SolidBox

#include "NavMap.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Navigation {

struct Helipad {
  std::string id;   // the pad prefab's global node id, or <sector>/<slot> for a painted marking
  std::string name; // empty unless named in tools/pads/helipads_overrides.json
  float x, y, z;    // deck centre, metres
  float yaw;        // degrees, from the pad prefab or its marking
  float radius;     // pad size, metres
  float clearance;  // free height above the deck, metres; +infinity for open sky
  int32_t number = 0; // painted on the deck and shown in the pin (tools/pads/pad_numbers.json); 0 = none
};

// One pad file, read and not yet used.
struct PadFile {
  std::string name; // the file's name, for the log
  std::vector<std::string> required;
  std::vector<Helipad> pads;
  std::vector<SolidBox> solids;
};

class Helipads {
public:
  static Helipads &Get();

  // The shipped list (helipads.tsv). Drops the pad files' pads already added.
  bool Load(const std::filesystem::path &aPath);
  // Reads every *.tsv in aDir as a pad file (none: no folder or no files); their pads join the list on ActivateExtra.
  // Returns the files read.
  size_t LoadExtra(const std::filesystem::path &aDir);
  // Adds the pads of every pad file whose required resources aExists finds (a pad whose id is already listed is
  // skipped), and returns those files' solids for the nav map. Once: the files are used up.
  std::vector<SolidBox> ActivateExtra(const std::function<bool(const std::string &)> &aExists);
  bool IsLoaded() const { return loaded; }

  const std::vector<Helipad> &All() const { return pads; }

  // Index of the pad nearest (x, y) within aMaxDistance metres (horizontal), or -1.
  int32_t Nearest(float aX, float aY, float aMaxDistance) const;
  // Indices of the pads within aRadius metres of (x, y) (horizontal), nearest first.
  std::vector<int32_t> InRange(float aX, float aY, float aRadius) const;

private:
  bool loaded = false;
  std::vector<Helipad> pads;
  std::vector<PadFile> extra;
};

} // namespace Navigation
