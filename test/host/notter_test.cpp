// Who may use the sound hardware, and what happens to voice notes on the card. Build and run:
//   clang++ -std=c++20 -g -fsanitize=address,undefined -Itest/host/stub test/host/notter_test.cpp firmware/quester/src/notter/{notes,tasks}.cpp -o build/notter_test && build/notter_test
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unistd.h>
#include "../../firmware/quester/src/core/sound.h"
#include "../../firmware/quester/src/core/wav.h"
#include "../../firmware/quester/src/hal/storage.h"
#include "../../firmware/quester/src/notter/notes.h"
#include "../../firmware/quester/src/notter/tasks.h"
namespace fs = std::filesystem;
using sound::User;
static int bad = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static fs::path base;
static bool card = true;
static uint64_t cardFree = 1ull << 30, intFree = 8u << 20;
namespace storage {
bool sdReady() { return card; }
uint64_t total(Where w) { return w == Where::Internal ? 10u << 20 : card ? 1ull << 34 : 0; }
uint64_t freeBytes(Where w) { return w == Where::Internal ? intFree : card ? cardFree : 0; }
std::string root(Where w) { return (base / (w == Where::Sd ? "sd" : "int")).string(); }
}
static void put(const fs::path& p, size_t n) { std::ofstream(p, std::ios::binary) << std::string(n, 1); }
static std::thread worker;
static std::atomic<bool> ask{false};
static int halts = 0;
static void halt() { halts++; ask = true; if (worker.joinable()) worker.join(); }
static void use(User u) { ask = false; worker = std::thread([u] { while (!ask) std::this_thread::sleep_for(std::chrono::milliseconds(1)); sound::drop(u); }); }
static void owners() {
  CHECK(sound::take(User::Player, halt)); use(User::Player);
  CHECK(!sound::take(User::Peep, halt)); CHECK(!sound::take(User::Player, halt)); CHECK(halts == 0);
  CHECK(sound::take(User::Mic, halt)); CHECK(halts == 1); CHECK(sound::user() == User::Mic); use(User::Mic);
  CHECK(!sound::take(User::Player, halt)); CHECK(!sound::take(User::Peep, halt)); CHECK(halts == 1);
  CHECK(sound::take(User::Signal, halt)); CHECK(halts == 2); use(User::Signal);  // SOS stops a recording
  CHECK(!sound::take(User::Mic, halt)); CHECK(sound::user() == User::Signal);
  sound::drop(User::Mic); CHECK(sound::user() == User::Signal);  // a late drop() of someone else changes nothing
  halt(); CHECK(sound::user() == User::None);
  CHECK(sound::take(User::Peep, [] {}));
  CHECK(!sound::take(User::Signal, halt)); CHECK(sound::user() == User::Peep);  // one that does not let go keeps it
  sound::drop(User::Peep);
}
static void files() {
  using namespace notter;
  fs::create_directories(base / "sd"); fs::create_directories(base / "int");
  notes::begin();
  const fs::path fresh = base / "sd/notter/new", old = base / "sd/notter/old";
  CHECK(fs::is_directory(fresh) && fs::is_directory(old) && fs::is_directory(base / "int/notter/new"));
  put(fresh / "n1760000000_aaaaaaaa.part", 44 + 32000 * 3 + 1);
  put(fresh / "n1760000001_bbbbbbbb.part", 900);
  notes::begin();
  CHECK(!fs::exists(fresh / "n1760000000_aaaaaaaa.part") && !fs::exists(fresh / "n1760000001_bbbbbbbb.part") && !fs::exists(fresh / "n1760000001_bbbbbbbb.wav"));
  { std::ifstream f(fresh / "n1760000000_aaaaaaaa.wav", std::ios::binary); char h[44] = {}; f.read(h, 44); uint32_t n = 0; memcpy(&n, h + 40, 4); CHECK(!memcmp(h, "RIFF", 4)); CHECK(n == 96000); }
  put(old / "n1750000005_cccccccc.wav", 44 + 32000); put(base / "int/notter/new/n1770000000_dddddddd.wav", 44 + 64000); put(fresh / "._x.wav", 10);
  auto v = notes::kept(10);
  CHECK(v.size() == 3); CHECK(v[0].name == "n1770000000_dddddddd.wav"); CHECK(!v[0].synced); CHECK(v[2].synced); CHECK(notes::kept(1).size() == 1);
  CHECK(wav::seconds(v[0].size) == 2); CHECK(wav::seconds(10) == 0);
  CHECK(notes::madeAt(v[0].name) == 1770000000); CHECK(notes::madeAt("unset00005_00000000.wav") == 0);
  CHECK(notes::path("../new/n1760000000_aaaaaaaa.wav").empty()); CHECK(notes::path("none.wav").empty()); CHECK(notes::erase("../../x.wav", true) == notes::Erase::Failed);
  std::string part, final; uint64_t room = 0;
  CHECK(notes::create(part, final, room)); CHECK(part.find("/sd/notter/new/n") != std::string::npos); CHECK(room == cardFree - (1u << 20)); CHECK(fs::exists(old / "n1750000005_cccccccc.wav"));
  cardFree = 100u << 20;  // low: only the copy of a synced note goes
  CHECK(notes::create(part, final, room)); CHECK(!fs::exists(old / "n1750000005_cccccccc.wav")); CHECK(fs::exists(fresh / "n1760000000_aaaaaaaa.wav"));
  cardFree = 1u << 20; CHECK(!notes::create(part, final, room));
  { const notes::Hold h("n1760000000_aaaaaaaa.wav"); CHECK(notes::erase("n1760000000_aaaaaaaa.wav", true) == notes::Erase::Sending); }
  CHECK(notes::erase("n1760000000_aaaaaaaa.wav", false) == notes::Erase::Gone); CHECK(!notes::find("n1760000000_aaaaaaaa.wav").empty());  // the laptop may only delete what it has
  put(fresh / "n1761000000_eeeeeeee.wav", 5000);
  CHECK(!notes::confirm("n1761000000_eeeeeeee.wav", 4999)); CHECK(notes::unsynced().size() == 3);
  CHECK(notes::confirm("n1761000000_eeeeeeee.wav", 5000)); CHECK(notes::find("n1761000000_eeeeeeee.wav").empty()); CHECK(fs::exists(old / "n1761000000_eeeeeeee.wav"));
  CHECK(notes::erase("n1761000000_eeeeeeee.wav", false) == notes::Erase::Gone); CHECK(notes::path("n1761000000_eeeeeeee.wav").empty());
  CHECK(notes::erase("n1760000000_aaaaaaaa.wav", true) == notes::Erase::Gone); CHECK(notes::path("n1760000000_aaaaaaaa.wav").empty());
  cardFree = 1ull << 30; fs::remove_all(base / "sd/notter"); CHECK(notes::create(part, final, room)); CHECK(fs::is_directory(fresh));  // a new card
  card = false; CHECK(notes::create(part, final, room)); CHECK(part.find("/int/notter/new/") != std::string::npos); CHECK(notes::kept(10).size() == 1);
}
static void moving() {  // counting, and notes from before Notter
  using namespace notter;
  card = true;
  const int had = notes::waiting(); const uint32_t v = notes::version();
  fs::create_directories(base / "sd/voice"); put(base / "sd/voice/Note 2026-12-31 153101.wav", 44 + 32000);
  CHECK(notes::import((base / "sd/voice/Note 2026-12-31 153101.wav").string(), 1798731061));
  CHECK(!fs::exists(base / "sd/voice/Note 2026-12-31 153101.wav")); CHECK(notes::waiting() == had + 1); CHECK(notes::version() != v);
  CHECK(notes::madeAt(notes::kept(1)[0].name) == 1798731061 || notes::kept(1)[0].name[0] == 'u');
  CHECK(!notes::import((base / "sd/voice/none.wav").string(), 0)); CHECK(!notes::import("/elsewhere/a.wav", 0));
}
static void todo() {
  using namespace notter;
  tasks::begin();
  int more = 0;
  CHECK(tasks::list(more).empty());
  CHECK(tasks::replace("2\na1\tt\td\tBuy rope\nb2\tp\to\tFix the\ttent\n", 77, tasks::rev()));
  auto v = tasks::list(more);
  CHECK(v.size() == 2 && more == 2 && v[1].text == "Fix the\ttent" && v[1].ongoing && tasks::crc() == 77 && tasks::changed() == 0);
  const uint32_t rev = tasks::rev();
  CHECK(tasks::set("a1", 'd')); CHECK(!tasks::set("a1", 'x')); CHECK(!tasks::set("zz", 'd')); CHECK(tasks::changed() == 1);
  CHECK(!tasks::replace("0\n", 1, rev));  // changed here since the laptop asked
  CHECK(tasks::changesJson().find("\"id\":\"a1\",\"state\":\"d\"") != std::string::npos);
  CHECK(!tasks::replace("0\n../x\tt\td\tBad\n", 1, tasks::rev())); CHECK(tasks::list(more).size() == 2);
  std::ifstream f(base / "sd/notter/tasks.txt"); std::string s((std::istreambuf_iterator<char>(f)), {});
  CHECK(s.find("a1\td\td\t1\t") != std::string::npos);  // kept for the next start
}
int main() {
  char t[] = "/tmp/notter_test_XXXXXX";
  base = mkdtemp(t);
  owners(); files(); moving(); todo();
  fs::remove_all(base);
  printf(bad ? "%d failed\n" : "all good\n", bad);
  return bad ? 1 : 0;
}
