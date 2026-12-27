// The self-test: uses every option of the menu in a running game, one after
// another, and writes down what each did. For developing ViceX: it runs only
// when vicex\autotest.txt exists (tools/dev/autotest.ps1 puts it in a copy of
// the game build with a copy of the saves), and players never see it.
//
// Each option is set the way an add-on sets it (Menu::SetOption), so what is
// tried is what the player gets. A line goes to the log before each one, so
// the next start knows which one the game ended in: that one and those just
// before it are tried again alone at the end, for longer.
//
// What it can tell: the game went on or not, what ViceX and the game's side
// said, what it cost, and, for the options in Expectations(), whether what
// they change did change. Whether something looks right is for a person.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/IGame.h"
#include "core/Menu.h"

namespace vicex::autotest {

struct Case {
    std::string key, value;  // as Menu::SetOption takes them
    int round = 1;           // 2: again and alone, after the game ended near it
    bool operator==(const Case& other) const { return key == other.key && value == other.value && round == other.round; }
};

struct Orders {
    std::vector<std::string> only;  // keys starting with one of these; empty: all
    bool saves = false;             // also what stays in the player's save, and the missions
    bool everyVehicle = false;      // every model of the spawner, not two a page
    bool menuCost = true;           // the frame rate with the menu closed, open and moving, first
    bool menuCostLong = false;      // many short rounds of open, moving and moving with half the drawing
};
// "only = Vehicles/", "saves = yes", "vehicles = all", "menu = no" or "menu = long", one a line.
Orders ReadOrders(const std::string& text);

struct Left {
    std::string key, why;
};
struct Plan {
    std::vector<Case> cases;
    std::vector<Left> left;  // not tried
};
Plan MakePlan(const Menu& menu, IGame& game, const Orders& orders);
// Whether a line of the log says something couldn't be done.
bool SoundsWrong(const std::string& line);
// Which picks of a list are tried: all of a short one, some of a long one.
std::vector<std::string> SomeOf(const std::vector<std::string>& options);

// What an earlier start of the same test left in the log.
struct Earlier {
    std::vector<Case> ended;    // have their result
    std::vector<Case> again;    // to try alone
    std::vector<Case> crashed;  // begun with no result: the game ended in them; not in the log yet
    std::vector<Case> suspects; // for `crashed`, what to try again; not in the log yet
    bool froze = false;         // the last of `crashed` stopped the game without ending it
    bool menuCost = false;
};
// The log's lines are "<unix time>\t<kind>\t...": see AutoTest::Write.
Earlier ReadLog(const std::string& log);

enum class Want { Equals, EqualsPick, Up, Down, Moves, NotZero, Zero, Changes, Still };
struct Expectation {
    const char* key;
    const char* value;    // "" for any
    const char* reading;  // one of IGame::Readings(), "place" for x, y and z
    Want want;
    double amount;
    const char* firstKey = nullptr;  // set before it, so there's something to change
    const char* firstValue = nullptr;
};
const std::vector<Expectation>& Expectations();
const Expectation* ExpectationFor(const Case& test);

class AutoTest {
public:
    // `write` gets one line without its end or time, and must have it on disk when it returns.
    AutoTest(Menu& menu, IGame& game, const Orders& orders, const std::string& earlierLog,
             std::function<void(const std::string&)> write);

    // Once a frame.
    void Step(double nowMs);
    // Everything the menu tells the player, while an option is tried.
    void Heard(const std::string& notice);
    bool Done() const { return stage_ == Stage::Done; }
    std::string Status() const;  // for the screen; empty while the menu's cost is measured

private:
    enum class Stage { Wait, MenuCost, Ready, Hold, After, Done };
    using Values = std::map<std::string, double>;

    // What's left to try. Once in play: some lists get their choices only then.
    void MakeCases();
    void Go(Stage stage);
    double In() const { return nowMs_ - stageAtMs_; }
    void Next();
    // Whether everything is as the next option needs it; else asks for one thing that's missing.
    bool GetReady();
    // Asks for `what` with `fix`, every few seconds until it's there. Always false.
    bool Fix(const char* what, const std::function<void()>& fix);
    void Begin();
    void StepMenuCost();
    void PutBack();
    void End(const char* result = nullptr);  // null: told by what was seen
    bool Met(const Values& now) const;
    double Read(const char* name, double none = -1.0) const;
    const Case& Now() const { return cases_[at_]; }

    Menu& menu_;
    IGame& game_;
    std::function<void(const std::string&)> write_;
    const Orders orders_;
    Earlier earlier_;  // of the starts before this one
    std::vector<Case> cases_;
    std::size_t at_ = 0;
    std::size_t doneBefore_ = 0;  // done in the starts before this one
    bool menuCost_ = false;
    Stage stage_ = Stage::Wait;
    double nowMs_ = 0.0, stageAtMs_ = 0.0;
    double playingSinceMs_ = -1.0, askedAtMs_ = -1e12;
    double updatesAt_ = 0.0, updatesSeen_ = 0.0, movedAtMs_ = 0.0;
    std::string missing_;  // what GetReady is waiting for
    std::string car_;      // the model spawned for the options that need a vehicle
    bool first_ = false;   // the expectation's own preparation was asked
    std::string before_;   // the option's value before it was tried
    Values now_, start_;
    bool met_ = false, broken_ = false, toldFrozen_ = false;
    bool haveHome_ = false;
    Vec3 home_{};
    double fpsSum_ = 0.0, microsMost_ = -1.0;
    int fpsCount_ = 0;
    std::vector<std::string> said_, trouble_;
    int menuStep_ = 0;
    double pressedAtMs_ = 0.0;
};

}  // namespace vicex::autotest
