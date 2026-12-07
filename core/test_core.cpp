// Unit tests, generator invariants, and bot playthroughs for pd_core.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <istream>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>
#define private public  // tests poke the board directly
#include "pd_core.h"
#undef private

using namespace pd;

static long checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// An empty walled board: everything inside the border is floor, no objects.
static void openBoard(Game &g) {
    g.newGame(1);
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) {
            g.g_[y][x] = Cell();
            g.g_[y][x].tile = (x == 0 || y == 0 || x == kW - 1 || y == kH - 1) ? T_WALL : T_FLOOR;
        }
    g.sx_ = g.hx_ = 9; g.sy_ = g.hy_ = 9;
    g.stx_ = 1; g.sty_ = 17;  // stairs far away, no object placed
    g.tx_[0] = g.tx_[1] = g.ty_[0] = g.ty_[1] = -1;
    g.hasKey_ = false; g.teleUsed_ = false;
    g.prevDir_ = -1; g.dir_ = -1;
    g.phase_ = Phase::Roll;
}

// Starts a move by hand: position, direction, steps.
static void go(Game &g, int x, int y, int dir, int steps) {
    g.hx_ = x; g.hy_ = y; g.dir_ = dir; g.steps_ = steps; g.roll_ = steps;
    g.phase_ = Phase::Roll;
    g.advance();
}

static void testMovement() {
    Game g;
    openBoard(g);
    go(g, 3, 9, 2, 4);  // E 4
    CHECK(g.hx_ == 7 && g.hy_ == 9 && g.phase_ == Phase::Roll && g.prevDir_ == 2);

    openBoard(g);  // wall ahead with two ways to turn: player chooses
    go(g, 15, 9, 2, 4);
    CHECK(g.phase_ == Phase::ChooseTurn && g.hx_ == 17 && g.steps_ == 2 && g.opts_.size() == 2);
    g.choose(4);  // south
    CHECK(g.hx_ == 17 && g.hy_ == 11 && g.phase_ == Phase::Roll);

    openBoard(g);  // single way to turn is automatic
    go(g, 17, 1, 0, 3);
    CHECK(g.hx_ == 14 && g.hy_ == 1 && g.phase_ == Phase::Roll);

    openBoard(g);  // diagonal example from the rules: NE, blocked, turn, ...
    go(g, 16, 5, 1, 3);
    CHECK(g.hx_ == 15 && g.hy_ == 2);

    openBoard(g);  // only way out is back the way you came
    for (int d : {0, 2, 6}) g.g_[9 + kDy[d]][9 + kDx[d]].tile = T_WALL;
    g.prevDir_ = 0; g.roll_ = 2; g.diag_ = false;
    g.computeOptions();
    CHECK(g.opts_.size() == 1 && g.opts_[0] == 4);

    openBoard(g);  // reversing is not offered when anything else works
    g.hx_ = 17; g.hy_ = 9; g.prevDir_ = 2; g.roll_ = 2; g.diag_ = false;
    g.computeOptions();
    CHECK(g.opts_.size() == 2 && std::find(g.opts_.begin(), g.opts_.end(), 6) == g.opts_.end());

    openBoard(g);  // must pick a direction that fits the whole move when one exists
    g.hx_ = 3; g.hy_ = 9; g.roll_ = 6; g.diag_ = false; g.prevDir_ = -1;
    g.computeOptions();
    CHECK(std::find(g.opts_.begin(), g.opts_.end(), 6) == g.opts_.end());  // west: only 2 cells before the wall
    CHECK(g.opts_.size() == 3);

    openBoard(g);  // when nothing fits, any open direction is allowed
    g.hx_ = 9; g.hy_ = 9; g.roll_ = 6; g.diag_ = true; g.prevDir_ = -1;
    for (int y = 1; y < kH - 1; y++) for (int x = 1; x < kW - 1; x++) if (std::max(std::abs(x - 9), std::abs(y - 9)) == 3) g.g_[y][x].tile = T_WALL;
    g.computeOptions();
    CHECK(g.opts_.size() == 4);  // no diagonal fits 6 cells, so all four open first steps are allowed

    openBoard(g);  // locked door is a wall until the key is held
    g.g_[9][7].tile = T_DOOR;
    CHECK(!g.open(7, 9));
    g.hasKey_ = true;
    CHECK(g.open(7, 9));

    openBoard(g);  // spiderweb stops the move and costs coins
    g.g_[9][6].obj = O_WEB;
    go(g, 3, 9, 2, 5);
    CHECK(g.hx_ == 6 && g.t_.cMinus >= 1 && g.t_.cMinus <= 6 && g.phase_ == Phase::Roll);

    openBoard(g);  // objects: coin once only
    g.g_[9][5].obj = O_COIN;
    go(g, 3, 9, 2, 4);
    CHECK(g.t_.cPlus == 1);
    go(g, 3, 9, 2, 4);
    CHECK(g.t_.cPlus == 1);

    openBoard(g);  // enemies and hearts
    g.g_[9][4].obj = O_ENEMY; g.g_[9][4].val = 5;
    g.g_[9][5].obj = O_HEART; g.g_[9][5].val = 2;
    go(g, 3, 9, 2, 3);
    CHECK(g.t_.hpMinus == 5 && g.t_.hpPlus == 2);

    openBoard(g);  // mystery values stay in 1..6
    g.g_[9][4].obj = O_MENEMY;
    go(g, 3, 9, 2, 2);
    CHECK(g.t_.hpMinus >= 1 && g.t_.hpMinus <= 6 && g.g_[9][4].rev == g.t_.hpMinus);

    openBoard(g);  // teleporter: first touch is mandatory, move continues in the same direction
    g.tx_[0] = 5; g.ty_[0] = 9; g.tx_[1] = 12; g.ty_[1] = 3;
    g.g_[9][5].obj = O_TELE; g.g_[3][12].obj = O_TELE;
    go(g, 3, 9, 2, 4);
    CHECK(g.hx_ == 14 && g.hy_ == 3 && g.teleUsed_);
    go(g, 3, 9, 2, 4);  // second touch is optional
    CHECK(g.phase_ == Phase::TeleportPrompt && g.hx_ == 5);
    g.teleportChoice(false);
    CHECK(g.hx_ == 7 && g.hy_ == 9 && g.phase_ == Phase::Roll);
    go(g, 3, 9, 2, 4);
    g.teleportChoice(true);
    CHECK(g.hx_ == 14 && g.hy_ == 3);

    openBoard(g);  // stairs crossed mid-move: optional exit
    g.stx_ = 7; g.sty_ = 9; g.g_[9][7].obj = O_STAIRS;
    go(g, 4, 9, 2, 6);
    CHECK(g.phase_ == Phase::StairsPrompt && g.hx_ == 7);
    g.stairsChoice(false);
    CHECK(g.hx_ == 10 && g.phase_ == Phase::Roll);
    go(g, 4, 9, 2, 6);
    g.stairsChoice(true);
    CHECK(g.phase_ == Phase::FloorDone);

    openBoard(g);  // stairs: adjacent counts, two away does not
    g.stx_ = 7; g.sty_ = 9; g.g_[9][7].obj = O_STAIRS;
    g.hx_ = 6; g.hy_ = 8;
    CHECK(g.canExit());
    g.hx_ = 5; g.hy_ = 9;
    CHECK(!g.canExit());
}

static void testTally() {
    Game g;
    openBoard(g);
    g.t_.hp0 = 8; g.t_.hpPlus = 5; g.t_.hpMinus = 2; g.t_.c0 = 3; g.t_.cPlus = 4; g.t_.cMinus = 1;
    g.stx_ = 9; g.sty_ = 9; g.g_[9][9].obj = O_STAIRS;
    g.exitFloor();
    CHECK(g.phase_ == Phase::FloorDone && g.t_.hpEnd == 10 && g.t_.cEnd == 6 && !g.died_);  // capped at max HP

    openBoard(g);
    g.t_.hp0 = 3; g.t_.hpMinus = 5; g.t_.c0 = 2; g.t_.cMinus = 9; g.t_.cPlus = 0;
    g.stx_ = 9; g.sty_ = 9; g.g_[9][9].obj = O_STAIRS;
    g.exitFloor();
    CHECK(g.died_ && g.deaths_ == 1 && g.hp_ == 10 && g.coins_ == 0);
    g.afterFloor();
    CHECK(g.floor_ == 2 && g.phase_ == Phase::Roll && g.t_.hp0 == 10 && g.t_.c0 == 0);

    openBoard(g);  // coins never go negative
    g.t_.hp0 = 10; g.t_.c0 = 2; g.t_.cMinus = 9;
    g.stx_ = 9; g.sty_ = 9; g.g_[9][9].obj = O_STAIRS;
    g.exitFloor();
    CHECK(g.t_.cEnd == 0 && !g.died_);

    // exactly 0 HP survives
    openBoard(g);
    g.t_.hp0 = 5; g.t_.hpMinus = 5;
    g.stx_ = 9; g.sty_ = 9; g.g_[9][9].obj = O_STAIRS;
    g.exitFloor();
    CHECK(!g.died_ && g.t_.hpEnd == 0);
}

static void testShop() {
    Game g;
    g.newGame(5);
    g.floor_ = 5; g.hp_ = 6; g.coins_ = 30; g.phase_ = Phase::FloorDone; g.died_ = false;
    g.afterFloor();
    CHECK(g.phase_ == Phase::Shop);
    CHECK(g.buy(SI_POTION) && g.hp_ == 9 && g.coins_ == 26);
    CHECK(g.buy(SI_MAXHP) && g.maxHp_ == 12 && g.hp_ == 11 && g.coins_ == 14);
    CHECK(g.buy(SI_CHARM) && g.charms_ == 1 && g.coins_ == 6);
    CHECK(!g.buy(SI_MAXHP));  // can't afford
    g.leaveShop();
    CHECK(g.floor_ == 6 && g.phase_ == Phase::Roll && g.t_.hp0 == 11 && g.t_.c0 == 6);
    // reroll
    g.roll();
    const int before = g.charms_;
    CHECK(g.reroll() && g.charms_ == before - 1);
    CHECK(!g.reroll() || g.charms_ >= 0);

    g.floor_ = kFloors; g.phase_ = Phase::FloorDone; g.died_ = false;
    g.afterFloor();
    CHECK(g.phase_ == Phase::Treasure);
}

// ---------------------------------------------------------------- generator invariants
static void checkFloor(const Game &g, int n) {
    // reachability over floor cells, 8-neighbour, from the start
    bool seen[kH][kW] = {};
    std::vector<int> q;
    q.push_back(g.startY() * kW + g.startX());
    seen[g.startY()][g.startX()] = true;
    for (size_t i = 0; i < q.size(); i++) {
        int x = q[i] % kW, y = q[i] / kW;
        for (int d = 0; d < 8; d++) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx < 0 || ny < 0 || nx >= kW || ny >= kH || seen[ny][nx] || g.cell(nx, ny).tile != T_FLOOR) continue;
            seen[ny][nx] = true;
            q.push_back(ny * kW + nx);
        }
    }
    CHECK(seen[g.stairsY()][g.stairsX()]);
    CHECK(g.cell(g.stairsX(), g.stairsY()).obj == O_STAIRS);
    int keys = 0, doors = 0, teles = 0, enemies = 0, hearts = 0, stairs = 0;
    int vaultObjs = 0;
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) {
            const Cell &c = g.cell(x, y);
            if (x == 0 || y == 0 || x == kW - 1 || y == kH - 1) CHECK(c.tile == T_WALL);
            if (c.obj != O_NONE && !seen[y][x]) vaultObjs++;
            if (c.obj != O_NONE) CHECK(c.tile == T_FLOOR);
            if (c.obj == O_KEY) { keys++; CHECK(seen[y][x]); }
            if (c.tile == T_DOOR) doors++;
            if (c.obj == O_TELE) { teles++; CHECK(seen[y][x]); }
            if (c.obj == O_ENEMY) { enemies++; CHECK(c.val >= 1 && c.val <= 6); }
            if (c.obj == O_MENEMY) enemies++;
            if (c.obj == O_HEART) { hearts++; CHECK(c.val >= 1 && c.val <= 3); }
            if (c.obj == O_MHEART) hearts++;
            if (c.obj == O_STAIRS) stairs++;
        }
    CHECK(stairs == 1);
    CHECK(doors == keys);                    // every locked door has a key
    CHECK(doors == 0 || vaultObjs == 3);     // vault holds exactly its three objects
    CHECK(doors == 0 || n >= 6);
    CHECK(teles == 0 || (teles == 2 && n >= 4));
    CHECK(enemies >= 4 && hearts >= 4);
    CHECK(g.cell(g.startX(), g.startY()).obj == O_NONE);
}

static void testGenerator() {
    int vaults = 0, teles = 0;
    for (uint64_t seed = 1; seed <= 150; seed++) {
        Game g;
        g.newGame(seed * 7919);
        for (int n = 1; n <= kFloors; n++) {
            g.hp_ = 10; g.coins_ = 0;
            g.startFloor(n);
            checkFloor(g, n);
            for (int y = 0; y < kH; y++) for (int x = 0; x < kW; x++) {
                if (g.cell(x, y).tile == T_DOOR) vaults++;
                if (g.cell(x, y).obj == O_TELE) teles++;
            }
        }
    }
    CHECK(vaults > 100 && teles > 100);  // both features really show up
    std::printf("generator: %d vault doors, %d teleporter cells over 3000 floors\n", vaults, teles);

    // determinism
    Game a, b;
    a.newGame(42); b.newGame(42);
    a.startFloor(9); b.startFloor(9);
    bool same = true;
    for (int y = 0; y < kH; y++) for (int x = 0; x < kW; x++)
        if (a.cell(x, y).tile != b.cell(x, y).tile || a.cell(x, y).obj != b.cell(x, y).obj || a.cell(x, y).val != b.cell(x, y).val) same = false;
    CHECK(same);
}

// ---------------------------------------------------------------- bots
struct Stats {
    int floors[kFloors + 1] = {};
    int deaths[kFloors + 1] = {};
    long turns[kFloors + 1] = {};
    int stalled = 0;
};

static std::string dump(const Game &g) {
    std::stringstream ss;
    g.save(ss);
    return ss.str();
}

static void invariants(const Game &g) {
    if (g.phase() == Phase::Roll || g.phase() == Phase::ChooseDir || g.phase() == Phase::ChooseTurn || g.phase() == Phase::StairsPrompt ||
        g.phase() == Phase::TeleportPrompt) {
        CHECK(g.heroX() >= 1 && g.heroX() < kW - 1 && g.heroY() >= 1 && g.heroY() < kH - 1);
        const Cell &c = g.cell(g.heroX(), g.heroY());
        CHECK(c.tile == T_FLOOR || (c.tile == T_DOOR && g.hasKey()));
        CHECK(g.stepsLeft() >= 0 && g.stepsLeft() <= 6);
    }
    CHECK(g.maxHp() >= kStartHp && g.maxHp() <= 20 && g.charms() >= 0 && g.charms() <= 3);
}

// policy 0 = random, 1 = steer toward the stairs
static void playRun(uint64_t seed, int policy, Stats &st, bool checkSave) {
    Game g;
    g.newGame(seed);
    Rng br(seed * 31 + 5);
    int guard = 0;
    int turnsThisFloor = 0;
    while (g.phase() != Phase::Treasure && guard++ < 100000) {
        invariants(g);
        switch (g.phase()) {
        case Phase::Roll:
            if (g.canExit()) {
                st.floors[g.floorNo()]++;
                st.turns[g.floorNo()] += turnsThisFloor;
                g.exitFloor();
                if (g.died()) st.deaths[g.floorNo()]++;
                turnsThisFloor = 0;
                break;
            }
            if (turnsThisFloor > 500) {  // stalled: give up on this floor, count it
                st.stalled++;
                st.floors[g.floorNo()]++;
                g.stairsChoice(true);  // no-op unless a prompt is open
                g.hx_ = g.stairsX(); g.hy_ = g.stairsY();
                g.exitFloor();
                if (g.died()) st.deaths[g.floorNo()]++;
                turnsThisFloor = 0;
                break;
            }
            if (checkSave && br.range(20) == 0) {
                std::string s1 = dump(g);
                Game h;
                std::stringstream in(s1);
                CHECK(h.load(in));
                CHECK(dump(h) == s1);
                g = h;
            }
            turnsThisFloor++;
            g.roll();
            break;
        case Phase::ChooseDir:
        case Phase::ChooseTurn: {
            const std::vector<int> &o = g.options();
            CHECK(!o.empty());
            int pick = o[br.range((int)o.size())];
            if (policy == 1) {
                double best = -1e9;
                const double sx = g.stairsX() - g.heroX(), sy = g.stairsY() - g.heroY();
                for (size_t i = 0; i < o.size(); i++) {
                    const double s = (kDx[o[i]] * sx + kDy[o[i]] * sy) / std::sqrt(double(kDx[o[i]] * kDx[o[i]] + kDy[o[i]] * kDy[o[i]]));
                    if (s > best) { best = s; pick = o[i]; }
                }
            }
            if (g.phase() == Phase::ChooseDir && g.charms() > 0 && br.range(3) == 0) {
                g.reroll();
                break;
            }
            g.choose(pick);
            break;
        }
        case Phase::StairsPrompt: g.stairsChoice(true); if (g.died()) st.deaths[g.floorNo()]++; st.floors[g.floorNo()]++; st.turns[g.floorNo()] += turnsThisFloor; turnsThisFloor = 0; break;
        case Phase::TeleportPrompt: g.teleportChoice(br.range(2) == 0); break;
        case Phase::FloorDone: g.afterFloor(); break;
        case Phase::Shop:
            while (g.buy(SI_POTION)) {}
            g.buy(SI_MAXHP);
            g.buy(SI_CHARM);
            g.leaveShop();
            break;
        case Phase::Treasure: break;
        }
    }
    CHECK(g.phase() == Phase::Treasure);
    g.takeLog();
}

static void report(const char *name, const Stats &st) {
    std::printf("%s bot: stalled floors %d\n  floor: runs  death%%  avg turns\n", name, st.stalled);
    for (int n = 1; n <= kFloors; n += 1) {
        if (!st.floors[n]) continue;
        std::printf("  %2d: %5d  %5.1f%%  %5.1f\n", n, st.floors[n], 100.0 * st.deaths[n] / st.floors[n], double(st.turns[n]) / st.floors[n]);
    }
}

int main() {
    testMovement();
    testTally();
    testShop();
    testGenerator();
    Stats rnd, smart;
    for (uint64_t s = 1; s <= 60; s++) playRun(s * 101, 0, rnd, s <= 10);
    for (uint64_t s = 1; s <= 60; s++) playRun(s * 211, 1, smart, s <= 10);
    report("random", rnd);
    report("smart", smart);
    // corrupt saves are rejected, not crashed on
    {
        Game g;
        g.newGame(9);
        std::string s = dump(g);
        for (size_t cut = 0; cut < s.size(); cut += 37) {
            Game h;
            std::stringstream in(s.substr(0, cut));
            h.load(in);
        }
        Game h;
        std::stringstream bad("PDG1\n1 99 0 10 0 10 0 0 5 0\n");
        CHECK(!h.load(bad));
        std::stringstream junk("hello");
        CHECK(!h.load(junk));
    }
    std::printf("%ld checks, %ld failures\n", checks, fails);
    return fails ? 1 : 0;
}
