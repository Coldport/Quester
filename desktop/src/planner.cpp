#include "planner.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include "lines.h"
namespace planner {
static std::mutex mx;
static State now;
static std::shared_ptr<std::atomic<bool>> halt;
State state() { std::lock_guard<std::mutex> g(mx); return now; }
void clear() { std::lock_guard<std::mutex> g(mx); if (halt) *halt = true; halt = nullptr; uint32_t v = now.version + 1; now = {}; now.version = v; }

// Fetches the tiles around the ones the search reads, so it seldom waits for the network.
struct Ahead {
  std::mutex m; std::condition_variable cv; std::deque<std::array<uint32_t, 3>> todo; std::set<std::array<uint32_t, 3>> seen; bool quit = false; std::vector<std::thread> pool;
  Ahead() { for (int i = 0; i < 6; i++) pool.emplace_back([this] { world::Source s; for (;;) { std::array<uint32_t, 3> t; { std::unique_lock<std::mutex> l(m); cv.wait(l, [&] { return quit || !todo.empty(); }); if (quit) return; t = todo.front(); todo.pop_front(); } int dz; s.tile((int)t[0], t[1], t[2], dz); } }); }
  ~Ahead() { { std::lock_guard<std::mutex> l(m); quit = true; } cv.notify_all(); for (auto& t : pool) t.join(); }
  void around(int z, uint32_t x, uint32_t y) {
    { std::lock_guard<std::mutex> l(m); for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) if (i || j) { std::array<uint32_t, 3> t{(uint32_t)z, x + i, y + j}; if (t[1] < 1u << z && t[2] < 1u << z && seen.insert(t).second) todo.push_front(t); } while (todo.size() > 60) { seen.erase(todo.back()); todo.pop_back(); } }
    cv.notify_all();
  }
};
static void work(route::Mode m, geo::LatLon from, geo::LatLon to, std::shared_ptr<std::atomic<bool>> stop) {
  auto res = std::make_shared<route::Result>();
  std::shared_ptr<transit::Data> lines;
  std::string err;
  bool lost = false;
  {
    const double far = geo::distance(from.lat, from.lon, to.lat, to.lon);
    if (far > route::kMaxMeters[m]) err = std::string("That is too far for this way of travelling. The limit is ") + std::to_string((int)(route::kMaxMeters[m] / 1000)) + " km";
    if (err.empty() && m == route::Transit) {
      lines = std::make_shared<transit::Data>();
      const double q = .015, r = q / std::cos(from.lat * geo::kPi / 180);
      err = lines::fetch({std::min(from.lat, to.lat) - q, std::min(from.lon, to.lon) - r, std::max(from.lat, to.lat) + q, std::max(from.lon, to.lon) + r}, *lines, *stop);
    }
    if (err.empty()) {
      Ahead ahead;
      world::Source src;
      size_t read = 0;
      route::Tools t;
      t.tile = [&](int z, uint32_t x, uint32_t y, int& dz) { ahead.around(z, x, y); src.failed = false; auto d = src.tile(z, x, y, dz); if (src.failed) { src.failed = false; d = src.tile(z, x, y, dz); lost |= src.failed; } read++; return d; };
      t.more = [&](float f) { std::lock_guard<std::mutex> g(mx); if (*stop) return false; now.percent = std::max(now.percent, (int)(f * 99)); return true; };
      t.room = [&](size_t) { return !*stop && read < 6000; };
      t.height = [&](double la, double lo) { auto w = geo::toWorld(la, lo); const double k = (double)(1 << dem::kZoom) * dem::kSize; return dem::sample(src, w.x * k, w.y * k); };
      *res = m == route::Transit ? transit::find(transit::Data(*lines), t, from, to) : route::find(t, m, from, to);
      if (!res->found && lost) err = "Some map data did not load. Check the connection and try again";
    }
  }
  std::lock_guard<std::mutex> g(mx);
  if (*stop) return;
  now.busy = false; now.error = err; now.lines = lines; now.version++;
  if (err.empty()) now.route = res;
}
void go(route::Mode m, geo::LatLon from, geo::LatLon to) {
  clear();
  std::lock_guard<std::mutex> g(mx);
  now.busy = true;
  halt = std::make_shared<std::atomic<bool>>(false);
  std::thread(work, m, from, to, halt).detach();
}
}  // namespace planner
