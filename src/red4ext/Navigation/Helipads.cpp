#include "Helipads.hpp"
#include "World.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <spdlog/spdlog.h>
#include <sstream>

namespace Navigation {

namespace {
// Fields of one line: id, x, y, z, yaw, radius, clearance ("inf" = open sky), name (may be empty), number
// (may be missing).
std::vector<std::string> Fields(const std::string &aLine) {
  std::vector<std::string> fields;
  std::stringstream stream(aLine);
  std::string field;
  while (std::getline(stream, field, '\t')) {
    fields.push_back(field);
  }
  return fields;
}

bool ParseFields(const std::vector<std::string> &fields, Helipad &aOut) {
  if (fields.size() < 7) {
    return false;
  }
  try {
    aOut.id = fields[0];
    aOut.x = std::stof(fields[1]);
    aOut.y = std::stof(fields[2]);
    aOut.z = std::stof(fields[3]);
    aOut.yaw = std::stof(fields[4]);
    aOut.radius = std::stof(fields[5]);
    aOut.clearance = fields[6] == "inf" ? std::numeric_limits<float>::infinity() : std::stof(fields[6]);
    aOut.name = fields.size() > 7 ? fields[7] : "";
    aOut.number = fields.size() > 8 && !fields[8].empty() ? std::stoi(fields[8]) : 0;
  } catch (const std::exception &) {
    return false;
  }
  return !aOut.id.empty();
}

bool ParseLine(const std::string &aLine, Helipad &aOut) { return ParseFields(Fields(aLine), aOut); }

// A pad file's solid line, less its kind: x, y, yaw, halfX, halfY, bottom, top.
bool ParseSolid(const std::vector<std::string> &aFields, SolidBox &aOut) {
  if (aFields.size() < 7) {
    return false;
  }
  try {
    aOut = {std::stof(aFields[0]), std::stof(aFields[1]), std::stof(aFields[2]), std::stof(aFields[3]),
            std::stof(aFields[4]), std::stof(aFields[5]), std::stof(aFields[6])};
  } catch (const std::exception &) {
    return false;
  }
  return aOut.halfX > 0.0f && aOut.halfY > 0.0f && aOut.top > aOut.bottom;
}

bool ReadPadFile(const std::filesystem::path &aPath, PadFile &aOut) {
  std::ifstream in(aPath);
  if (!in) {
    return false;
  }
  aOut.name = aPath.filename().string();
  std::string line;
  int lineNumber = 0;
  while (std::getline(in, line)) {
    ++lineNumber;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    auto fields = Fields(line);
    const std::string kind = fields.front();
    fields.erase(fields.begin());
    bool read = false;
    if (kind == "requires" && !fields.empty() && !fields[0].empty()) {
      aOut.required.push_back(fields[0]);
      read = true;
    } else if (kind == "pad") {
      Helipad pad;
      read = ParseFields(fields, pad);
      if (read) {
        aOut.pads.push_back(std::move(pad));
      }
    } else if (kind == "solid") {
      SolidBox box;
      read = ParseSolid(fields, box);
      if (read) {
        aOut.solids.push_back(box);
      }
    }
    if (!read) {
      spdlog::warn("[Helipads] {}:{}: cannot read the line, skipped", aOut.name, lineNumber);
    }
  }
  return true;
}
} // namespace

Helipads &Helipads::Get() {
  static Helipads instance;
  return instance;
}

bool Helipads::Load(const std::filesystem::path &aPath) {
  loaded = false;
  pads.clear();
  std::ifstream in(aPath);
  if (!in) {
    spdlog::warn("[Helipads] {} not found, no landing pads", aPath.string());
    return false;
  }
  std::string line;
  int lineNumber = 0;
  while (std::getline(in, line)) {
    ++lineNumber;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    Helipad pad;
    if (ParseLine(line, pad)) {
      pads.push_back(std::move(pad));
    } else {
      spdlog::warn("[Helipads] {}:{}: cannot read the line, skipped", aPath.filename().string(), lineNumber);
    }
  }
  loaded = true;
  spdlog::info("[Helipads] loaded {} landing pads from {}", pads.size(), aPath.filename().string());
  return true;
}

int32_t Helipads::Nearest(float aX, float aY, float aMaxDistance) const { return NearestPad(pads, aX, aY, aMaxDistance); }

size_t Helipads::LoadExtra(const std::filesystem::path &aDir) {
  extra.clear();
  std::error_code error;
  if (!std::filesystem::is_directory(aDir, error)) {
    return 0;
  }
  std::vector<std::filesystem::path> files;
  for (const auto &entry : std::filesystem::directory_iterator(aDir, error)) {
    if (entry.is_regular_file(error) && entry.path().extension() == ".tsv") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end()); // the same order on every machine
  for (const auto &path : files) {
    PadFile file;
    if (ReadPadFile(path, file)) {
      spdlog::info("[Helipads] pad file {}: {} pads, {} solids, {} required resources", file.name, file.pads.size(),
                   file.solids.size(), file.required.size());
      extra.push_back(std::move(file));
    }
  }
  return extra.size();
}

std::vector<SolidBox> Helipads::ActivateExtra(const std::function<bool(const std::string &)> &aExists) {
  std::vector<SolidBox> solids;
  for (auto &file : extra) {
    const auto missing = std::find_if(file.required.begin(), file.required.end(),
                                      [&](const std::string &aResource) { return !aExists(aResource); });
    if (missing != file.required.end()) {
      spdlog::info("[Helipads] pad file {}: {} is not in the game (its mod is not installed), not used", file.name,
                   *missing);
      continue;
    }
    size_t added = 0;
    for (auto &pad : file.pads) {
      const bool listed = std::any_of(pads.begin(), pads.end(), [&](const Helipad &aPad) { return aPad.id == pad.id; });
      if (listed) {
        spdlog::warn("[Helipads] pad file {}: pad {} is already listed, skipped", file.name, pad.id);
        continue;
      }
      pads.push_back(std::move(pad));
      ++added;
    }
    solids.insert(solids.end(), file.solids.begin(), file.solids.end());
    spdlog::info("[Helipads] pad file {}: {} pads and {} solids in use", file.name, added, file.solids.size());
  }
  extra.clear();
  return solids;
}

std::vector<int32_t> Helipads::InRange(float aX, float aY, float aRadius) const {
  return PadsInRange(pads, aX, aY, aRadius);
}

} // namespace Navigation
