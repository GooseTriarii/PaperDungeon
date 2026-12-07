// Pencil Dungeon core: portable C++11 rules and floor generator, no InkView.
// A clone of the dice-and-pencil dungeon crawl rules; see CLAUDE.md for the rule summary.
#pragma once
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace pd {

const int kW = 19;          // grid size including the outer wall ring
const int kH = 19;
const int kFloors = 20;
const int kShopEvery = 5;   // a shop after floors 5, 10, 15
const int kStartHp = 10;

enum Tile : uint8_t { T_FLOOR, T_WALL, T_DOOR };
enum Obj : uint8_t { O_NONE, O_COIN, O_CHEST, O_ENEMY, O_MENEMY, O_HEART, O_MHEART, O_WEB, O_STAIRS, O_KEY, O_TELE };

struct Cell {
    uint8_t tile = T_WALL;
    uint8_t obj = O_NONE;
    uint8_t val = 0;      // printed strength / heart amount (0 for mystery objects)
    uint8_t rev = 0;      // value rolled when a mystery object or chest was used
    bool used = false;
    bool trail = false;   // path dot drawn here
};

// 8 directions, clockwise from north. Even index = orthogonal, odd = diagonal.
extern const int kDx[8];
extern const int kDy[8];

enum class Phase { Roll, ChooseDir, ChooseTurn, StairsPrompt, TeleportPrompt, FloorDone, Shop, Treasure };

enum ShopItem { SI_POTION, SI_MAXHP, SI_CHARM, SI_COUNT };

struct Tally {
    int hp0 = 0, hpPlus = 0, hpMinus = 0, hpEnd = 0;
    int c0 = 0, cPlus = 0, cMinus = 0, cEnd = 0;
};

class Rng {
public:
    explicit Rng(uint64_t s = 1) : s_(s ? s : 0x9E3779B97F4A7C15ull) {}
    uint64_t next() {
        s_ ^= s_ >> 12; s_ ^= s_ << 25; s_ ^= s_ >> 27;
        return s_ * 0x2545F4914F6CDD1Dull;
    }
    int range(int n) { return n <= 1 ? 0 : (int)((next() >> 11) % (uint64_t)n); }  // 0..n-1
    int d6() { return 1 + range(6); }
    uint64_t state() const { return s_; }
    void setState(uint64_t s) { s_ = s ? s : 1; }
private:
    uint64_t s_;
};

class Game {
public:
    // ---- run control
    void newGame(uint64_t seed);
    bool save(std::ostream &o) const;     // only valid in Roll / FloorDone / Shop / Treasure phases
    bool load(std::istream &i);

    // ---- queries
    Phase phase() const { return phase_; }
    int floorNo() const { return floor_; }
    int deaths() const { return deaths_; }
    int maxHp() const { return maxHp_; }
    int charms() const { return charms_; }
    bool hasKey() const { return hasKey_; }
    const Cell &cell(int x, int y) const { return g_[y][x]; }
    int heroX() const { return hx_; }
    int heroY() const { return hy_; }
    int startX() const { return sx_; }
    int startY() const { return sy_; }
    int stairsX() const { return stx_; }
    int stairsY() const { return sty_; }
    int lastRoll() const { return roll_; }
    int stepsLeft() const { return steps_; }
    const Tally &tally() const { return t_; }
    bool died() const { return died_; }
    int teleX(int i) const { return tx_[i]; }
    int teleY(int i) const { return ty_[i]; }
    int carryHp() const { return hp_; }         // HP / coins carried between floors (shop, treasure room)
    int carryCoins() const { return coins_; }
    const std::vector<int> &options() const { return opts_; }   // valid directions in ChooseDir / ChooseTurn
    bool canExit() const;                                       // Roll phase and on/adjacent to the stairs
    int shopPrice(int item) const;
    bool shopAvailable(int item) const;
    std::vector<std::string> takeLog();                         // messages since the last call

    // ---- actions
    void roll();                       // Roll -> ChooseDir (or the move ends if boxed in)
    void choose(int dir);              // ChooseDir / ChooseTurn
    bool reroll();                     // ChooseDir only, spends a charm
    void stairsChoice(bool exitNow);   // StairsPrompt
    void teleportChoice(bool use);     // TeleportPrompt
    void exitFloor();                  // Roll phase, canExit(): totals the tally -> FloorDone
    void afterFloor();                 // FloorDone -> Shop / next floor / Treasure
    bool buy(int item);                // Shop phase
    void leaveShop();                  // Shop -> next floor

    // ---- exposed for tests
    void startFloor(int n);
    uint64_t seed() const { return seed_; }

private:
    bool open(int x, int y) const;
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < kW && y < kH; }
    void genFloor(int n);
    bool tryGen(int n, Rng &r);
    int bfs(int dist[kH][kW]) const;   // 8-neighbour flood from the start over floor cells; returns reach count
    void doTeleport(int from);
    void finishFloor();
    void computeOptions();
    void advance();
    void interact(int x, int y);
    void endTurn();
    void log(const std::string &s) { log_.push_back(s); }
    int d6() { return rng_.d6(); }

    Cell g_[kH][kW];
    Phase phase_ = Phase::Roll;
    uint64_t seed_ = 1;
    Rng rng_;                 // dice only; floors are generated from seed_ and floor number
    int floor_ = 1, deaths_ = 0, maxHp_ = kStartHp, charms_ = 0;
    int hp_ = kStartHp, coins_ = 0;   // carried into the current floor
    Tally t_;
    bool died_ = false;
    int hx_ = 0, hy_ = 0, sx_ = 0, sy_ = 0, stx_ = 0, sty_ = 0;
    int tx_[2] = {-1, -1}, ty_[2] = {-1, -1};
    bool teleUsed_ = false;
    bool hasKey_ = false;
    int roll_ = 0, steps_ = 0, dir_ = -1, prevDir_ = -1;
    bool diag_ = false;
    std::vector<int> opts_;
    std::vector<std::string> log_;
    int pendingTele_ = -1;    // index of the teleporter entered while a prompt is open
};

}  // namespace pd
