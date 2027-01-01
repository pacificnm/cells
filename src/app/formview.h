// A sheet's form, in the place of the sheet: filling it in adds a row. It is designed here too.
#pragma once
#include <QAbstractButton>
#include <QPointer>
#include <QWidget>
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

class FormView : public QWidget {
    Q_OBJECT
public:
    using Change = std::function<bool(const std::function<void()>&)>;  // runs one undoable change
    // `back` is on the button that closes it. `chain` has the sheets whose forms wait for this one, when it adds a row to link to.
    FormView(QWidget* parent, cells::Workbook* wb, int sheet, Change change, const QString& back, std::vector<int> chain = {});
    void sync();   // after the workbook changed
    void flush();  // saves the design and draws what waits
    void relook();  // new colors
    void begin();   // puts the cursor in the first question
    bool leave();   // saves the design. Asks first if answers would be lost; false: the person stays
    bool shut();    // leaves and says so with closed()
    int sheet() const { return sheet_; }

    int current() const { return at_; }
    void showForm(int i);
    const cells::Form& form() const { return forms_[at_]; }
    const cells::Answers& answers() const { return answers_; }
    bool submit();
    void startOver();
    void prefill(const cells::Answers& a);  // for the questions that are on the form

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
    void closed();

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
    void touched();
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
    void menu();
    void showWhen();
    struct Drop { int before = 0; bool beside = false; QRect line; };
    Drop dropAt(const QPoint& global) const;
    bool drag(QEvent* e, int item, int col);

    cells::Workbook* wb_;
    int sheet_;
    Change change_;
    std::vector<int> chain_;
    std::vector<cells::Form> forms_;  // never empty
    int at_ = 0, sel_ = -1;
    bool designing_ = false, dirty_ = false, busy_ = false, stay_ = false;
    Page page_ = Filling;
    uint64_t step_ = 0;        // the undo step that the design was saved in last
    QString key_, savedKey_;   // the text box that is being typed in. What is typed in one box is one undo step
    QPointer<FormView> inner_;  // adds a row to another sheet, in the place of this form
    std::map<int, cells::ColumnType> types_;  // when the page was made
    std::map<int, std::string> titles_, abouts_;
    cells::Answers answers_, start_;
    std::vector<Field> fields_;
    std::vector<char> shown_;

    QComboBox* which_;
    QLabel* name_;
    QToolButton *back_, *edit_, *more_;
    QWidget *body_, *left_, *side_ = nullptr, *sheetPage_ = nullptr;
    QListWidget* columns_;
    QLabel* columnsNote_;
    QScrollArea *scroll_, *sideScroll_;
    QFrame* drop_ = nullptr;
    QPointer<QLabel> whenText_;
    ViewPanel* rules_;
    QTimer *saveTimer_, *drawTimer_;
    struct { QPoint from; bool down = false, on = false; } drag_;
};
