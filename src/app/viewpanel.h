// The box under the Sort, Filter and Group buttons, where the rules for a sheet are made.
#pragma once
#include <QFrame>
#include <functional>

#include "arrange.h"

class QBoxLayout;
class QTimer;
class QVBoxLayout;

class ViewPanel : public QFrame {
    Q_OBJECT
public:
    enum Mode { Filter, Group, Sort };
    explicit ViewPanel(QWidget* parent);
    // Opens under `button`. `col` is the column that a first rule starts with.
    void open(cells::Workbook* wb, int sheet, Mode mode, QWidget* button, int col);
    void sync();   // after the workbook changed
    void shut();   // hides it, keeping what was typed
    void flush();  // applies text that is still being typed
    Mode mode() const { return mode_; }
    // For conditions that aren't the sheet's filter, such as those of a question in a form
    std::function<cells::View()> source;
    std::vector<int> only;  // the columns to choose from; empty: all
    QString about;          // what the conditions do
    void addCondition(int set = -1);  // -1: not in a set
    void addGroup(int col);
    void addSort(int col);

signals:
    void viewChanged(const cells::View& v);
    void groupsOpened(bool open);
    void closed();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    cells::View now() const;
    void rebuild();
    void apply(bool remake);
    void place();
    void addRow(QVBoxLayout* to, int set, int i);
    void addValue(QBoxLayout* to, int set, int i, cells::ColumnKind kind);
    void later(const std::function<void()>& fn);
    std::vector<cells::Condition>& list(int set) { return set < 0 ? view_.conditions : view_.sets[set].conditions; }
    QWidget* columnBox(int col, const QString& name, const std::function<void(int)>& fn);
    QString columnName(int c) const;
    int firstColumn() const;
    QWidget* orderBox(int col, bool descending, const QString& name, const std::function<void(bool)>& fn);
    QWidget* columnList(const QString& name, const QString& what, const std::function<void(int)>& fn);

    cells::Workbook* wb_ = nullptr;
    int sheet_ = 0, col_ = 0, columns_ = 0;
    Mode mode_ = Filter;
    cells::View view_;
    QWidget* button_ = nullptr;
    QWidget* body_ = nullptr;
    QVBoxLayout* outer_;
    QTimer* typing_;
    QString focus_;  // the control to go to after the rows are made again
};
