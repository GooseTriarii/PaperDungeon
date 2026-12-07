// Pencil Dungeon for PocketBook Era Color: thin InkView layer over core/pd_core.
// All rules live in the core; this file draws screens and forwards taps.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "inkview.h"
#include "pd_core.h"

using pd::Phase;

// ------------------------------------------------------------------ palette (flat, bold)
static const int C_WHITE = 0x00FFFFFF, C_BLACK = 0x00000000;
static const int C_WALL = 0x00B0B0B0, C_DOT = 0x00999999, C_TRAIL = 0x00333333, C_USED = 0x00B8B8B8;
static const int C_BTN = 0x00D8E4F0, C_GOOD = 0x00B8E0B8, C_OFF = 0x00E4E4E4, C_GOLD = 0x00F0C040;
static const int C_HEART = 0x00F0A0A0, C_RED = 0x00C03030, C_BROWN = 0x00A06A30, C_BLUE = 0x00404090, C_PANEL = 0x00E8E8E8;

static ifont *fMain = nullptr, *fSmall = nullptr, *fBig = nullptr, *fTiny = nullptr;
static int SW = 1264, SH = 1680;

// ------------------------------------------------------------------ app state
enum Screen { SC_TITLE, SC_HELP, SC_PLAY };

static pd::Game game;
static bool haveGame = false;
static Screen scr = SC_TITLE;
static int lastKey = -1;
static int partials = 0;
static bool confirmNew = false;
static std::vector<std::string> msgs;

static const char *kSavePath = STATEPATH "/pencildungeon.sav";
static const char *kSaveTmp = STATEPATH "/pencildungeon.sav.tmp";

enum {
    B_NONE = 0, B_ROLL, B_REROLL, B_EXIT, B_STAIRS_YES, B_STAIRS_NO, B_TELE_YES, B_TELE_NO, B_NEXT, B_LEAVE,
    B_MENU, B_CONTINUE, B_NEW, B_HELP, B_BACK,
    B_DIR = 20,   // + direction 0..7
    B_SHOP = 40   // + item
};
struct Btn { int x, y, w, h, id; };
static std::vector<Btn> btns;

// ------------------------------------------------------------------ drawing helpers
static void txt(int x, int y, int w, int h, const std::string &s, int align, ifont *f, int color) {
    SetFont(f, color);
    DrawTextRect(x, y, w, h, s.c_str(), align);
}

static int lines(int x, int y, int w, const std::string &s, int lineH, ifont *f, int color, int align = ALIGN_LEFT) {
    std::string cur;
    int yy = y;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == '\n') {
            if (!cur.empty()) txt(x, yy, w, lineH, cur, align | VALIGN_MIDDLE, f, color);
            yy += lineH;
            cur.clear();
        } else {
            cur += s[i];
        }
    }
    return yy;
}

static void box(int x, int y, int w, int h, int fill, int border = 3) {
    FillArea(x, y, w, h, C_BLACK);
    FillArea(x + border, y + border, w - 2 * border, h - 2 * border, fill);
}

static void button(int id, int x, int y, int w, int h, const std::string &label, int fill, bool enabled = true,
                   ifont *f = nullptr) {
    if (!f) f = fMain;
    box(x, y, w, h, enabled ? fill : C_OFF);
    const int color = enabled ? C_BLACK : 0x00888888;
    if (label.find('\n') == std::string::npos) {
        txt(x, y, w, h, label, ALIGN_CENTER | VALIGN_MIDDLE, f, color);
    } else {
        int n = 1;
        for (size_t i = 0; i < label.size(); i++)
            if (label[i] == '\n') n++;
        const int lh = (f == fBig) ? 84 : (f == fSmall) ? 42 : (f == fTiny) ? 34 : 52;
        lines(x, y + (h - n * lh) / 2, w, label, lh, f, color, ALIGN_CENTER);
    }
    if (enabled) {
        Btn b = {x, y, w, h, id};
        btns.push_back(b);
    }
}

static void fillDisc(int cx, int cy, int r, int color) {
    for (int dy = -r; dy <= r; dy++) {
        const int hw = (int)std::sqrt((double)(r * r - dy * dy) + 0.5);
        FillArea(cx - hw, cy + dy, 2 * hw + 1, 1, color);
    }
}

static void fillTri(int x1, int y1, int x2, int y2, int x3, int y3, int color) {
    const int px[3] = {x1, x2, x3}, py[3] = {y1, y2, y3};
    const int ymin = std::min(y1, std::min(y2, y3)), ymax = std::max(y1, std::max(y2, y3));
    for (int y = ymin; y <= ymax; y++) {
        const double yy = y + 0.5;
        double lo = 1e9, hi = -1e9;
        for (int i = 0; i < 3; i++) {
            const int j = (i + 1) % 3;
            const double ya = py[i], yb = py[j];
            if ((ya <= yy && yb > yy) || (yb <= yy && ya > yy)) {
                const double xx = px[i] + (yy - ya) / (yb - ya) * (px[j] - px[i]);
                lo = std::min(lo, xx);
                hi = std::max(hi, xx);
            }
        }
        if (hi >= lo) FillArea((int)lo, y, (int)(hi - lo) + 1, 1, color);
    }
}

static void fillHeart(int cx, int cy, double s, int color) {
    // Scan the right half only (x >= 0) and mirror it, so both halves are always identical.
    const int lim = (int)(1.2 * s);
    for (int py = (int)(-1.3 * s); py <= (int)(1.2 * s); py++) {
        const double y = -py / s;
        int lo = -1, hi = -1;
        for (int px = 0; px <= lim; px++) {
            const double x = px / s, a = x * x + y * y - 1;
            if (a * a * a - x * x * y * y * y <= 0) {
                if (lo < 0) lo = px;
                hi = px;
            }
        }
        if (lo < 0) continue;
        FillArea(cx + lo, cy + py, hi - lo + 1, 1, color);
        if (lo > 0) FillArea(cx - hi, cy + py, hi - lo + 1, 1, color);
        else if (hi > 0) FillArea(cx - hi, cy + py, hi, 1, color);
    }
}

static void thickLine(int x1, int y1, int x2, int y2, int color) {
    DrawLine(x1, y1, x2, y2, color);
    DrawLine(x1 + 1, y1, x2 + 1, y2, color);
    DrawLine(x1, y1 + 1, x2, y2 + 1, color);
}

// Arrow pointing in one of the 8 directions, centred on (cx, cy).
static void arrow(int cx, int cy, int d, int s, int color) {
    double ux = pd::kDx[d], uy = pd::kDy[d];
    const double n = std::sqrt(ux * ux + uy * uy);
    ux /= n;
    uy /= n;
    const double vx = -uy, vy = ux;
    fillTri((int)(cx + ux * s), (int)(cy + uy * s), (int)(cx - ux * s * 0.6 + vx * s * 0.85),
            (int)(cy - uy * s * 0.6 + vy * s * 0.85), (int)(cx - ux * s * 0.6 - vx * s * 0.85),
            (int)(cy - uy * s * 0.6 - vy * s * 0.85), color);
}

// ------------------------------------------------------------------ icons (drawn in code, centred at cx, cy, radius R)
static void iconCoin(int cx, int cy, int R) {
    fillDisc(cx, cy, R, C_BLACK);
    fillDisc(cx, cy, R * 6 / 10, C_GOLD);
    fillDisc(cx, cy, R * 25 / 100, C_BLACK);
}

static void iconChest(int cx, int cy, int R, bool used, const std::string &label) {
    const int w = 2 * R, h = R * 14 / 10;
    const int x = cx - R, y = cy - h / 2;
    box(x, y, w, h, used ? C_USED : C_BROWN, 3);
    FillArea(x, y + h / 3, w, 3, C_BLACK);
    if (!used) FillArea(cx - 4, y + h / 3 - 3, 8, 12, C_GOLD);
    if (used && !label.empty()) txt(x, y + h / 3, w, h - h / 3, label, ALIGN_CENTER | VALIGN_MIDDLE, fTiny, C_BLACK);
}

static void iconEnemy(int cx, int cy, int R, bool used, const std::string &label) {
    const int body = used ? C_USED : C_BLACK;
    for (int i = -1; i <= 1; i++) {
        thickLine(cx - R, cy + i * R / 2, cx + R, cy + i * R / 2 - (i == 0 ? 0 : 0), body);
    }
    fillDisc(cx, cy, R * 7 / 10, body);
    txt(cx - R, cy - R, 2 * R, 2 * R, label, ALIGN_CENTER | VALIGN_MIDDLE, fTiny, used ? 0x00444444 : C_WHITE);
}

static void iconHeart(int cx, int cy, int R, bool used, const std::string &label) {
    const double s = R * 0.92;
    fillHeart(cx, cy + (int)(s * 0.1), s, C_BLACK);
    fillHeart(cx, cy + (int)(s * 0.1), s * 0.78, used ? C_USED : C_HEART);
    txt(cx - R, cy - R, 2 * R, 2 * R, label, ALIGN_CENTER | VALIGN_MIDDLE, fTiny, used ? 0x00444444 : C_BLACK);
}

static void iconWeb(int cx, int cy, int R, bool used) {
    const int col = used ? C_DOT : C_BLACK;
    for (int d = 0; d < 8; d++) {
        const double a = d * 3.14159265 / 4;
        thickLine(cx, cy, cx + (int)(std::cos(a) * R), cy + (int)(std::sin(a) * R), col);
    }
    for (int ring = 1; ring <= 2; ring++) {
        const double rr = R * (ring == 1 ? 0.45 : 0.85);
        for (int d = 0; d < 8; d++) {
            const double a1 = d * 3.14159265 / 4, a2 = (d + 1) * 3.14159265 / 4;
            DrawLine(cx + (int)(std::cos(a1) * rr), cy + (int)(std::sin(a1) * rr), cx + (int)(std::cos(a2) * rr),
                     cy + (int)(std::sin(a2) * rr), col);
        }
    }
}

static void iconStairs(int cx, int cy, int R) {
    const int step = R * 2 / 3;
    for (int i = 0; i < 3; i++) {
        const int w = step * (i + 1), h = step;
        FillArea(cx - R + R / 6, cy + R * 2 / 3 - h * (i + 1), w, h, C_BLACK);
    }
    FillArea(cx - R, cy + R * 2 / 3, 2 * R, 3, C_BLACK);
}

static void iconKey(int cx, int cy, int R) {
    fillDisc(cx - R / 2, cy, R / 2, C_BLACK);
    fillDisc(cx - R / 2, cy, R / 4, C_WHITE);
    FillArea(cx - R / 2, cy - 3, R + R / 2, 6, C_BLACK);
    FillArea(cx + R * 6 / 10, cy, 5, R / 2, C_BLACK);
    FillArea(cx + R * 1 / 10, cy, 5, R / 3, C_BLACK);
}

static void iconTele(int cx, int cy, int R) {
    for (int i = 0; i < 3; i++) {
        DrawCircle(cx, cy, R - i * R / 3, C_BLUE);
        DrawCircle(cx, cy, R - i * R / 3 - 1, C_BLUE);
    }
    fillDisc(cx, cy, 3, C_BLUE);
}

static void iconHero(int cx, int cy, int R) {
    fillDisc(cx, cy, R, C_BLACK);
    fillDisc(cx, cy, R - 4, C_WHITE);
    fillDisc(cx - R / 3, cy - R / 4, R / 8 + 1, C_BLACK);
    fillDisc(cx + R / 3, cy - R / 4, R / 8 + 1, C_BLACK);
    for (int dx = -R / 2; dx <= R / 2; dx++) {
        const int dy = (int)(R / 4.0 * (1.0 - (double)(dx * dx) / (R * R / 4.0)));
        FillArea(cx + dx, cy + R / 5 + dy, 1, 3, C_BLACK);
    }
}

// ------------------------------------------------------------------ map
static int CS = 64, MX = 24, MY = 66;

static void drawCell(int x, int y) {
    const pd::Cell &c = game.cell(x, y);
    const int px = MX + x * CS, py = MY + y * CS, cx = px + CS / 2, cy = py + CS / 2, R = CS * 38 / 100;
    if (c.tile == pd::T_WALL) {
        FillArea(px + 2, py + 2, CS - 4, CS - 4, C_WALL);
        return;
    }
    if (c.tile == pd::T_DOOR) {
        FillArea(px + 2, py + 2, CS - 4, CS - 4, game.hasKey() ? 0x00E0D0A8 : C_BROWN);
        fillDisc(cx, cy - 4, 7, C_BLACK);
        FillArea(cx - 3, cy, 6, 14, C_BLACK);
        return;
    }
    if (c.trail) fillDisc(cx, cy, 7, C_TRAIL);
    else fillDisc(cx, cy, 2, C_DOT);
    const std::string lab = c.used ? std::to_string(c.rev) : "";
    switch (c.obj) {
    case pd::O_COIN: if (!c.used) iconCoin(cx, cy, R * 8 / 10); break;
    case pd::O_CHEST: iconChest(cx, cy, R, c.used, lab); break;
    case pd::O_ENEMY: iconEnemy(cx, cy, R, c.used, std::to_string(c.val)); break;
    case pd::O_MENEMY: iconEnemy(cx, cy, R, c.used, c.used ? lab : "?"); break;
    case pd::O_HEART: iconHeart(cx, cy, R, c.used, std::to_string(c.val)); break;
    case pd::O_MHEART: iconHeart(cx, cy, R, c.used, c.used ? lab : "?"); break;
    case pd::O_WEB: iconWeb(cx, cy, R, c.used); break;
    case pd::O_STAIRS: iconStairs(cx, cy, R); break;
    case pd::O_KEY: if (!c.used) iconKey(cx, cy, R); break;
    case pd::O_TELE: iconTele(cx, cy, R); break;
    default: break;
    }
}

static void drawMap() {
    for (int y = 0; y < pd::kH; y++)
        for (int x = 0; x < pd::kW; x++) drawCell(x, y);
    // start marker, then the hero on top
    {
        const int cx = MX + game.startX() * CS + CS / 2, cy = MY + game.startY() * CS + CS / 2;
        DrawCircle(cx, cy, CS * 3 / 10, C_BLACK);
        DrawCircle(cx, cy, CS * 3 / 10 - 1, C_BLACK);
    }
    iconHero(MX + game.heroX() * CS + CS / 2, MY + game.heroY() * CS + CS / 2, CS * 4 / 10);
    // direction markers the player can tap
    if (game.phase() == Phase::ChooseDir || game.phase() == Phase::ChooseTurn) {
        const std::vector<int> &o = game.options();
        for (size_t i = 0; i < o.size(); i++) {
            const int d = o[i];
            const int x = game.heroX() + pd::kDx[d], y = game.heroY() + pd::kDy[d];
            const int px = MX + x * CS, py = MY + y * CS;
            FillArea(px + 4, py + 4, CS - 8, CS - 8, C_GOOD);
            arrow(px + CS / 2, py + CS / 2, d, CS * 3 / 10, C_BLACK);
            Btn b = {px, py, CS, CS, B_DIR + d};
            btns.push_back(b);
        }
    }
}

// ------------------------------------------------------------------ game screen
static void drawCompass(int x0, int y0, int cell) {
    const bool choosing = game.phase() == Phase::ChooseDir || game.phase() == Phase::ChooseTurn;
    for (int ry = 0; ry < 3; ry++)
        for (int rx = 0; rx < 3; rx++) {
            const int x = x0 + rx * cell, y = y0 + ry * cell;
            if (rx == 1 && ry == 1) continue;
            int d = -1;
            for (int k = 0; k < 8; k++)
                if (pd::kDx[k] == rx - 1 && pd::kDy[k] == ry - 1) d = k;
            bool on = false;
            if (choosing) {
                const std::vector<int> &o = game.options();
                for (size_t i = 0; i < o.size(); i++)
                    if (o[i] == d) on = true;
            }
            box(x + 3, y + 3, cell - 6, cell - 6, on ? C_GOOD : C_OFF);
            arrow(x + cell / 2, y + cell / 2, d, cell / 4, on ? C_BLACK : 0x00BBBBBB);
            if (on) {
                Btn b = {x, y, cell, cell, B_DIR + d};
                btns.push_back(b);
            }
        }
    const int cx = x0 + cell, cy = y0 + cell;
    if (game.phase() == Phase::Roll && !game.canExit()) {
        button(B_ROLL, cx + 3, cy + 3, cell - 6, cell - 6, "ROLL", C_GOLD, true, fMain);
    } else if (game.phase() == Phase::Roll) {
        button(B_ROLL, cx + 3, cy + 3, cell - 6, cell - 6, "ROLL", C_GOLD, true, fMain);
    } else {
        box(cx + 3, cy + 3, cell - 6, cell - 6, C_WHITE);
        if (game.lastRoll() > 0) {
            txt(cx, cy, cell, cell * 2 / 3, std::to_string(game.lastRoll()), ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
            txt(cx, cy + cell * 2 / 3, cell, cell / 3, (game.lastRoll() & 1) ? "diagonal" : "straight", ALIGN_CENTER | VALIGN_MIDDLE, fTiny, C_BLACK);
        }
    }
}

static void numBox(int x, int y, int w, int h, int v, bool show = true) {
    box(x, y, w, h, C_PANEL, 3);
    if (show) txt(x, y, w - 14, h, std::to_string(v), ALIGN_RIGHT | VALIGN_MIDDLE, fMain, C_BLACK);
}

static void drawTally(int x0, int y0, int w, bool end) {
    const pd::Tally &t = game.tally();
    const int lab = 96, cw = (w - lab) / 4, rh = 56, hh = 40;
    const char *heads[4] = {"Start", "+", "-", "End"};
    for (int i = 0; i < 4; i++) txt(x0 + lab + i * cw, y0, cw, hh, heads[i], ALIGN_CENTER | VALIGN_MIDDLE, fSmall, C_BLACK);
    txt(x0, y0 + hh, lab, rh, "HP", ALIGN_LEFT | VALIGN_MIDDLE, fMain, C_BLACK);
    txt(x0, y0 + hh + rh, lab, rh, "Coin", ALIGN_LEFT | VALIGN_MIDDLE, fSmall, C_BLACK);
    const int hpv[3] = {t.hp0, t.hpPlus, t.hpMinus}, cv[3] = {t.c0, t.cPlus, t.cMinus};
    for (int i = 0; i < 3; i++) {
        numBox(x0 + lab + i * cw + 2, y0 + hh, cw - 4, rh - 4, hpv[i]);
        numBox(x0 + lab + i * cw + 2, y0 + hh + rh, cw - 4, rh - 4, cv[i]);
    }
    numBox(x0 + lab + 3 * cw + 2, y0 + hh, cw - 4, rh - 4, t.hpEnd, end);
    numBox(x0 + lab + 3 * cw + 2, y0 + hh + rh, cw - 4, rh - 4, t.cEnd, end);
}

static void drawPlay() {
    // header
    txt(24, 6, 520, 56, "Floor " + std::to_string(game.floorNo()) + " / " + std::to_string(pd::kFloors), ALIGN_LEFT | VALIGN_MIDDLE, fMain, C_BLACK);
    std::string st = "Max HP " + std::to_string(game.maxHp());
    if (game.charms() > 0) st += "   Charms " + std::to_string(game.charms());
    if (game.hasKey()) st += "   Key";
    txt(380, 6, SW - 380 - 220, 56, st, ALIGN_RIGHT | VALIGN_MIDDLE, fSmall, C_BLACK);
    button(B_MENU, SW - 190, 8, 166, 52, "Menu", C_BTN, true, fSmall);

    drawMap();

    const int y0 = MY + CS * pd::kH + 10;
    const int compass = std::min(120, (SH - y0 - 8) / 3);
    const int cx0 = SW - 16 - compass * 3;
    const int panelW = cx0 - 16 - 16;
    drawTally(16, y0, panelW, false);

    // messages
    int my = y0 + 40 + 56 * 2 + 6;
    for (size_t i = 0; i < msgs.size(); i++) txt(16, my + (int)i * 40, panelW, 40, msgs[i], ALIGN_LEFT | VALIGN_MIDDLE, fSmall, C_BLACK);
    my += 3 * 40 + 4;

    const Phase ph = game.phase();
    const int bh = SH - 8 - my;
    if (ph == Phase::Roll && game.canExit()) {
        button(B_EXIT, 16, my, panelW, bh, "Take the stairs", C_GOOD, true, fMain);
    } else if (ph == Phase::StairsPrompt) {
        button(B_STAIRS_YES, 16, my, panelW / 2 - 6, bh, "Take stairs", C_GOOD, true, fMain);
        button(B_STAIRS_NO, 16 + panelW / 2 + 6, my, panelW / 2 - 6, bh, "Keep going", C_BTN, true, fMain);
    } else if (ph == Phase::TeleportPrompt) {
        button(B_TELE_YES, 16, my, panelW / 2 - 6, bh, "Teleport", C_GOOD, true, fMain);
        button(B_TELE_NO, 16 + panelW / 2 + 6, my, panelW / 2 - 6, bh, "Skip it", C_BTN, true, fMain);
    } else if (ph == Phase::ChooseDir && game.charms() > 0) {
        button(B_REROLL, 16, my, panelW, bh, "Use charm: reroll (" + std::to_string(game.charms()) + ")", C_BTN, true, fSmall);
    } else if (ph == Phase::ChooseDir) {
        txt(16, my, panelW, bh, "Pick a direction", ALIGN_LEFT | VALIGN_MIDDLE, fMain, C_BLACK);
    } else if (ph == Phase::ChooseTurn) {
        txt(16, my, panelW, bh, "Hit a wall: pick a turn", ALIGN_LEFT | VALIGN_MIDDLE, fMain, C_BLACK);
    }
    drawCompass(cx0, SH - 8 - compass * 3, compass);
}

// ------------------------------------------------------------------ other screens
static void drawFloorDone() {
    const bool died = game.died();
    txt(0, 80, SW, 110, died ? "You fell on floor " + std::to_string(game.floorNo()) : "Floor " + std::to_string(game.floorNo()) + " cleared!",
        ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    drawTally(60, 260, SW - 120, true);
    if (died) {
        lines(60, 520, SW - 120, "Your HP ended below zero.\nTally a death on the tombstone.\nNext floor: 10 HP and 0 coins.", 60, fMain, C_BLACK, ALIGN_CENTER);
        txt(0, 760, SW, 80, "Deaths: " + std::to_string(game.deaths()), ALIGN_CENTER | VALIGN_MIDDLE, fMain, C_BLACK);
    } else {
        std::string s = "HP carries over: " + std::to_string(game.carryHp()) + " / " + std::to_string(game.maxHp()) +
                        "\nCoins carry over: " + std::to_string(game.carryCoins());
        lines(60, 520, SW - 120, s, 60, fMain, C_BLACK, ALIGN_CENTER);
    }
    const bool last = game.floorNo() >= pd::kFloors;
    const bool shop = game.floorNo() % pd::kShopEvery == 0 && !died && !last;
    button(B_NEXT, 120, SH - 360, SW - 240, 200, last ? "Enter the Treasure Room" : shop ? "Visit the shop" : "Next floor", C_GOOD, true, fBig);
}

static void drawShop() {
    txt(0, 60, SW, 110, "Shop", ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    txt(0, 190, SW, 70, "HP " + std::to_string(game.carryHp()) + " / " + std::to_string(game.maxHp()) + "     Coins " + std::to_string(game.carryCoins()),
        ALIGN_CENTER | VALIGN_MIDDLE, fMain, C_BLACK);
    struct Item { const char *name, *desc; };
    const Item items[pd::SI_COUNT] = {
        {"Potion", "Heal 3 HP"},
        {"Heart Vial", "Max HP +2, heal 2"},
        {"Lucky Charm", "Reroll a move roll (hold 3)"},
    };
    int y = 300;
    for (int i = 0; i < pd::SI_COUNT; i++) {
        const bool ok = game.shopAvailable(i);
        std::string label = std::string(items[i].name) + "   " + std::to_string(game.shopPrice(i)) + " coins\n" + items[i].desc;
        button(B_SHOP + i, 80, y, SW - 160, 220, label, C_BTN, ok, fMain);
        y += 250;
    }
    button(B_LEAVE, 120, SH - 260, SW - 240, 170, "Leave the shop", C_GOOD, true, fBig);
}

static void drawTreasure() {
    txt(0, 80, SW, 110, "Treasure Room!", ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    iconCoin(SW / 2 - 200, 330, 60);
    iconHeart(SW / 2, 330, 70, false, "");
    iconChest(SW / 2 + 200, 330, 60, false, "");
    std::string s = "You cleared all " + std::to_string(pd::kFloors) + " floors.\n\nDeaths: " + std::to_string(game.deaths()) +
                    "\nFinal coins: " + std::to_string(game.carryCoins()) + "\nFinal HP: " + std::to_string(game.carryHp()) + " / " + std::to_string(game.maxHp());
    lines(60, 480, SW - 120, s, 70, fMain, C_BLACK, ALIGN_CENTER);
    button(B_NEW, 120, SH - 360, SW - 240, 200, "New dungeon", C_GOOD, true, fBig);
}

static void drawTitle() {
    txt(0, 90, SW, 130, "PENCIL", ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    txt(0, 200, SW, 130, "DUNGEON", ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    txt(0, 330, SW, 60, "a dice-and-pencil crawl", ALIGN_CENTER | VALIGN_MIDDLE, fSmall, C_BLACK);
    const int by = 470, step = SW / 8;
    iconHero(step, by, 34);
    iconCoin(step * 2, by, 28);
    iconHeart(step * 3, by, 32, false, "2");
    iconEnemy(step * 4, by, 32, false, "4");
    iconWeb(step * 5, by, 32, false);
    iconKey(step * 6, by, 30);
    iconStairs(step * 7, by, 30);
    int y = 620;
    if (haveGame) {
        button(B_CONTINUE, 150, y, SW - 300, 170, "Continue", C_GOOD, true, fBig);
        y += 210;
    }
    button(B_NEW, 150, y, SW - 300, 170, confirmNew ? "Tap again to erase\nthe current run" : "New dungeon", C_BTN, true, confirmNew ? fMain : fBig);
    y += 210;
    button(B_HELP, 150, y, SW - 300, 170, "How to play", C_BTN, true, fBig);
    if (haveGame) {
        txt(0, SH - 140, SW, 60, "Floor " + std::to_string(game.floorNo()) + "   Deaths " + std::to_string(game.deaths()), ALIGN_CENTER | VALIGN_MIDDLE, fSmall, C_BLACK);
    }
}

static void drawHelp() {
    txt(0, 40, SW, 100, "How to play", ALIGN_CENTER | VALIGN_MIDDLE, fBig, C_BLACK);
    const char *text =
        "Tap ROLL. Odd roll: move diagonally.\n"
        "Even roll: move straight. Pick a direction;\n"
        "you must pick one that fits the whole move.\n"
        "Keep going straight until a wall: then turn.\n"
        "You may only turn back if it is the only way.\n"
        "\n"
        "You touch every object you cross.\n"
        "Coin +1.  Chest +1 to 6 coins.\n"
        "Enemy: lose its number in HP (? = roll).\n"
        "Heart: gain its number (? = roll).\n"
        "Spiderweb: stops you, lose 1 to 6 coins.\n"
        "Key opens the locked vault door.\n"
        "Teleporters: first touch is forced,\n"
        "after that you may skip them.\n"
        "\n"
        "Stairs: land on or next to them (or cross\n"
        "them) to leave. HP is totalled when you\n"
        "leave: start + hearts - enemies, max 10.\n"
        "Below 0: a death, restart at 10 HP, 0 coins.\n"
        "Shops after floors 5, 10, 15. 20 floors.";
    lines(50, 150, SW - 100, text, 56, fSmall, C_BLACK);
    button(B_BACK, 150, SH - 220, SW - 300, 150, "Back", C_GOOD, true, fBig);
}

// ------------------------------------------------------------------ saving
static bool saveGame() {
    if (!haveGame) return false;
    std::stringstream ss;
    if (!game.save(ss)) return false;
    std::ofstream f(kSaveTmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << ss.str();
    f.close();
    if (!f) return false;
    return std::rename(kSaveTmp, kSavePath) == 0;
}

static bool loadGame() {
    std::ifstream f(kSavePath, std::ios::binary);
    if (!f) return false;
    pd::Game g;
    if (!g.load(f)) return false;
    game = g;
    return true;
}

// ------------------------------------------------------------------ rendering
static void pump() {
    std::vector<std::string> m = game.takeLog();
    for (size_t i = 0; i < m.size(); i++) msgs.push_back(m[i]);
    while (msgs.size() > 3) msgs.erase(msgs.begin());
}

static int screenKey() { return scr == SC_PLAY ? 10 + (int)game.phase() : (int)scr; }

static void render() {
    btns.clear();
    SW = ScreenWidth();
    SH = ScreenHeight();
    CS = (SW - 32) / pd::kW;
    MX = (SW - CS * pd::kW) / 2;
    ClearScreen();
    if (scr == SC_TITLE) {
        drawTitle();
    } else if (scr == SC_HELP) {
        drawHelp();
    } else {
        switch (game.phase()) {
        case Phase::FloorDone: drawFloorDone(); break;
        case Phase::Shop: drawShop(); break;
        case Phase::Treasure: drawTreasure(); break;
        default: drawPlay(); break;
        }
    }
    const int key = screenKey();
    if (key != lastKey || ++partials >= 8) {
        FullUpdate();  // new screen (or periodically): clear ghosting
        partials = 0;
    } else {
        PartialUpdate(0, 0, SW, SH);
    }
    lastKey = key;
}

static uint64_t newSeed() { return ((uint64_t)std::time(nullptr) << 20) ^ (uint64_t)std::clock() ^ 0x5DEECE66Dull; }

static void onButton(int id) {
    if (id != B_NEW) confirmNew = false;
    if (id >= B_DIR && id < B_DIR + 8) {
        game.choose(id - B_DIR);
        pump();
        saveGame();
        return;
    }
    if (id >= B_SHOP && id < B_SHOP + pd::SI_COUNT) {
        game.buy(id - B_SHOP);
        saveGame();
        return;
    }
    switch (id) {
    case B_ROLL:
        msgs.clear();
        game.roll();
        pump();
        saveGame();
        break;
    case B_REROLL:
        game.reroll();
        pump();
        break;
    case B_EXIT:
        game.exitFloor();
        saveGame();
        break;
    case B_STAIRS_YES:
    case B_STAIRS_NO:
        game.stairsChoice(id == B_STAIRS_YES);
        pump();
        saveGame();
        break;
    case B_TELE_YES:
    case B_TELE_NO:
        game.teleportChoice(id == B_TELE_YES);
        pump();
        saveGame();
        break;
    case B_NEXT:
        game.afterFloor();
        msgs.clear();
        pump();
        saveGame();
        break;
    case B_LEAVE:
        game.leaveShop();
        msgs.clear();
        saveGame();
        break;
    case B_MENU: scr = SC_TITLE; break;
    case B_CONTINUE: scr = SC_PLAY; break;
    case B_HELP: scr = SC_HELP; break;
    case B_BACK: scr = SC_TITLE; break;
    case B_NEW:
        if (haveGame && game.phase() != Phase::Treasure && scr == SC_TITLE && !confirmNew) {
            confirmNew = true;
            break;
        }
        confirmNew = false;
        game.newGame(newSeed());
        haveGame = true;
        msgs.clear();
        pump();
        saveGame();
        scr = SC_PLAY;
        break;
    }
}

static int handler(int type, int par1, int par2) {
    switch (type) {
    case EVT_INIT:
        SetOrientation(0);             // lock portrait
        SetPanelType(PANEL_DISABLED);  // no system status bar overlapping the layout
        fMain = OpenFont("LiberationSans", 44, 1);
        fSmall = OpenFont("LiberationSans", 36, 1);
        fBig = OpenFont("LiberationSans", 72, 1);
        fTiny = OpenFont("LiberationSans", 28, 1);
        if (loadGame()) {
            haveGame = true;
            msgs.push_back("Run resumed");
        }
        scr = SC_TITLE;
        break;
    case EVT_ORIENTATION:
    case EVT_SHOW:
        lastKey = -1;  // force a full refresh
        render();
        break;
    case EVT_POINTERUP:
        for (size_t i = 0; i < btns.size(); i++) {
            const Btn &b = btns[i];
            if (par1 >= b.x && par1 < b.x + b.w && par2 >= b.y && par2 < b.y + b.h) {
                onButton(b.id);
                render();
                break;
            }
        }
        break;
    case EVT_KEYPRESS:
        if (par1 == IV_KEY_PREV || par1 == IV_KEY_HOME || par1 == IV_KEY_BACK) CloseApp();
        break;
    case EVT_EXIT:
        saveGame();
        if (fMain) CloseFont(fMain);
        if (fSmall) CloseFont(fSmall);
        if (fBig) CloseFont(fBig);
        if (fTiny) CloseFont(fTiny);
        break;
    }
    return 0;
}

int main(int, char **) {
    InkViewMain(handler);
    return 0;
}
