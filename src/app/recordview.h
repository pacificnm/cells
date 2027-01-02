// One row of a sheet as a page of fields, to read or to change.
#pragma once
#include <QWidget>
#include <functional>
#include <vector>

#include "arranger.h"
#include "interface.h"
#include "workbook.h"

class PickBox;
class QLabel;
class QVBoxLayout;

class RecordView : public QWidget {
    Q_OBJECT
public:
    using Change = std::function<bool(const std::function<void()>&)>;  // runs one undoable change
    explicit RecordView(Change change, QWidget* parent = nullptr);
    void open(cells::Workbook* wb, int sheet, int row, const std::vector<cells::PageItem>& items, bool edits);
    void design(Arranger* a, int picked);  // shows every field as a card to click and drag. Null: in use again
    void pick(int item);                   // while designing
    QWidget* cardOf(int item) const;
    std::vector<Arranger::Card> cards() const;
    void clear();  // shows nothing
    void sync();   // after the workbook changed
    void flush();  // saves what is still being typed
    void fit(int width);  // fewer fields beside each other when there is little room
    int row() const { return row_; }
    void moved(int row) { row_ = row; }  // the same row has another number now

signals:
    void rowWanted(int sheet, int row);  // a linked one; -1: just the sheet
    void message(const QString& t);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Field {
        int col = 0, item = -1;  // its place in the items; -1: the name, which isn't one
        bool edits = false;
        cells::ColumnType type;
        std::string title, about;
        std::function<void()> load, give;
        QLabel* error = nullptr;
    };
    struct Block { int item; QWidget *card, *line; };  // what an item made, and the line or the section it is in
    void build();
    void showShown();  // what the conditions leave out is hidden
    std::string titleOf(const Field& f) const;
    bool changes(const Field& f) const { return canChange(f.col) && (f.item < 0 || !items_[f.item].locked); }
    QWidget* field(int col, int item, bool heading, bool side);
    int acrossNow() const;
    QWidget* reader(Field& f);
    QWidget* editor(Field& f, bool heading);
    void openList(PickBox* box, int col);
    void showError(const Field& f);
    void put(int col, const cells::Answer& a);
    bool canChange(int col) const { return edits_ && cells::canEdit(*wb_, sheet_, row_, col); }

    Change change_;
    cells::Workbook* wb_ = nullptr;
    int sheet_ = 0, row_ = -1, primary_ = 0, room_ = 1000, across_ = 1;
    bool edits_ = false, busy_ = false;
    std::vector<cells::PageItem> items_;
    std::vector<Field> fields_;
    std::vector<Block> blocks_;
    Arranger* arranger_ = nullptr;
    int picked_ = -1;
    QWidget* body_ = nullptr;
    QVBoxLayout* v_;
};
