#include "core/AutoTest.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "core/AddOns.h"
#include "core/Lang.h"

namespace vicex::autotest {
namespace {

constexpr double kStableMs = 8000.0;       // playing this long before the first option
constexpr double kHoldMs = 3000.0;         // an option stays on this long
constexpr double kHoldAloneMs = 15000.0;   // and this long when it's tried again
constexpr double kMostMs = 9000.0;         // the longest wait for what it should change
constexpr double kAfterMs = 1200.0;        // looked at this long once it's off again
constexpr double kReadyMs = 45000.0;       // to have everything as the next one needs it
constexpr double kAskAgainMs = 4000.0;
constexpr double kStillMs = 1000.0;        // no updates for this long: the test waits
constexpr double kFrozenMs = 45000.0;      // the game's updates stopped for this long
constexpr double kFarFromHome = 150.0;     // metres
constexpr double kMenuCostMs = 8000.0, kMenuSettleMs = 2000.0;
constexpr int kMenuRounds = 3, kMenuRoundsLong = 14;
constexpr double kMenuCostLongMs = 4000.0;  // short, so what the game does by itself changes little within a round
constexpr int kHalfDraws = 30;  // a second
constexpr long long kSuspectSeconds = 20;  // how long before the end an option can still be its cause

constexpr const char* kGod = "Player/God mode";

bool StartsWith(const std::string& text, const std::string& head) { return text.rfind(head, 0) == 0; }
bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

std::string Trim(std::string text) {
    const auto from = text.find_first_not_of(" \t\r");
    if (from == std::string::npos) return {};
    return text.substr(from, text.find_last_not_of(" \t\r") - from + 1);
}

// One line of the log can't have the marks that split it.
std::string Clean(std::string text) {
    std::replace_if(text.begin(), text.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
    return text;
}

std::vector<std::string> Split(const std::string& text, char mark) {
    std::vector<std::string> parts;
    for (std::size_t from = 0;;) {
        const std::size_t to = text.find(mark, from);
        parts.push_back(text.substr(from, to - from));
        if (to == std::string::npos) return parts;
        from = to + 1;
    }
}

std::string Line(const char* kind, const Case& test) {
    return std::string(kind) + "\t" + std::to_string(test.round) + "\t" + Clean(test.key) + "\t" + Clean(test.value);
}

std::string Number(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f", value);
    return text;
}

// And those that say it had nothing to work on.
bool AsksForMore(const std::string& text) {
    for (const char* word : {"doesn't have that one", "Not while", "Not during", "Get in", "get in", "first", "aim at", "Aim at", "No ", "no ", "Nothing", "nothing", "empty", "not in", "You're not", "need"}) {
        if (Has(text, word)) return true;
    }
    return false;
}

bool NeedsVehicle(const std::string& key) {
    for (const char* page : {"Vehicles/", "Radio/", "Parts/", "Saved vehicles/", "Fuel & engine/", "Sandbox/Ejector seat", "Display/Speedometer"}) {
        if (StartsWith(key, page)) return true;
    }
    return false;
}
// The stars are left alone while these are tried.
bool AboutPolice(const std::string& key) { return StartsWith(key, "Police/") || Has(key, "anted") || Has(key, "Survive the police"); }

const char* WhyLeft(const std::string& key, IGame& game, const Orders& orders) {
    if (!AddOnMayUse(key)) return "the menu's own, or it uses the keyboard or the clipboard";
    for (const char* typed : {"Name ", "To coordinates", "Set cash", "Set bank money", "Search"}) {
        if (Has(key, typed)) return "it asks you to type";
    }
    if (key == "On now/Turn everything off") return "the menu's own";
    if (StartsWith(key, "Not available here/")) return "this game build doesn't have it";
    if (!orders.saves && game.KeepsInSave(key)) return "it stays in the save";
    if (!orders.saves && StartsWith(key, "Missions/")) return "it changes the story";
    return nullptr;
}

}  // namespace

bool SoundsWrong(const std::string& line) {
    if (Has(line, "doesn't have that one")) return false;  // a livery this vehicle doesn't come with
    for (const char* word : {"ouldn't", "faulted", "failed", "didn't", "isn't what", "aren't what", "nobody came", "doesn't", "wasn't found"}) {
        if (Has(line, word)) return true;
    }
    return false;
}

// ---------- What to try ----------

Orders ReadOrders(const std::string& text) {
    Orders orders;
    for (const std::string& line : Split(text, '\n')) {
        const auto at = line.find('=');
        if (at == std::string::npos || line[0] == '#') continue;
        const std::string name = Trim(line.substr(0, at)), value = Trim(line.substr(at + 1));
        if (name == "only" && !value.empty()) orders.only.push_back(value);
        if (name == "saves") orders.saves = value == "yes";
        if (name == "vehicles") orders.everyVehicle = value == "all";
        if (name == "menu") {
            orders.menuCost = value != "no";
            orders.menuCostLong = value == "long";
        }
    }
    return orders;
}

std::vector<std::string> SomeOf(const std::vector<std::string>& options) {
    constexpr std::size_t kAll = 6;
    std::vector<std::size_t> picks;
    if (options.size() <= kAll) {
        for (std::size_t i = 0; i < options.size(); ++i) picks.push_back(i);
    } else {
        picks = {0, 1, options.size() / 2, options.size() - 1};
    }
    std::vector<std::string> some;
    // The first is what it's at already: it goes last, so choosing it does something.
    for (std::size_t i = 1; i <= picks.size(); ++i) {
        const std::string& name = options[picks[i % picks.size()]];
        if (std::find(some.begin(), some.end(), name) == some.end()) some.push_back(name);
    }
    return some;
}

Plan MakePlan(const Menu& menu, IGame& game, const Orders& orders) {
    Plan plan;
    const std::vector<VehicleCategory> catalog = game.VehicleCatalog();
    std::set<std::string> seen;
    for (int page = 0; page < menu.PageCount(); ++page) {
        if (menu.IsDynamicPage(page)) continue;
        int vehicles = 0;
        for (const MenuItem& item : menu.GetPage(page).items) {
            if (item.type == ItemType::Submenu || item.key.empty() || !seen.insert(item.key).second) continue;
            if (!orders.only.empty() && std::none_of(orders.only.begin(), orders.only.end(),
                                                     [&](const std::string& head) { return StartsWith(item.key, head); })) {
                continue;
            }
            if (const char* why = WhyLeft(item.key, game, orders)) {
                plan.left.push_back({item.key, why});
                continue;
            }
            if (!orders.everyVehicle && item.type == ItemType::Action && OnSpawnerPage(catalog, item.key) && ++vehicles > 2) {
                plan.left.push_back({item.key, "two vehicles of each page are enough"});
                continue;
            }
            switch (item.type) {
                case ItemType::Toggle: plan.cases.push_back({item.key, "on"}); break;
                case ItemType::Action: plan.cases.push_back({item.key, ""}); break;
                case ItemType::Choice:
                    for (const std::string& value : SomeOf(item.options)) plan.cases.push_back({item.key, value});
                    if (item.options.empty()) plan.left.push_back({item.key, "its list is empty here"});
                    break;
                case ItemType::Submenu: break;
            }
        }
    }
    // Those that need a vehicle one after another: one is enough for all.
    std::stable_partition(plan.cases.begin(), plan.cases.end(), [](const Case& test) { return !NeedsVehicle(test.key); });
    return plan;
}

const std::vector<Expectation>& Expectations() {
    static const std::vector<Expectation> list = {
        {"Player/Wanted level", "", "wanted", Want::EqualsPick, 0.0},
        {"Player/Never wanted", "", "wanted", Want::Zero, 0.0, "Player/Wanted level", "3"},
        {"Player/Heal and armor", "", "health", Want::Equals, 1.0},
        {"Player/Fix everything", "", "wanted", Want::Zero, 0.0, "Player/Wanted level", "2"},
        {"Player/Launch into the air", "", "z", Want::Up, 3.0},
        {"Police/Clear wanted level", "", "wanted", Want::Zero, 0.0, "Player/Wanted level", "3"},
        {"Police/Clear bounty and heat", "", "wanted", Want::Zero, 0.0, "Player/Wanted level", "2"},
        {"Police/Six-star wanted level", "", "wanted", Want::Equals, 6.0},
        {"World/Time", "", "hour", Want::EqualsPick, 0.0},
        {"World/Time of day", "Morning (9:00)", "hour", Want::Equals, 9.0},
        {"World/Time of day", "Noon (12:00)", "hour", Want::Equals, 12.0},
        {"World/Time of day", "Afternoon (16:00)", "hour", Want::Equals, 16.0},
        {"World/Time of day", "Dusk (19:30)", "hour", Want::Equals, 19.0},
        {"World/Freeze time", "", "minute", Want::Still, 0.0},
        {"Teleport/Landmarks", "", "place", Want::Moves, 20.0},
        {"Teleport/Forward", "", "place", Want::Moves, 2.0},
        {"Teleport/Undo last teleport", "", "place", Want::Moves, 2.0, "Teleport/Forward", ""},
        {"Teleport/Into the nearest vehicle", "", "vehicle", Want::NotZero, 0.0},
        {"Vehicles/Delete vehicle", "", "vehicle", Want::Zero, 0.0},
        {"Vehicles/Speed boost", "", "speed", Want::Up, 3.0},
        {"Vehicles/Cruise around", "", "place", Want::Moves, 5.0},
        {"Spawner/Random vehicle", "", "spawned", Want::Up, 1.0},
        {"NPCs/Bodyguard", "", "guards", Want::Up, 1.0},
        {"NPCs/Dismiss bodyguards", "", "guards", Want::Zero, 0.0},
        {"Sandbox/Ground slam", "", "z", Want::Up, 1.0},
        {"Sandbox/Ejector seat", "", "vehicle", Want::Zero, 0.0},
    };
    return list;
}

const Expectation* ExpectationFor(const Case& test) {
    for (const Expectation& each : Expectations()) {
        if (test.key == each.key && (*each.value == '\0' || test.value == each.value)) return &each;
    }
    return nullptr;
}

// ---------- The log ----------

Earlier ReadLog(const std::string& log) {
    Earlier earlier;
    struct Ended {
        Case test;
        long long at;
    };
    std::vector<Ended> ended;
    bool open = false;
    Case last;
    long long lastAt = 0;
    const auto endOpen = [&] {
        if (!open) return;
        open = false;
        earlier.crashed.push_back(last);
        if (last.round != 1) return;
        const auto suspect = [&](Case test) {
            test.round = 2;
            const auto has = [&](const std::vector<Case>& list) { return std::find(list.begin(), list.end(), test) != list.end(); };
            if (!has(earlier.again) && !has(earlier.suspects)) earlier.suspects.push_back(test);
        };
        suspect(last);
        for (auto it = ended.rbegin(); it != ended.rend() && lastAt - it->at <= kSuspectSeconds; ++it) {
            if (it->test.round == 1) suspect(it->test);
        }
    };
    for (const std::string& line : Split(log, '\n')) {
        const auto parts = Split(Trim(line), '\t');
        if (parts.size() < 2) continue;
        const long long at = std::atoll(parts[0].c_str());
        const std::string& kind = parts[1];
        if (kind == "start") {
            endOpen();  // an earlier start that never got to say it
        } else if (kind == "stopped") {
            open = false;  // autotest.ps1 closed the game itself: the option is tried again
        } else if (kind == "frozen") {
            earlier.froze = open;
        } else if (kind == "menu") {
            earlier.menuCost = true;
        } else if (kind == "try" || kind == "end" || kind == "again") {
            // The value is empty for an action, and Trim takes a last empty part away.
            if (parts.size() < 4) continue;
            const Case test{parts[3], parts.size() > 4 ? parts[4] : std::string(), std::atoi(parts[2].c_str())};
            if (kind == "again") {
                earlier.again.push_back(test);
            } else if (kind == "try") {
                open = true;
                earlier.froze = false;
                last = test;
                lastAt = at;
            } else {
                if (open && last == test) open = false;
                const auto known = std::find(earlier.crashed.begin(), earlier.crashed.end(), test);
                if (known != earlier.crashed.end()) earlier.crashed.erase(known);
                earlier.ended.push_back(test);
                ended.push_back({test, at});
            }
        }
    }
    endOpen();
    return earlier;
}

// ---------- The run ----------

AutoTest::AutoTest(Menu& menu, IGame& game, const Orders& orders, const std::string& earlierLog,
                   std::function<void(const std::string&)> write)
    : menu_(menu), game_(game), write_(std::move(write)), orders_(orders), earlier_(ReadLog(earlierLog)) {
    for (const Case& test : earlier_.crashed) {
        const bool froze = earlier_.froze && test == earlier_.crashed.back();
        write_(Line("end", test) + (froze ? "\tfroze\tthe game stopped while it was tried" : "\tcrashed\tthe game ended while it was tried"));
    }
    for (const Case& test : earlier_.suspects) write_(Line("again", test));
    write_("start");
    menuCost_ = orders_.menuCost && !earlier_.menuCost;

    // A saloon, when the lists have one: it takes every vehicle option.
    for (const VehicleCategory& kind : game_.VehicleCatalog()) {
        if (kind.models.empty()) continue;
        const bool saloon = Has(kind.name, "Sedan");
        if (car_.empty() || saloon) car_ = kind.models.front().id;
        if (saloon) break;
    }
}

void AutoTest::MakeCases() {
    const Plan plan = MakePlan(menu_, game_, orders_);
    const auto done = [&](const Case& test) {
        const auto in = [&](const std::vector<Case>& list) { return std::find(list.begin(), list.end(), test) != list.end(); };
        return in(earlier_.ended) || in(earlier_.crashed);
    };
    for (const Case& test : plan.cases) {
        if (!done(test)) cases_.push_back(test);
    }
    doneBefore_ = plan.cases.size() - cases_.size();
    for (const auto* list : {&earlier_.again, &earlier_.suspects}) {
        for (const Case& test : *list) {
            if (!done(test)) cases_.push_back(test);
        }
    }
    if (earlier_.ended.empty() && earlier_.crashed.empty()) {
        for (const Left& each : plan.left) write_("left\t" + Clean(each.key) + "\t" + each.why);
    }
    write_("plan\t" + std::to_string(plan.cases.size()) + "\t" + std::to_string(cases_.size()));
}

void AutoTest::Heard(const std::string& notice) {
    if ((stage_ == Stage::Hold || stage_ == Stage::After) && said_.size() < 6) said_.push_back(notice);
}

std::string AutoTest::Status() const {
    if (stage_ == Stage::Done) return "ViceX self-test: done";
    if (stage_ == Stage::MenuCost) return {};
    if (stage_ == Stage::Wait) return "ViceX self-test: it starts once you're playing";
    if (at_ >= cases_.size()) return {};
    return "ViceX self-test " + std::to_string(doneBefore_ + at_ + 1) + "/" + std::to_string(doneBefore_ + cases_.size()) + ": " + Now().key +
           (Now().value.empty() ? "" : " = " + Now().value) + (stage_ == Stage::Ready && !missing_.empty() ? " (" + missing_ + ")" : "");
}

double AutoTest::Read(const char* name, double none) const {
    const auto found = now_.find(name);
    return found == now_.end() ? none : found->second;
}

void AutoTest::Go(Stage stage) {
    stage_ = stage;
    stageAtMs_ = nowMs_;
    updatesAt_ = Read("updates", 0.0);
}

void AutoTest::Next() {
    ++at_;
    askedAtMs_ = -1e12;
    first_ = false;
    missing_.clear();
    if (at_ < cases_.size()) return Go(Stage::Ready);
    write_("done");
    Go(Stage::Done);
}

void AutoTest::Step(double nowMs) {
    const double passed = nowMs - nowMs_;
    nowMs_ = nowMs;
    now_.clear();
    for (const auto& [name, value] : game_.Readings()) now_[name] = value;
    if (stage_ == Stage::Done) return;

    // While the game's own thread stands still, so does the test: what comes next would be blamed on the wrong option.
    const double updates = Read("updates", 0.0);
    if (updates != updatesSeen_ || movedAtMs_ <= 0.0) {
        updatesSeen_ = updates;
        movedAtMs_ = nowMs_;
    } else if (updates > 0.0 && stage_ != Stage::Wait && nowMs_ - movedAtMs_ > kStillMs) {
        stageAtMs_ += passed;
        if (!toldFrozen_ && nowMs_ - movedAtMs_ > kFrozenMs) {
            toldFrozen_ = true;
            write_("frozen");  // autotest.ps1 ends the game then
        }
        return;
    }

    const bool playing = game_.InPlay();
    if (!playing) playingSinceMs_ = -1.0;
    else if (playingSinceMs_ < 0.0) playingSinceMs_ = nowMs_;

    switch (stage_) {
        case Stage::Wait:
            if (!playing || game_.InScene() || nowMs_ - playingSinceMs_ < kStableMs) return;
            haveHome_ = game_.PlayerPosition(home_);
            MakeCases();
            if (cases_.empty()) {
                write_("done");
                return Go(Stage::Done);
            }
            return Go(menuCost_ ? Stage::MenuCost : Stage::Ready);
        case Stage::MenuCost: return StepMenuCost();
        case Stage::Ready:
            if (GetReady()) return Begin();
            if (In() > kReadyMs) {
                said_ = {"not tried: " + (missing_.empty() ? std::string("the game wasn't ready") : missing_)};
                trouble_.clear();
                fpsCount_ = 0;
                microsMost_ = -1.0;
                End("refused");
            }
            return;
        case Stage::Hold: {
            if (const double fps = Read("fps"); fps > 0.0) {
                fpsSum_ += fps;
                ++fpsCount_;
            }
            microsMost_ = std::max(microsMost_, Read("micros"));
            for (std::string& line : game_.TakeTrouble()) {
                if (trouble_.size() < 6) trouble_.push_back(std::move(line));
            }
            const Expectation* const expected = ExpectationFor(Now());
            if (expected != nullptr) {
                const bool met = Met(now_);
                if (expected->want == Want::Still) broken_ = broken_ || !met;
                else met_ = met_ || met;
            }
            const double hold = Now().round == 1 ? kHoldMs : kHoldAloneMs;
            const bool waiting = expected != nullptr && expected->want != Want::Still && !met_ && In() < kMostMs;
            if (In() < hold || waiting) return;
            PutBack();
            return Go(Stage::After);
        }
        case Stage::After:
            for (std::string& line : game_.TakeTrouble()) {
                if (trouble_.size() < 6) trouble_.push_back(std::move(line));
            }
            if (In() >= kAfterMs) End();
            return;
        case Stage::Done: return;
    }
}

bool AutoTest::Fix(const char* what, const std::function<void()>& fix) {
    missing_ = what;
    if (nowMs_ - askedAtMs_ >= kAskAgainMs) {
        askedAtMs_ = nowMs_;
        if (fix) fix();
    }
    return false;
}

bool AutoTest::GetReady() {
    const std::string& key = Now().key;
    if (!game_.InPlay()) return Fix("waiting for the game", {});
    if (game_.InScene()) return Fix("waiting for the scene to end", {});
    if (Read("dead", 0.0) > 0.0) return Fix("waiting to be back on your feet", {});
    // Nothing that happens around may end the run. Not while it's what's being tried.
    const std::string god = menu_.ValueOf(kGod);
    if (!god.empty() && (god == "on") == (key == kGod)) menu_.SetOption(kGod, key == kGod ? "off" : "on", nowMs_);
    const Expectation* const expected = ExpectationFor(Now());
    if (Read("wanted", 0.0) > 0.0 && !AboutPolice(key) && !first_) {
        return Fix("losing the police", [this] { game_.SetWantedLevel(0); });
    }
    if (haveHome_) {
        Vec3 at;
        if (game_.PlayerPosition(at) && std::hypot(at.x - home_.x, at.y - home_.y, at.z - home_.z) > kFarFromHome) {
            return Fix("going back to where it started", [this] { game_.TeleportTo(home_); });
        }
    }
    const bool inVehicle = Read("vehicle", 0.0) != 0.0;
    if (NeedsVehicle(key) && !inVehicle) {
        return Fix("getting a vehicle", [this] {
            game_.SetSpawnInside(true);
            game_.SpawnVehicle(car_);
        });
    }
    if (!NeedsVehicle(key) && inVehicle) return Fix("getting out", [this] { game_.DeleteVehicle(); });
    if (expected != nullptr && expected->firstKey != nullptr && !first_) {
        first_ = true;
        menu_.SetOption(expected->firstKey, expected->firstValue, nowMs_);
        askedAtMs_ = nowMs_;
    }
    // What was just asked needs a moment.
    return nowMs_ - askedAtMs_ >= 1500.0 && In() >= 300.0;
}

void AutoTest::Begin() {
    const Case test = Now();
    said_.clear();
    trouble_.clear();
    game_.TakeTrouble();
    fpsSum_ = 0.0;
    fpsCount_ = 0;
    microsMost_ = -1.0;
    met_ = broken_ = false;
    start_ = now_;
    before_ = menu_.ValueOf(test.key);
    write_(Line("try", test));
    Go(Stage::Hold);
    const auto done = menu_.SetOption(test.key, test.value, nowMs_);
    if (done != Menu::SetTo::Done) {
        said_ = {"the menu no longer has it"};
        End("refused");
    }
}

void AutoTest::PutBack() {
    const Case test = Now();
    if (!menu_.PutsBack(test.key)) return;
    // A toggle ends off; a choice as it was before.
    const MenuItem* const item = menu_.FindItem(test.key);
    const bool toggle = item != nullptr && item->type == ItemType::Toggle;
    menu_.SetOption(test.key, toggle ? "off" : before_, nowMs_);
}

bool AutoTest::Met(const Values& now) const {
    const Expectation& e = *ExpectationFor(Now());
    if (e.want == Want::Moves) {
        const auto part = [&](const char* axis) {
            const auto then = start_.find(axis), here = now.find(axis);
            return then == start_.end() || here == now.end() ? 0.0 : here->second - then->second;
        };
        return std::hypot(part("x"), part("y"), part("z")) >= e.amount;
    }
    const auto found = now.find(e.reading), then = start_.find(e.reading);
    if (found == now.end()) return false;
    const double value = found->second, before = then == start_.end() ? 0.0 : then->second;
    constexpr double kNear = 0.01;
    switch (e.want) {
        case Want::Equals: return std::abs(value - e.amount) <= kNear;
        case Want::EqualsPick: return std::abs(value - std::atof(Now().value.c_str())) <= kNear;
        case Want::Up: return value - before >= e.amount;
        case Want::Down: return before - value >= e.amount;
        case Want::NotZero: return value != 0.0;
        case Want::Zero: return value == 0.0;
        case Want::Changes: return std::abs(value - before) > kNear;
        case Want::Still: return In() < 500.0 || std::abs(value - before) <= 1.0;  // it may take one more step as it stops
        case Want::Moves: break;
    }
    return false;
}

void AutoTest::End(const char* result) {
    const Expectation* const expected = ExpectationFor(Now());
    std::string text;
    for (const auto* lines : {&said_, &trouble_}) {
        for (const std::string& line : *lines) text += (text.empty() ? "" : " | ") + line;
    }
    if (result == nullptr) {
        // "No gravity on" is that option's name, not a no.
        const std::string name = Now().key.substr(Now().key.find('/') + 1);
        const bool known = expected != nullptr && (*expected->reading == 'p' || now_.count(expected->reading) != 0);
        if (known && (expected->want == Want::Still ? !broken_ : met_)) result = "worked";
        else if (!trouble_.empty() || std::any_of(said_.begin(), said_.end(), SoundsWrong)) result = "trouble";
        else if (std::any_of(said_.begin(), said_.end(), [&](const std::string& line) { return !StartsWith(line, name) && AsksForMore(line); })) result = "refused";
        else if (known) result = "no-effect";
        else result = "ran";
    }
    write_(Line("end", Now()) + "\t" + result + "\t" + Clean(text) + "\tfps=" + Number(fpsCount_ > 0 ? fpsSum_ / fpsCount_ : -1.0) +
           "\tmicros=" + Number(microsMost_));
    Next();
}

// ---------- What the menu costs ----------

void AutoTest::StepMenuCost() {
    static constexpr const char* kNames[] = {"closed", "open", "moving", "moving-half"};
    constexpr int kinds = 3;
    const int rounds = orders_.menuCostLong ? kMenuRoundsLong : kMenuRounds;
    const double most = orders_.menuCostLong ? kMenuCostLongMs : kMenuCostMs;
    // Each round starts with another one, so a game that gets faster or slower by itself doesn't favor any.
    // The long one is about moving: all but closed.
    const int what = (menuStep_ + menuStep_ / kinds) % kinds + (orders_.menuCostLong ? 1 : 0);
    const bool open = what != 0;
    game_.SetMenuDraws(what == 3 ? kHalfDraws : 0);
    if (menu_.IsOpen() != open) menu_.HandleAction(Action::ToggleMenu, nowMs_);
    if (what >= 2 && nowMs_ - pressedAtMs_ >= 150.0) {
        pressedAtMs_ = nowMs_;
        menu_.HandleAction(Action::Down, nowMs_);
    }
    // Behind another window the game slows down, or doesn't draw: this one again.
    if (Read("front", 1.0) <= 0.0) stageAtMs_ = nowMs_;
    if (In() < kMenuSettleMs) {
        fpsSum_ = 0.0;
        fpsCount_ = 0;
        updatesAt_ = Read("updates", 0.0);
        return;
    }
    if (const double fps = Read("fps"); fps > 0.0) {
        fpsSum_ += fps;
        ++fpsCount_;
    }
    if (In() < kMenuSettleMs + most) return;
    const double rate = (Read("updates", 0.0) - updatesAt_) * 1000.0 / (In() - kMenuSettleMs);
    write_(std::string("menu\t") + kNames[what] + "\tfps=" + Number(fpsCount_ > 0 ? fpsSum_ / fpsCount_ : -1.0) + "\tupdates=" + Number(rate) +
           "\tfront=yes");
    if (++menuStep_ < kinds * rounds) return Go(Stage::MenuCost);
    if (menu_.IsOpen()) menu_.HandleAction(Action::ToggleMenu, nowMs_);
    game_.SetMenuDraws(0);
    Go(Stage::Ready);
}

}  // namespace vicex::autotest
