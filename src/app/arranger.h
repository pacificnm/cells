// Arranging cards on lines with the mouse: the questions of a form, or the fields of a details page.
#pragma once
#include <QFrame>
#include <QObject>
#include <QPointer>
#include <functional>
#include <vector>

class QListWidget;
class QScrollArea;

class Arranger : public QObject {
public:
    struct Card { int item; QWidget* card; bool section; bool beside; };
    using QObject::QObject;
    QPointer<QScrollArea> scroll;
    QPointer<QWidget> page;  // in the scroll area, with the cards
    bool on = false;
    std::function<std::vector<Card>()> cards;
    std::function<void(int item)> pick;  // -1: the page itself
    std::function<void(int item)> remove;
    std::function<void(int item, int before, bool beside)> move;
    std::function<void(int col, int before, bool beside)> add;  // before -1: wherever it fits
    void card(QWidget* c, int item);     // can be clicked and dragged
    void list(QListWidget* l);           // columns to click or drag onto the page
    void place(QWidget* p);              // the page

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Drop { int before = 0; bool beside = false; QRect line; };
    Drop dropAt(const QPoint& global) const;
    bool drag(QEvent* e, int item, int col);
    QPointer<QListWidget> list_;
    QPointer<QFrame> drop_;
    int col_ = -1;
    struct { QPoint from; bool down = false, on = false; } drag_;
};
