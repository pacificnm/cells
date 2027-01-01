// A sheet's form: filling it in adds a row. The same window designs it.
#pragma once
#include <QAbstractButton>
#include <QDialog>
#include <QPointer>
#include <functional>
#include <map>
#include <set>
#include <vector>

#include "form.h"
#include "workbook.h"

class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPrinter;
class QListWidget;
class QScrollArea;
class QTimer;
class QToolButton;
class QVBoxLayout;
class ViewPanel;

// Shows what is chosen as colored tags. A click opens the list.
class PickBox : public QAbstractButton {
    Q_OBJECT
public:
    PickBox(const cells::ColumnType& type, const std::string& text, const QString& hint);
    void setValue(const std::string& t);
    const std::string& value() const { return text_; }
    cells::ColumnType type;  // with the options there are
    bool plain = false;      // only the tags, to read
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return {200, heightForWidth(200)}; }
    QSize minimumSizeHint() const override { return {80, heightForWidth(80)}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    struct Tag { QRect at; QString name; int color; };
    std::vector<Tag> tags(int width, int* height) const;
    std::string text_;
    QString hint_;
};

class FormWindow : public QDialog {
    Q_OBJECT
public:
    using Change = std::function<bool(const std::function<void()>&)>;  // runs one undoable change
    // `chain` has the sheets whose forms are open under this one, when it adds a row to link to.
    FormWindow(QWidget* parent, cells::Workbook* wb, int sheet, Change change, std::vector<int> chain = {});
    void sync();   // after the workbook changed
    void flush();  // saves the design and draws what waits
    int sheet() const { return sheet_; }

    int current() const { return at_; }
    void showForm(int i);
    const cells::Form& form() const { return forms_[at_]; }
    const cells::Answers& answers() const { return answers_; }
    bool submit();
    void startOver();
    void prefill(const cells::Answers& a);  // for the questions that are on the form
    void printTo(QPrinter* p) const;
    QString printable() const;  // the questions and answers, as HTML

    void design(bool on);
    bool designing() const { return designing_; }
    void select(int item);  // -1: the form itself
    int selected() const { return sel_; }
    void newForm(bool copy = false);
    void addQuestion(int col, int before = -1, bool beside = false);  // -1: after what is selected
    void addSection();
    void removeItem(int i);
    void moveItem(int i, int before, bool beside);
    bool setPicture(bool cover, const QString& file);  // empty: none
    QWidget* cardOf(int item) const;

signals:
    void submitted(int row);

public slots:
    void reject() override;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum Page { Filling, Thanks };
    struct Field { int item; QWidget* card; QWidget* line; QLabel* error; QWidget* focus; };
    cells::Form& f() { return forms_[at_]; }
    cells::FormItem& item() { return forms_[at_].items[sel_]; }
    void load();
    void remember();
    void save();
    void touched(bool draw = true);
    void build();
    void buildQuestions(QVBoxLayout* v);
    void buildThanks(QVBoxLayout* v);
    void buildSide();
    void sideForForm(QVBoxLayout* v);
    void sideForItem(QVBoxLayout* v);
    void fillColumns();
    void showBar();
    QWidget* card(int i, bool side);
    QWidget* input(int i, Field& field);
    cells::ColumnType choices(const cells::FormItem& q) const;
    void openList(PickBox* box, int item);
    void addLinked(int item, const std::function<void(const std::string&)>& took);
    void answer(int col, cells::Answer a);
    void showShown();
    void setError(int item, const QString& t);
    bool typedAnything() const;
    void editColumn(int col, bool add);
    void print();
    void menu();
    void showWhen();
    struct Drop { int before = 0; bool beside = false; QRect line; };
    Drop dropAt(const QPoint& global) const;
    bool drag(QEvent* e, int item, int col);
    void fitSize();

    cells::Workbook* wb_;
    int sheet_;
    Change change_;
    std::vector<int> chain_;
    std::vector<cells::Form> forms_;  // never empty
    int at_ = 0, sel_ = -1;
    bool designing_ = false, dirty_ = false, busy_ = false, stay_ = false;
    Page page_ = Filling;
    int row_ = -1;             // the one that was added last
    uint64_t step_ = 0;        // the undo step that the design is saved in
    std::map<int, cells::ColumnType> types_;  // when the page was made
    std::map<int, std::string> titles_, abouts_;
    cells::Answers answers_, start_;
    std::vector<Field> fields_;
    std::vector<char> shown_;

    QComboBox* which_;
    QLabel* name_;
    QToolButton *edit_, *print_, *more_;
    QWidget *left_, *side_ = nullptr, *sheetPage_ = nullptr;
    QListWidget* columns_;
    QLabel* columnsNote_;
    QScrollArea *scroll_, *sideScroll_;
    QFrame* drop_ = nullptr;
    QPointer<QLabel> whenText_;
    ViewPanel* rules_;
    QTimer *saveTimer_, *drawTimer_, *renew_;
    struct { QPoint from; bool down = false, on = false; } drag_;
};
