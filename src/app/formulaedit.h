// The text box for cell contents, used in the cell and in the formula bar.
#pragma once
#include <QListWidget>
#include <QPlainTextEdit>
#include <vector>

#include "formula.h"
#include "script.h"

class QLabel;
class RefHighlighter;

struct RefColor { int start, length; QString sheet; cells::Range range; int color; };
// References in the text, with a color number for each different one.
std::vector<RefColor> colorRefs(const QString& text);

class FormulaEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit FormulaEdit(QWidget* parent = nullptr);
    QString text() const { return toPlainText(); }
    void setText(const QString& t);
    bool isFormula() const { return toPlainText().startsWith('='); }
    // True where a cell reference would make sense, such as after "(" or "+".
    bool wantsRef() const;
    // Puts a reference at the cursor, replacing the one this last put there.
    void putRef(const QString& ref);
    void endRef() { refLength_ = 0; }
    void setEngine(cells::ScriptEngine* e) { engine_ = e; }
    void hideHelp();
    bool typing = false;  // started by typing over the cell, so arrow keys finish the edit

signals:
    void edited();
    void accepted(int dRow, int dCol);
    void canceled();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    void insertFromMimeData(const QMimeData* m) override;

private:
    void updateHelp();
    void complete();
    RefHighlighter* hl_;
    QListWidget* list_ = nullptr;
    QLabel* hint_ = nullptr;
    cells::ScriptEngine* engine_ = nullptr;
    int refStart_ = 0, refLength_ = 0;
    bool quiet_ = false;
};
