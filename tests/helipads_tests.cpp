// The landing pad list the plugin ships (src/navigation/helipads.tsv, src/red4ext/Navigation/Helipads): read
// as the plugin reads it, every pad numbered once (tools/pads/pad_numbers.py; the numbers are painted on the decks).
// Other mods' pad files (src/navigation/pads/) and the decks they lay over the nav map.
#include "check.hpp"

#include "nav_fixture.hpp"
#include "Navigation/Helipads.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

using namespace Navigation;

TEST(helipads_shipped_list_numbered_once) {
  auto &pads = Helipads::Get();
  CHECK(pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"));
  CHECK(pads.All().size() > 50);
  std::set<int32_t> seen;
  for (const auto &pad : pads.All()) {
    CHECK(pad.number > 0);
    CHECK(seen.insert(pad.number).second);
  }
}

TEST(helipads_line_name_and_number_optional) {
  const auto path = std::filesystem::temp_directory_path() / "ltbf_helipads_test.tsv";
  {
    std::ofstream out(path);
    out << "# id\tx\ty\tz\tyaw\tradius\tclearance\tname\tnumber\n";
    out << "a\t1\t2\t3\t90\t6\tinf\tNamed\t14\n";
    out << "b\t1\t2\t3\t90\t6\t12.5\t\t7\n";
    out << "c\t1\t2\t3\t90\t6\tinf\t\n"; // an older list: no number column
  }
  auto &pads = Helipads::Get();
  CHECK(pads.Load(path));
  CHECK(pads.All().size() == 3);
  CHECK(pads.All()[0].name == "Named" && pads.All()[0].number == 14);
  CHECK(pads.All()[1].name.empty() && pads.All()[1].number == 7);
  CHECK(pads.All()[2].number == 0);
  std::filesystem::remove(path);
  pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"); // leave the shipped list for other tests
}

// Pad files (docs/design/landing-pads.md "Pads from other mods"): read at load, used only when the game has what they
// require; a pad already listed is not listed twice; a line that cannot be read is skipped, the rest kept.
TEST(helipads_pad_files_need_their_mod) {
  const auto dir = std::filesystem::temp_directory_path() / "ltbf_pad_files_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    std::ofstream out(dir / "other_mod.tsv");
    out << "# pads of another mod\n";
    out << "requires\tmod\\sectors\\pads.streamingsector\n";
    out << "pad\tother/1\t10\t20\t30\t85\t6\tinf\tRoof\t0\n";
    out << "pad\tother/2\t40\t50\t30\t85\t6\t12\t\t\n";
    out << "solid\t10\t20\t0\t7\t8.5\t29.8\t30\n";
    out << "solid\t10\t20\t0\t7\n"; // too short: skipped
    out << "unknown\t1\n";            // skipped
  }
  {
    std::ofstream out(dir / "notes.txt"); // not a pad file
    out << "pad\tnope/1\t1\t2\t3\t0\t6\tinf\n";
  }
  auto &pads = Helipads::Get();
  CHECK(pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"));
  const size_t shipped = pads.All().size();
  const std::string firstId = pads.All().front().id;

  // its mod is not installed: nothing changes
  CHECK(pads.LoadExtra(dir) == 1);
  std::vector<std::string> asked;
  auto solids = pads.ActivateExtra([&](const std::string &aResource) {
    asked.push_back(aResource);
    return false;
  });
  CHECK(solids.empty());
  CHECK(pads.All().size() == shipped);
  CHECK(asked.size() == 1 && asked[0] == "mod\\sectors\\pads.streamingsector");

  // installed: its pads join the list, its solid goes to the nav map
  CHECK(pads.LoadExtra(dir) == 1);
  solids = pads.ActivateExtra([](const std::string &) { return true; });
  CHECK(pads.All().size() == shipped + 2);
  CHECK(pads.All()[shipped].id == "other/1" && pads.All()[shipped].name == "Roof");
  CHECK(pads.All()[shipped + 1].clearance == 12.0f && pads.All()[shipped + 1].number == 0);
  CHECK(solids.size() == 1);
  CHECK(solids[0].halfY == 8.5f && solids[0].bottom == 29.8f && solids[0].top == 30.0f);
  // used up: a second call adds nothing
  CHECK(pads.ActivateExtra([](const std::string &) { return true; }).empty());
  CHECK(pads.All().size() == shipped + 2);

  // a pad already listed is skipped
  {
    std::ofstream out(dir / "other_mod.tsv");
    out << "pad\t" << firstId << "\t1\t2\t3\t0\t6\tinf\n";
  }
  CHECK(pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"));
  CHECK(pads.LoadExtra(dir) == 1);
  pads.ActivateExtra([](const std::string &) { return true; });
  CHECK(pads.All().size() == shipped);

  // no folder: no pad files
  CHECK(pads.LoadExtra(dir / "missing") == 0);
  std::filesystem::remove_all(dir);
  pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"); // leave the shipped list for other tests
}

// The pad files the plugin ships read and their pads are new.
TEST(helipads_shipped_pad_files) {
  auto &pads = Helipads::Get();
  CHECK(pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv"));
  const size_t shipped = pads.All().size();
  CHECK(pads.LoadExtra(LTBF_SOURCE_DIR "/src/navigation/pads") >= 1);
  const auto solids = pads.ActivateExtra([](const std::string &) { return true; });
  CHECK(pads.All().size() > shipped);
  CHECK(!solids.empty());
  for (size_t i = shipped; i < pads.All().size(); ++i) {
    const auto &pad = pads.All()[i];
    // every pad stands on a solid of its file
    const bool onDeck = std::any_of(solids.begin(), solids.end(), [&](const SolidBox &aBox) {
      return std::hypot(pad.x - aBox.x, pad.y - aBox.y) < std::min(aBox.halfX, aBox.halfY) &&
             std::fabs(pad.z - aBox.top) < 0.05f;
    });
    CHECK(onDeck);
  }
  pads.Load(LTBF_SOURCE_DIR "/src/navigation/helipads.tsv");
}

// A solid laid over the map (a deck the bake never saw) takes the car's heights around it out of the columns it
// covers, grown by the car as the bake grows its own solids; the columns beyond keep their gaps; Load clears it.
TEST(navmap_solids_cut_the_gaps) {
  NavFixture::Spec spec; // floor at 0, car radius 2, half height 1
  NavMap map;
  CHECK(map.Load(NavFixture::Make(spec), "solids"));
  const float x = 101.0f, y = 99.0f;
  const auto before = map.GetGaps(x, y);
  CHECK(before.size() == 1 && std::isinf(before[0].top));
  map.SetSolids({{x, y, 30.0f, 7.0f, 8.5f, 39.8f, 40.0f}});
  CHECK(map.SolidCount() == 1);
  auto gaps = map.GetGaps(x, y);
  CHECK(gaps.size() == 2);
  CHECK(gaps[0].bottom == before[0].bottom && gaps[0].top <= 39.8f - 1.0f && gaps[0].top > 39.8f - 1.6f);
  CHECK(gaps[1].bottom >= 40.0f + 1.0f && gaps[1].bottom < 40.0f + 1.6f && std::isinf(gaps[1].top));
  CHECK(!map.IsFree(x, y, 40.0f));
  CHECK(map.IsFree(x, y, 30.0f) && map.IsFree(x, y, 45.0f));
  // along the box's local axes (turned 30 degrees), inside its grown edges (x 7 + 2, y 8.5 + 2) and beyond them, a
  // column's half diagonal (1.4 m) clear of them since a column is cut or not by its centre
  const float c = std::cos(30.0f * 0.0174532925f), s = std::sin(30.0f * 0.0174532925f);
  CHECK(!map.IsFree(x + c * 7.5f, y + s * 7.5f, 40.0f));
  CHECK(map.IsFree(x + c * 10.5f, y + s * 10.5f, 40.0f));
  CHECK(!map.IsFree(x - s * 9.0f, y + c * 9.0f, 40.0f));
  CHECK(map.IsFree(x - s * 12.0f, y + c * 12.0f, 40.0f));
  map.SetSolids({});
  CHECK(map.GetGaps(x, y).size() == 1);
  map.SetSolids({{x, y, 0.0f, 7.0f, 8.5f, 39.8f, 40.0f}});
  CHECK(map.Load(NavFixture::Make(spec), "solids again"));
  CHECK(map.SolidCount() == 0 && map.GetGaps(x, y).size() == 1);
}
