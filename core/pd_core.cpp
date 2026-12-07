#include "pd_core.h"

#include <algorithm>
#include <cstdlib>
#include <istream>
#include <ostream>
#include <sstream>

namespace pd {

const int kDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
const int kDy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

static int cheb(int ax, int ay, int bx, int by) { return std::max(std::abs(ax - bx), std::abs(ay - by)); }

// ------------------------------------------------------------------ run control
void Game::newGame(uint64_t seed) {
    seed_ = seed ? seed : 1;
    rng_ = Rng(seed_ ^ 0xD1B54A32D192ED03ull);
    deaths_ = 0;
    maxHp_ = kStartHp;
    charms_ = 0;
    hp_ = kStartHp;
    coins_ = 0;
    log_.clear();
    startFloor(1);
}

void Game::startFloor(int n) {
    floor_ = n;
    hasKey_ = false;
    teleUsed_ = false;
    pendingTele_ = -1;
    genFloor(n);
    t_ = Tally();
    t_.hp0 = hp_;
    t_.c0 = coins_;
    died_ = false;
    hx_ = sx_;
    hy_ = sy_;
    g_[hy_][hx_].trail = true;
    roll_ = steps_ = 0;
    dir_ = prevDir_ = -1;
    opts_.clear();
    phase_ = Phase::Roll;
}

std::vector<std::string> Game::takeLog() {
    std::vector<std::string> out;
    out.swap(log_);
    return out;
}

// ------------------------------------------------------------------ floor generation
int Game::bfs(int dist[kH][kW]) const {
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) dist[y][x] = -1;
    std::vector<int> q;
    q.push_back(sy_ * kW + sx_);
    dist[sy_][sx_] = 0;
    int reach = 0;
    for (size_t i = 0; i < q.size(); i++) {
        const int x = q[i] % kW, y = q[i] / kW;
        reach++;
        for (int d = 0; d < 8; d++) {
            const int nx = x + kDx[d], ny = y + kDy[d];
            if (!inside(nx, ny) || g_[ny][nx].tile != T_FLOOR || dist[ny][nx] >= 0) continue;
            dist[ny][nx] = dist[y][x] + 1;
            q.push_back(ny * kW + nx);
        }
    }
    return reach;
}

void Game::genFloor(int n) {
    for (int attempt = 0;; attempt++) {
        Rng r(seed_ * 0x9E3779B97F4A7C15ull + (uint64_t)n * 0xBF58476D1CE4E5B9ull + (uint64_t)attempt * 131 + 7);
        if (tryGen(n, r)) return;
    }
}

bool Game::tryGen(int n, Rng &r) {
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) {
            g_[y][x] = Cell();
            g_[y][x].tile = (x == 0 || y == 0 || x == kW - 1 || y == kH - 1) ? T_WALL : T_FLOOR;
        }
    tx_[0] = tx_[1] = ty_[0] = ty_[1] = -1;

    // start in the outer band
    do {
        sx_ = 1 + r.range(kW - 2);
        sy_ = 1 + r.range(kH - 2);
    } while (std::min(std::min(sx_ - 1, sy_ - 1), std::min(kW - 2 - sx_, kH - 2 - sy_)) > 2);

    // chunky wall blocks
    int walls = 0;
    const int target = 38 + r.range(18);
    auto rect = [&](int px, int py, int w, int h) {
        for (int y = py; y < py + h; y++)
            for (int x = px; x < px + w; x++) {
                if (x < 1 || y < 1 || x > kW - 2 || y > kH - 2) continue;
                if (cheb(x, y, sx_, sy_) <= 2 || g_[y][x].tile == T_WALL) continue;
                g_[y][x].tile = T_WALL;
                walls++;
            }
    };
    for (int guard = 0; walls < target && guard < 400; guard++) {
        const int type = r.range(5);
        const int px = 1 + r.range(kW - 2), py = 1 + r.range(kH - 2);
        if (type == 0) rect(px, py, 2 + r.range(5), 1);
        else if (type == 1) rect(px, py, 1, 2 + r.range(5));
        else if (type == 2) rect(px, py, 2, 2);
        else if (type == 3) { const int w = 3 + r.range(3), h = 3 + r.range(3); rect(px, py, w, 1); rect(px, py, 1, h); }
        else rect(px, py, 2, 3);
    }

    int dist[kH][kW];
    int reach = bfs(dist);
    for (int y = 1; y < kH - 1; y++)
        for (int x = 1; x < kW - 1; x++)
            if (g_[y][x].tile == T_FLOOR && dist[y][x] < 0) g_[y][x].tile = T_WALL;
    if (reach < 140) return false;

    // stairs far from the start
    int maxD = 0;
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) maxD = std::max(maxD, dist[y][x]);
    std::vector<int> cand;
    for (int y = 1; y < kH - 1; y++)
        for (int x = 1; x < kW - 1; x++)
            if (dist[y][x] >= maxD * 7 / 10 && cheb(x, y, sx_, sy_) >= 6) cand.push_back(y * kW + x);
    if (cand.empty()) return false;
    const int sp = cand[r.range((int)cand.size())];
    stx_ = sp % kW;
    sty_ = sp / kW;
    g_[sty_][stx_].obj = O_STAIRS;

    // optional vault: 5x3 walled room with one locked door, holding two chests and a big heart
    bool vault = false;
    int vx = 0, vy = 0;
    if (n >= 6 && r.range(100) < 60) {
        for (int tries = 0; tries < 40 && !vault; tries++) {
            vx = 1 + r.range(kW - 6);
            vy = 1 + r.range(kH - 4);
            bool ok = g_[vy + 1][vx - 1].tile == T_FLOOR && dist[vy + 1][vx - 1] >= 0;  // the door needs a way in
            for (int y = vy; y < vy + 3 && ok; y++)
                for (int x = vx; x < vx + 5 && ok; x++)
                    if (dist[y][x] < 0 || (x == stx_ && y == sty_) || cheb(x, y, sx_, sy_) <= 2) ok = false;
            if (!ok) continue;
            static Cell backup[kH][kW];
            for (int y = 0; y < kH; y++)
                for (int x = 0; x < kW; x++) backup[y][x] = g_[y][x];
            for (int x = vx; x < vx + 5; x++) {
                g_[vy][x].tile = T_WALL;
                g_[vy + 2][x].tile = T_WALL;
            }
            g_[vy + 1][vx].tile = T_DOOR;
            g_[vy + 1][vx + 4].tile = T_WALL;
            int d2[kH][kW];
            const int after = bfs(d2);
            if (after == reach - 15 && d2[sty_][stx_] >= 0) {
                vault = true;
                g_[vy + 1][vx + 1].obj = O_CHEST;
                g_[vy + 1][vx + 2].obj = O_HEART;
                g_[vy + 1][vx + 2].val = 3;
                g_[vy + 1][vx + 3].obj = O_CHEST;
            } else {
                for (int y = 0; y < kH; y++)
                    for (int x = 0; x < kW; x++) g_[y][x] = backup[y][x];
            }
        }
    }

    // free cells for objects (reachable without a key)
    bfs(dist);
    std::vector<int> freeCells;
    for (int y = 1; y < kH - 1; y++)
        for (int x = 1; x < kW - 1; x++)
            if (dist[y][x] >= 0 && g_[y][x].obj == O_NONE && !(x == sx_ && y == sy_)) freeCells.push_back(y * kW + x);
    for (int i = (int)freeCells.size() - 1; i > 0; i--) std::swap(freeCells[i], freeCells[r.range(i + 1)]);

    auto put = [&](int obj, int val) {
        if (freeCells.empty()) return;
        const int p = freeCells.back();
        freeCells.pop_back();
        Cell &c = g_[p / kW][p % kW];
        c.obj = (uint8_t)obj;
        c.val = (uint8_t)val;
    };

    if (vault) put(O_KEY, 0);

    if (n >= 4 && r.range(2) == 0 && freeCells.size() > 20) {
        for (int tries = 0; tries < 60; tries++) {
            const int a = freeCells[r.range((int)freeCells.size())], b = freeCells[r.range((int)freeCells.size())];
            if (a == b || cheb(a % kW, a / kW, b % kW, b / kW) < 8) continue;
            tx_[0] = a % kW; ty_[0] = a / kW;
            tx_[1] = b % kW; ty_[1] = b / kW;
            g_[ty_[0]][tx_[0]].obj = O_TELE;
            g_[ty_[1]][tx_[1]].obj = O_TELE;
            freeCells.erase(std::remove(freeCells.begin(), freeCells.end(), a), freeCells.end());
            freeCells.erase(std::remove(freeCells.begin(), freeCells.end(), b), freeCells.end());
            break;
        }
    }

    const int maxS = std::min(6, 2 + (n + 1) / 5);
    const int mysteryPct = std::min(35, 12 + n);
    const int enemies = 4 + n / 2 + r.range(3);
    for (int i = 0; i < enemies; i++) {
        if (r.range(100) < mysteryPct) put(O_MENEMY, 0);
        else put(O_ENEMY, 1 + r.range(maxS));
    }
    const int hearts = 5 + r.range(3) + n / 7;
    for (int i = 0; i < hearts; i++) {
        if (r.range(100) < 25) put(O_MHEART, 0);
        else put(O_HEART, 1 + r.range(3));
    }
    const int chests = 1 + r.range(3);
    for (int i = 0; i < chests; i++) put(O_CHEST, 0);
    const int coins = 10 + r.range(6);
    for (int i = 0; i < coins; i++) put(O_COIN, 0);
    const int webs = std::min(5, n / 3 + r.range(2));
    for (int i = 0; i < webs; i++) put(O_WEB, 0);
    return true;
}

// ------------------------------------------------------------------ movement
bool Game::open(int x, int y) const {
    if (!inside(x, y)) return false;
    const uint8_t t = g_[y][x].tile;
    return t == T_FLOOR || (t == T_DOOR && hasKey_);
}

bool Game::canExit() const {
    return phase_ == Phase::Roll && cheb(hx_, hy_, stx_, sty_) <= 1;
}

void Game::computeOptions() {
    opts_.clear();
    const int rev = prevDir_ < 0 ? -1 : (prevDir_ + 4) & 7;
    std::vector<int> full, first;
    for (int d = 0; d < 8; d++) {
        if ((d & 1) != (diag_ ? 1 : 0)) continue;
        if (open(hx_ + kDx[d], hy_ + kDy[d])) first.push_back(d);
        bool ok = true;
        for (int k = 1; k <= roll_ && ok; k++) ok = open(hx_ + kDx[d] * k, hy_ + kDy[d] * k);
        if (ok) full.push_back(d);
    }
    std::vector<int> pool = full.empty() ? first : full;
    std::vector<int> noRev;
    for (size_t i = 0; i < pool.size(); i++)
        if (pool[i] != rev) noRev.push_back(pool[i]);
    opts_ = noRev.empty() ? pool : noRev;
}

void Game::roll() {
    if (phase_ != Phase::Roll) return;
    roll_ = d6();
    steps_ = roll_;
    diag_ = (roll_ & 1) != 0;
    log(std::string("Rolled ") + char('0' + roll_) + (diag_ ? ": diagonal" : ": straight"));
    computeOptions();
    if (opts_.empty()) {
        log("Boxed in, no move");
        steps_ = 0;
        return;
    }
    phase_ = Phase::ChooseDir;
}

bool Game::reroll() {
    if (phase_ != Phase::ChooseDir || charms_ <= 0) return false;
    charms_--;
    roll_ = d6();
    steps_ = roll_;
    diag_ = (roll_ & 1) != 0;
    log(std::string("Charm! Rerolled ") + char('0' + roll_) + (diag_ ? ": diagonal" : ": straight"));
    computeOptions();
    if (opts_.empty()) {
        log("Boxed in, no move");
        steps_ = 0;
        phase_ = Phase::Roll;
    }
    return true;
}

void Game::choose(int dir) {
    if (phase_ != Phase::ChooseDir && phase_ != Phase::ChooseTurn) return;
    if (std::find(opts_.begin(), opts_.end(), dir) == opts_.end()) return;
    dir_ = dir;
    phase_ = Phase::Roll;
    advance();
}

void Game::endTurn() {
    prevDir_ = dir_;
    steps_ = 0;
    opts_.clear();
    phase_ = Phase::Roll;
}

void Game::doTeleport(int from) {
    const int to = 1 - from;
    hx_ = tx_[to];
    hy_ = ty_[to];
    g_[hy_][hx_].trail = true;
    log("Teleported!");
}

void Game::interact(int x, int y) {
    Cell &c = g_[y][x];
    if (c.obj == O_STAIRS) {
        if (steps_ > 0) phase_ = Phase::StairsPrompt;
        return;
    }
    if (c.obj == O_TELE) {
        const int idx = (x == tx_[0] && y == ty_[0]) ? 0 : 1;
        if (!teleUsed_) {
            teleUsed_ = true;
            doTeleport(idx);
        } else {
            pendingTele_ = idx;
            phase_ = Phase::TeleportPrompt;
        }
        return;
    }
    if (c.obj == O_NONE || c.used) return;
    switch (c.obj) {
    case O_COIN: t_.cPlus += 1; c.used = true; log("+1 coin"); break;
    case O_CHEST: c.rev = (uint8_t)d6(); t_.cPlus += c.rev; c.used = true; log("Chest: +" + std::to_string(c.rev) + " coins"); break;
    case O_ENEMY: t_.hpMinus += c.val; c.used = true; log("Enemy: -" + std::to_string(c.val) + " HP"); break;
    case O_MENEMY: c.rev = (uint8_t)d6(); t_.hpMinus += c.rev; c.used = true; log("Mystery enemy: -" + std::to_string(c.rev) + " HP"); break;
    case O_HEART: t_.hpPlus += c.val; c.used = true; log("Heart: +" + std::to_string(c.val) + " HP"); break;
    case O_MHEART: c.rev = (uint8_t)d6(); t_.hpPlus += c.rev; c.used = true; log("Mystery heart: +" + std::to_string(c.rev) + " HP"); break;
    case O_WEB: c.rev = (uint8_t)d6(); t_.cMinus += c.rev; c.used = true; steps_ = 0; log("Spiderweb! Stuck, -" + std::to_string(c.rev) + " coins"); break;
    case O_KEY: hasKey_ = true; c.used = true; log("Picked up a key"); break;
    default: break;
    }
}

void Game::advance() {
    while (steps_ > 0) {
        const int nx = hx_ + kDx[dir_], ny = hy_ + kDy[dir_];
        if (!open(nx, ny)) {
            const int a = (dir_ + 2) & 7, b = (dir_ + 6) & 7, rv = (dir_ + 4) & 7;
            opts_.clear();
            if (open(hx_ + kDx[a], hy_ + kDy[a])) opts_.push_back(a);
            if (open(hx_ + kDx[b], hy_ + kDy[b])) opts_.push_back(b);
            if (opts_.empty()) {
                if (open(hx_ + kDx[rv], hy_ + kDy[rv])) {
                    dir_ = rv;
                    continue;
                }
                log("Boxed in");
                steps_ = 0;
                break;
            }
            if (opts_.size() == 1) {
                dir_ = opts_[0];
                continue;
            }
            phase_ = Phase::ChooseTurn;
            return;
        }
        hx_ = nx;
        hy_ = ny;
        g_[ny][nx].trail = true;
        steps_--;
        interact(nx, ny);
        if (phase_ == Phase::StairsPrompt || phase_ == Phase::TeleportPrompt) return;
    }
    endTurn();
}

void Game::stairsChoice(bool exitNow) {
    if (phase_ != Phase::StairsPrompt) return;
    if (exitNow) {
        finishFloor();
        return;
    }
    phase_ = Phase::Roll;
    advance();
}

void Game::teleportChoice(bool use) {
    if (phase_ != Phase::TeleportPrompt) return;
    if (use && pendingTele_ >= 0) doTeleport(pendingTele_);
    pendingTele_ = -1;
    phase_ = Phase::Roll;
    advance();
}

void Game::exitFloor() {
    if (!canExit()) return;
    finishFloor();
}

void Game::finishFloor() {
    const int hp = t_.hp0 + t_.hpPlus - t_.hpMinus;
    const int c = t_.c0 + t_.cPlus - t_.cMinus;
    died_ = hp < 0;
    t_.hpEnd = std::min(hp, maxHp_);
    t_.cEnd = std::max(0, c);
    if (died_) {
        deaths_++;
        hp_ = kStartHp;
        coins_ = 0;
    } else {
        hp_ = t_.hpEnd;
        coins_ = t_.cEnd;
    }
    steps_ = 0;
    opts_.clear();
    phase_ = Phase::FloorDone;
}

void Game::afterFloor() {
    if (phase_ != Phase::FloorDone) return;
    if (floor_ >= kFloors) phase_ = Phase::Treasure;
    else if (floor_ % kShopEvery == 0 && !died_) phase_ = Phase::Shop;
    else startFloor(floor_ + 1);
}

// ------------------------------------------------------------------ shop
int Game::shopPrice(int item) const {
    switch (item) {
    case SI_POTION: return 4;
    case SI_MAXHP: return 12;
    case SI_CHARM: return 8;
    }
    return 0;
}

bool Game::shopAvailable(int item) const {
    if (phase_ != Phase::Shop || coins_ < shopPrice(item)) return false;
    switch (item) {
    case SI_POTION: return hp_ < maxHp_;
    case SI_MAXHP: return maxHp_ < 20;
    case SI_CHARM: return charms_ < 3;
    }
    return false;
}

bool Game::buy(int item) {
    if (!shopAvailable(item)) return false;
    coins_ -= shopPrice(item);
    switch (item) {
    case SI_POTION: hp_ = std::min(maxHp_, hp_ + 3); break;
    case SI_MAXHP: maxHp_ += 2; hp_ += 2; break;
    case SI_CHARM: charms_++; break;
    }
    return true;
}

void Game::leaveShop() {
    if (phase_ != Phase::Shop) return;
    startFloor(floor_ + 1);
}

// ------------------------------------------------------------------ save / load
static const char *kMagic = "PDG1";

bool Game::save(std::ostream &o) const {
    if (phase_ != Phase::Roll && phase_ != Phase::FloorDone && phase_ != Phase::Shop && phase_ != Phase::Treasure) return false;
    o << kMagic << "\n";
    o << seed_ << " " << floor_ << " " << deaths_ << " " << maxHp_ << " " << charms_ << " " << hp_ << " " << coins_ << " "
      << (int)phase_ << " " << rng_.state() << " " << (died_ ? 1 : 0) << "\n";
    o << t_.hp0 << " " << t_.hpPlus << " " << t_.hpMinus << " " << t_.hpEnd << " " << t_.c0 << " " << t_.cPlus << " "
      << t_.cMinus << " " << t_.cEnd << "\n";
    if (phase_ == Phase::Roll) {
        o << hx_ << " " << hy_ << " " << (hasKey_ ? 1 : 0) << " " << (teleUsed_ ? 1 : 0) << " " << prevDir_ << "\n";
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) {
                const Cell &c = g_[y][x];
                o << (int)((c.used ? 1 : 0) | (c.trail ? 2 : 0) | (c.rev << 2)) << " ";
            }
            o << "\n";
        }
    }
    return (bool)o;
}

bool Game::load(std::istream &in) {
    std::string magic;
    in >> magic;
    if (magic != kMagic) return false;
    uint64_t seed = 0, rs = 0;
    int fl, de, mh, ch, hp, co, ph, dd;
    if (!(in >> seed >> fl >> de >> mh >> ch >> hp >> co >> ph >> rs >> dd)) return false;
    if (fl < 1 || fl > kFloors || de < 0 || de > 100000 || mh < kStartHp || mh > 20 || ch < 0 || ch > 3 || hp > mh ||
        co < 0 || co > 100000 || dd < 0 || dd > 1)
        return false;
    if (ph != (int)Phase::Roll && ph != (int)Phase::FloorDone && ph != (int)Phase::Shop && ph != (int)Phase::Treasure) return false;
    Tally t;
    if (!(in >> t.hp0 >> t.hpPlus >> t.hpMinus >> t.hpEnd >> t.c0 >> t.cPlus >> t.cMinus >> t.cEnd)) return false;
    const int lim = 100000;
    if (std::abs(t.hp0) > lim || t.hpPlus < 0 || t.hpPlus > lim || t.hpMinus < 0 || t.hpMinus > lim || std::abs(t.hpEnd) > lim ||
        t.c0 < 0 || t.c0 > lim || t.cPlus < 0 || t.cPlus > lim || t.cMinus < 0 || t.cMinus > lim || t.cEnd < 0 || t.cEnd > lim)
        return false;
    int x0 = 0, y0 = 0, key = 0, tu = 0, pd = -1;
    std::vector<int> cells;
    if (ph == (int)Phase::Roll) {
        if (!(in >> x0 >> y0 >> key >> tu >> pd)) return false;
        if (x0 < 1 || y0 < 1 || x0 >= kW - 1 || y0 >= kH - 1 || pd < -1 || pd > 7) return false;
        for (int i = 0; i < kW * kH; i++) {
            int v;
            if (!(in >> v) || v < 0 || v > (1 | 2 | (7 << 2))) return false;
            cells.push_back(v);
        }
    }
    seed_ = seed ? seed : 1;
    rng_.setState(rs);
    deaths_ = de;
    maxHp_ = mh;
    charms_ = ch;
    hp_ = hp;
    coins_ = co;
    floor_ = fl;
    if (ph == (int)Phase::Roll) {
        startFloor(fl);
        hasKey_ = key != 0;
        if (!open(x0, y0)) return false;
        teleUsed_ = tu != 0;
        prevDir_ = pd;
        hx_ = x0;
        hy_ = y0;
        for (int y = 0; y < kH; y++)
            for (int x = 0; x < kW; x++) {
                const int v = cells[y * kW + x];
                g_[y][x].used = (v & 1) != 0;
                g_[y][x].trail = (v & 2) != 0;
                g_[y][x].rev = (uint8_t)(v >> 2);
            }
        t_ = t;
        died_ = dd != 0;
    } else {
        t_ = t;
        died_ = dd != 0;
        phase_ = (Phase)ph;
    }
    return true;
}

}  // namespace pd
