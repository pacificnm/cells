// A workbook: its sheets, styles and functions, with undo, recalculation and saving.
#pragma once
#include <memory>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "interface.h"
#include "report.h"
#include "script.h"
#include "sheet.h"
#include "vault.h"

namespace cells {

class Storage;
struct Delta;

using CellKey = uint64_t;
inline CellKey key(int sheet, int r, int c) { return uint64_t(sheet) << 40 | uint64_t(r) << 16 | uint64_t(c); }
inline int keySheet(CellKey k) { return int(k >> 40); }
inline int keyRow(CellKey k) { return int(k >> 16 & 0xFFFFFF); }
inline int keyCol(CellKey k) { return int(k & 0xFFFF); }

struct Script {
    int id = 0;
    std::string name, source;
    bool operator==(const Script&) const = default;
};

class Workbook {
public:
    Workbook();

    // ---- columns that Cells fills in: when a row was added and last changed, and by whom ----
    // Every sheet starts with these four. They stay to the right of everything else: writing into the first of them or past
    // them moves them along. Rows are always recorded, also in a sheet without the columns.
    static inline bool rowColumnsByDefault = true;
    static inline std::string person;                 // whose name goes on a change
    std::optional<std::string> signer;                // instead of the person, such as the file that a sheet is synced with
    static inline int64_t (*clock)() = nullptr;       // for tests
    bool rowColumns = rowColumnsByDefault;            // whether new sheets, and sheets from before 0.20, get them
    int rowColumnsAt(int sheet) const;                // the first of those at the end, with nothing after them; or -1
    void makeRoom(int sheet, int col);                // moves them past this column
    int openColumn(int sheet, int col);               // where a new column goes when somebody asks for one after them
    void addRowColumns(int sheet);                    // those that the sheet doesn't have
    ~Workbook();
    Workbook(const Workbook&) = delete;
    Workbook& operator=(const Workbook&) = delete;

    // ---- files ----
    bool create(const std::string& path, std::string* error);  // replaces nothing: path must not exist
    bool open(const std::string& path, std::string* error);
    bool saveCopy(const std::string& path, std::string* error);
    bool saveAs(const std::string& path, std::string* error);  // and keep working in the new file
    bool flush(std::string* error = nullptr);                  // waits until every change is on disk
    std::string saveError() const;                             // empty while saving works
    bool saving() const;
    const std::string& path() const { return path_; }

    // ---- sheets ----
    const std::vector<int>& order() const { return order_; }
    const Sheet* sheet(int id) const;
    int sheetByName(const std::string& name) const;
    std::string sheetName(int id) const;

    // ---- changes. Everything between begin() and commit() is one undo step ----
    void begin();
    void commit();
    int addSheet(const std::string& name = {});
    int duplicateSheet(int id);
    bool removeSheet(int id);  // the last sheet stays
    bool renameSheet(int id, const std::string& name, std::string* why);
    void moveSheet(int id, int index);

    // Typed text: a constant or, after "=", a formula. Returns a sentence if there's a mistake.
    std::optional<std::string> setInput(int sheet, int r, int c, const std::string& text);
    void setCell(int sheet, int r, int c, Cell v);
    void clear(int sheet, const Range& g);  // contents, not formatting
    void restyle(int sheet, const Range& g, const std::function<void(Style&)>& fn);
    // Lines around and inside a block of cells. With filters on, the block is several ranges of the same columns, top to
    // bottom. The edge a cell shares with a neighbor outside the block changes for both.
    void setBorders(int sheet, const std::vector<Range>& block, const BorderChange& c);
    Line lineAt(int sheet, int r, int c, Side side) const;  // what shows on that edge, whichever cell has it
    BorderChange bordersOf(int sheet, const std::vector<Range>& block) const;  // nothing where the lines differ
    void setSize(int sheet, bool rows, int from, int to, int px);  // px < 0 resets
    void setLineStyle(int sheet, bool rows, int from, int to, int style);  // for cells with no style of their own
    void setColumnTitle(int sheet, int col, const std::string& title);  // empty takes it away
    void setColumnAbout(int sheet, int col, const std::string& about);  // its description; empty takes it away
    // Makes a row the titles of its columns and takes it out of the sheet, with any empty rows above it. Columns that have
    // a title keep it; `kept` counts those where it says something else. Changes nothing and says why if a formula needs
    // the row. A step of its own: nothing else may have changed since begin().
    bool rowToTitles(int sheet, int row, std::string* why = nullptr, int* kept = nullptr);
    void setNameRows(int sheet, int rows);  // see Sheet::nameRows
    // Turns what the column holds into this type where it can, and leaves the rest. Returns how many
    // cells don't fit. `renamed` has new names for options, by their old ones.
    // An encrypted column has to be open to become something else, and a column to become encrypted needs a lock in its type or
    // one that is open here. If not, nothing changes and it returns -1. Encrypting clears the undo history.
    int setColumnType(int sheet, int col, ColumnType t, const std::map<std::string, std::string>& renamed = {});
    // Columns beside a link column that show these columns of the sheet it links to. Returns where they are.
    std::vector<int> addLookups(int sheet, int link, std::vector<int> shows);
    std::vector<int> lookupsOf(int sheet, int link) const;  // the columns that go through this link
    // What a column looks and sorts like: its own type, or for a lookup that of the column it shows. Null if it has none,
    // and for a lookup of a column without a type, one that is Kind::Any. Good until the next change.
    const ColumnType* lookType(int sheet, int col) const;
    const ColumnType* lookAt(int sheet, int r, int c) const { return typeAt(sheet, r, c) ? lookType(sheet, c) : nullptr; }
    std::string lookupText(int sheet, int col) const;       // "Price in Products, through Item"; empty if something is gone
    // ---- encrypted columns: see vault.h. One password for the workbook ----
    static constexpr const char* kLocked = "This column is encrypted. Enter its password first.";
    bool encrypts() const { return !lockNow().empty(); }      // some column is encrypted
    bool locked() const;                                      // and the password for one of them hasn't been entered
    bool unlocked() const { return vault_.open(lockNow()); }   // a new encrypted column needs no password
    bool canOpen(int sheet, int col) const;                   // whether the column isn't encrypted, or can be read and typed in now
    std::string lockNow() const;                              // that of the encrypted columns, if possible one that is open
    std::string newLock(const std::string& password) { return vault_.make(password); }  // for the first encrypted column
    bool unlock(const std::string& password);                 // false: it is the password of none of them
    void lock();
    bool changePassword(const std::string& now, const std::string& next);
    std::string whyNotEncrypt(int sheet, int col) const;      // what stands in the way, as a sentence, or nothing
    std::string reveal(int sheet, int r, int c, bool* red = nullptr) const;  // as display(), with encrypted cells readable if they can be
    std::string editable(int sheet, int r, int c) const;      // the same for inputText()
    std::function<void()> onLock;                             // after unlock() and lock()

    int addRow(int sheet, const std::string& name);  // below the others, with this in its primary column
    void setPrimary(int sheet, int col);  // links to this sheet change to the names in that column
    void setFreeze(int sheet, int rows, int cols);
    void setView(int sheet, View v);  // filters and groups
    void setSync(int sheet, Sync s);  // one without a path ends it. The rows stay
    int freeColumn(int sheet);  // after the person's own, before those that Cells fills in; -1 if there is no room
    // Brings the sheet up to date with what its file says; see sync.h. `from` goes on the rows as who changed them. Changes
    // nothing if it returns false.
    bool syncRows(int sheet, const SourceTable& t, const std::string& from, const std::string& stamp, SyncResult& out, std::string* why);
    void setForms(int sheet, std::vector<Form> forms);
    const Interfaces& interfaces() const { return faces_; }
    void setInterfaces(Interfaces all);
    const Reports& reports() const { return reports_; }
    void setReports(Reports all);  // pages lose those that are gone
    void insertLines(int sheet, bool rows, int at, int count);
    void deleteLines(int sheet, bool rows, int at, int count);
    void deleteRows(int sheet, const std::vector<std::pair<int, int>>& blocks);  // many at once: first row and count, top to bottom
    // Moves columns that are next to each other, with all that belongs to them, so that the first becomes column `to`. What
    // refers to a column follows it. `changed` counts the formulas that now have another answer, for which nothing else may
    // have changed since begin(). False if there is nowhere to go.
    bool moveColumns(int sheet, int from, int count, int to, int* changed = nullptr);
    void sortRange(int sheet, const Range& g, int byCol, bool ascending);
    void copyCells(int fromSheet, const Range& from, int toSheet, int r, int c);
    // Copies these rows, from column c0 to c1, onto the rows in `dest`. Both lists are as long.
    void copyRows(int fromSheet, const std::vector<int>& rows, int c0, int c1, int toSheet, const std::vector<int>& dest, int c, bool valuesOnly = false);
    void moveCells(int fromSheet, const Range& from, int toSheet, int r, int c);
    // Extends `from` to cover `to`. With `rows`, the ranges count places in that list instead of rows.
    void fill(int sheet, const Range& from, const Range& to, const std::vector<int>& rows = {});
    void setScripts(std::vector<Script> s);

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // The cell whose formula fills this one, if another cell's does.
    std::optional<CellKey> filledBy(int sheet, int r, int c) const;
    int undo();  // returns the sheet it changed, or 0 if it changed none
    int redo();
    uint64_t lastChange() const { return undo_.empty() ? 0 : undo_.back().id; }  // names the step undo() would take back
    void joinLast();  // makes one undo step of the last two

    // ---- reading ----
    std::string inputText(int sheet, int r, int c) const;
    std::string display(int sheet, int r, int c, bool* red = nullptr) const;
    const ColumnType* typeAt(int sheet, int r, int c) const { const Sheet* s = this->sheet(sheet); return s ? s->typeAt(r, c) : nullptr; }
    // A type to start from, with options for what the column holds now.
    ColumnType suggestType(int sheet, int col, Kind kind) const;
    int misfits(int sheet, int col, const ColumnType& t) const;  // cells that wouldn't fit
    int ruleBreakers(int sheet, int col, const ColumnType& t) const;  // cells that fit but break one of its rules
    // Why a column of this type shouldn't hold the value, which shows as `text`: it doesn't fit, or it breaks a rule.
    std::optional<std::string> wrong(const ColumnType& t, const Value& v, const std::string& text) const;
    std::optional<std::string> wrongAt(int sheet, int r, int c) const;
    std::optional<std::string> breaksAt(int sheet, int r, int c) const;  // only the rules
    // The rows of a sheet by the text in its primary column. The first of several with one name counts.
    struct Names { std::vector<std::pair<std::string, int>> list; std::unordered_map<std::string, int> at; };  // at: small letters -> row
    std::shared_ptr<const Names> names(int sheet) const;
    struct LinkPart { std::string name; int row; };  // row is -1 if no row has that name
    std::vector<LinkPart> linkParts(const ColumnType& t, const std::string& text) const;
    bool linkedTo(int sheet) const;  // whether a column links to it
    const Style& style(int id) const { return styles_[id >= 0 && id < int(styles_.size()) ? id : 0]; }
    const Style& styleAt(int sheet, int r, int c) const;
    int internStyle(const Style& s);
    const std::string& formatAt(const Sheet& s, int r, int c) const;  // with the column's type
    const std::vector<Style>& styles() const { return styles_; }
    std::vector<CellKey> find(int sheet, const std::string& text, bool matchCase, bool whole) const;
    int replaceAll(int sheet, const std::string& text, const std::string& with, bool matchCase, bool whole);

    // ---- custom functions ----
    const std::vector<Script>& scripts() const { return scripts_; }
    void setLibrary(std::vector<Script> s);         // the person's own functions
    void setScriptsAllowed(bool on);                // functions stored in this file
    bool scriptsAllowed() const { return allowed_; }
    ScriptEngine& engine() { return *engine_; }
    bool isCustomBlocked(const std::string& fn) const;

    void recalcAll();
    void recalcVolatile();

    // Used while a formula runs.
    const Value& valueAt(int sheet, int r, int c) const;

    // ---- sharing: see sharing.h ----
    // Lines that came, went or changed places in a step, in order.
    struct LineOp {
        enum Kind : uint8_t { Insert, Delete, Move, Reorder } kind = Insert;
        int sheet = 0;
        bool rows = true;
        int at = 0, count = 0, to = 0;
        std::vector<int> from;  // Reorder: the rows that come to `at` and below; only the columns c0 to c1 if not `whole`
        int c0 = 0, c1 = 0;
        bool whole = false;
        AxisPtr before, after;  // of the rows or columns
    };
    struct Change;  // one step that somebody made
    using ChangePtr = std::shared_ptr<const Change>;
    std::function<void(const ChangePtr&)> onChange;  // after each step made here, also undo and redo
    struct State;  // what the workbook holds, without copying cells
    using StatePtr = std::shared_ptr<const State>;
    StatePtr state() const;
    static StatePtr after(const State& s, const Change& c);  // where c was made on s
    void setState(const State& s);  // no undo step
    // Does a step again where the workbook may have changed since. Gives the step as it is now, or null if nothing is left.
    // `lost` counts the cells that had no place to go any more.
    ChangePtr replay(const Change& c, int* lost = nullptr);
    std::string encode(const Change& c) const;  // for another computer that has the same workbook as before the step
    enum class Take { Ok, Bad, Functions };     // Functions: done, and the file's functions are off until they are allowed again
    Take take(const std::string& message, std::string* why = nullptr);  // from encode(); no undo step
    std::string encodeView(int sheet) const;    // filters and groups, which are otherwise everybody's own
    bool takeView(const std::string& message);
    std::string snapshot(std::string* error);   // the whole file
    uint64_t digest() const;                    // the same for workbooks that hold the same
    std::vector<int> leaseSheetIds(int count);  // numbers for sheets that somebody else adds
    void returnSheetIds(const std::vector<int>& ids) { spareIds_.insert(spareIds_.end(), ids.begin(), ids.end()); }
    void useSheetIds(const std::vector<int>& ids) { leased_ = true; returnSheetIds(ids); }
    int64_t clockOffset = 0;                    // seconds that the clock of the host is ahead
    bool shared() const { return shared_; }
    void share() { shared_ = true; }            // from here on undo takes back only what was done here
    bool readOnly = false;                      // steps are taken back at once, but for filters and groups
    std::function<void()> refused;              // after that happened

private:
    friend class Storage;
    friend struct Delta;
    struct Snap { std::shared_ptr<const Sheet> before, after, base; };  // base: rows are recorded up to here
    struct Step {
        std::unordered_map<int, Snap> sheets;
        std::vector<int> orderBefore, orderAfter;
        std::vector<Script> scriptsBefore, scriptsAfter;
        Interfaces facesBefore, facesAfter;
        Reports reportsBefore, reportsAfter;
        int focus = 0;
        uint64_t id = 0;
        std::vector<LineOp> ops;
        std::map<int, std::pair<AxisPtr, AxisPtr>> axesBefore, axesAfter;  // rows and columns of every sheet
        std::unordered_map<int, std::shared_ptr<const Sheet>> undone;  // while a step is taken back, what it had made
    };
    struct RangeKey {
        int sheet; Range r;
        bool operator==(const RangeKey&) const = default;
    };
    struct RangeHash { size_t operator()(const RangeKey& k) const; };
    struct RangeNode { RangeKey key; std::unordered_set<CellKey> users; };

    std::map<int, std::pair<AxisPtr, AxisPtr>> axes() const;
    void insertLines(int sheet, bool rows, int at, int count, const std::vector<Axis::Run>* ids);
    void reorder(int sheet, const Range& g, const std::vector<int>& from, bool whole);
    void runOp(const LineOp& op, const std::vector<Axis::Run>* ids);
    enum class How { Exact, Later, Undo };  // Undo: leaves what somebody else changed since
    void apply(const Delta& d, How how, int* lost);
    Delta delta(const Step& s, bool backward);
    void tell(const Step& s);
    bool onlyViews(const Step& s) const;
    bool refuse(std::vector<Step>& from);
    Step finish();  // instead of commit(), for changes that were worked out elsewhere
    int takeBack(std::vector<Step>& from, std::vector<Step>& to);
    int newSheetId();
    std::vector<int> spareIds_;
    bool leased_ = false, shared_ = false, replaying_ = false, exact_ = false;
    void remapPages(int sheet, const std::function<int(int)>& fn);  // columns of the sheet got new numbers
    Sheet* touch(int id);  // the live sheet, remembered for undo
    struct Quiet { Workbook& w; explicit Quiet(Workbook& w); ~Quiet(); };  // what happens meanwhile isn't a change to the rows
    void noteRows();   // records rows that changed
    void fillRowColumns();
    bool holdsRows(const Sheet& s, const Range& g) const;  // whether those columns have all that the rows hold
    int lastNeeded(const Sheet& from, const Range& g, int sheet, int at) const;
    void roomForSpills(const std::vector<int>& sheets);
    void remapLookups(const std::function<int(int)>& fn, int target);  // columns of that sheet have new numbers
    bool anyLookups() const;
    void clearLookups();  // no formulas where a lookup goes
    bool fillLookups(std::vector<CellKey>& seeds, bool stuck);  // gives the cells that changed
    void noteCol(int sheet, int col) { if (lookups_ && lastCol_ != std::pair(sheet, col)) moved_.insert(lastCol_ = {sheet, col}); }
    void sealPlain();  // nothing readable stays in an encrypted column
    void forget(int sheet, int col);  // texts that filters, forms and pages have from a column
    std::string plainText(const Sheet& s, int r, int c) const;  // all of what a cell says, to encrypt it
    Vault vault_;
    void fitTypes();  // changed cells follow the type of their column
    void followNames();  // links follow a row whose name changed
    Value linkValue(const ColumnType& t, const Value& v, const std::string& shown) const;
    std::string nameAt(const Sheet& s, int r) const;
    int apply(const Step& s, bool forward);
    static bool sheetsDiffer(const std::vector<int>& a, const std::vector<int>& b);
    void settle(const std::unordered_map<int, std::shared_ptr<const Sheet>>& before, bool all);
    void link(CellKey k, const ExprPtr& e, bool on);
    template <class F> void eachUser(CellKey k, F fn) const;
    void recalc(std::vector<CellKey> seeds);
    void recalcOnce(const std::vector<CellKey>& seeds, std::vector<CellKey>& filled);
    // Puts a formula's answers in its cell and the cells it fills. Lists the other cells that changed.
    void place(CellKey k, Value v, const std::shared_ptr<Matrix>& many, std::vector<CellKey>& filled);
    void unspill(int sheet);  // before cells move; the formulas fill again in commit()
    void restoreSpills(const std::vector<std::pair<CellKey, CellKey>>& cells);  // filled cell, formula
    void reloadScripts();
    void save();
    std::string uniqueName(const std::string& base) const;
    void rebuildLinks();

    std::string path_;
    std::unordered_map<int, std::shared_ptr<Sheet>> sheets_;
    std::vector<int> order_;
    int nextSheet_ = 1, nextScript_ = 1;
    std::vector<Style> styles_;
    std::unordered_map<std::string, int> styleIds_;
    std::vector<Script> scripts_, library_;
    Interfaces faces_;
    Reports reports_;
    std::shared_ptr<Workbook> parts(const std::vector<int>& layouts, bool pages, int viewOf = 0) const;
    bool allowed_ = true;

    mutable std::unordered_map<int, std::shared_ptr<const Names>> names_;  // worked out when needed

    mutable std::map<std::pair<int, int>, ColumnType> looks_;  // see lookType
    // While values are brought up to date: whether there are lookups, whether all of them have to be worked out, the
    // columns with new values, and the lookups that somebody wrote in
    bool lookups_ = false, lookAll_ = false;
    std::set<std::pair<int, int>> moved_, written_;
    std::pair<int, int> lastCol_{0, 0};
    bool noLogs_ = false;  // the file is from before 0.20
    RowLog::Name person_;
    int depth_ = 0;
    Step step_;
    std::vector<Step> undo_, redo_;
    uint64_t stepId_ = 0;

    std::unordered_map<CellKey, std::unordered_set<CellKey>> cellUsers_;
    std::unordered_map<RangeKey, std::shared_ptr<RangeNode>, RangeHash> ranges_;
    std::unordered_map<uint64_t, std::vector<RangeNode*>> tiles_;
    std::unordered_map<int, std::vector<RangeNode*>> wide_;
    std::unordered_set<CellKey> volatile_, custom_, roving_;

    std::unique_ptr<ScriptEngine> engine_;
    std::unique_ptr<Storage> storage_;
};

struct Workbook::Change { Step step; };
struct Workbook::State {
    std::unordered_map<int, std::shared_ptr<const Sheet>> sheets;
    std::vector<int> order;
    std::vector<Script> scripts;
    Interfaces faces;
    Reports reports;
};

}  // namespace cells
