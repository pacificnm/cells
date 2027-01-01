#include "arranger.h"

#include <QApplication>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

void Arranger::card(QWidget* c, int item) {
    c->setProperty("item", item);
    c->setProperty("editable", true);
    c->setCursor(Qt::OpenHandCursor);
    c->setFocusPolicy(Qt::TabFocus);
    c->installEventFilter(this);
}
void Arranger::list(QListWidget* l) {
    list_ = l;
    l->viewport()->installEventFilter(this);
    connect(l, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { if (!QApplication::mouseButtons()) { const int c = i->data(Qt::UserRole).toInt(); QTimer::singleShot(0, this, [this, c] { add(c, -1, false); }); } });
}
void Arranger::place(QWidget* p) {
    page = p;
    p->installEventFilter(this);
}
Arranger::Drop Arranger::dropAt(const QPoint& g) const {
    const QPoint p = page->mapFromGlobal(g);
    Drop last;
    for (auto& x : cards()) {
        const QRect r(x.card->mapTo(page, QPoint()), x.card->size());
        if (!x.section && r.contains(p) && p.x() > r.left() + r.width() * 7 / 10) return {x.item + 1, true, QRect(r.right() + 1, r.top(), 3, r.height())};
        if (p.y() < r.center().y()) return {x.item, false, QRect(r.left(), r.top() - 4, r.width(), 3)};
        last = {x.item + 1, false, QRect(r.left(), r.bottom() + 2, r.width(), 3)};
    }
    return last;
}
bool Arranger::drag(QEvent* e, int i, int col) {
    auto* m = static_cast<QMouseEvent*>(e);
    const QPoint g = m->globalPosition().toPoint();
    if (e->type() == QEvent::MouseButtonPress) {
        if (m->button() != Qt::LeftButton) return false;
        drag_ = {g, true, false};
        return true;
    }
    if (!drag_.down || !scroll || !page) return false;
    const QRect room(scroll->viewport()->mapToGlobal(QPoint()), scroll->viewport()->size());
    if (e->type() == QEvent::MouseMove) {
        if (!drag_.on && (g - drag_.from).manhattanLength() < QApplication::startDragDistance()) return true;
        if (!drag_.on) { drag_.on = true; QApplication::setOverrideCursor(Qt::ClosedHandCursor); }
        auto* bar = scroll->verticalScrollBar();
        if (g.y() < room.top() + 30) bar->setValue(bar->value() - 16);
        if (g.y() > room.bottom() - 30) bar->setValue(bar->value() + 16);
        if (!drop_ || drop_->parentWidget() != page) { delete drop_; drop_ = new QFrame(page); drop_->setObjectName("formDrop"); drop_->setAttribute(Qt::WA_TransparentForMouseEvents); }
        drop_->setGeometry(dropAt(g).line);
        drop_->raise();
        drop_->setVisible(room.contains(g));
        return true;
    }
    const bool moved = drag_.on;
    drag_ = {};
    if (moved) QApplication::restoreOverrideCursor();
    if (drop_) drop_->hide();
    const Drop d = dropAt(g);
    QTimer::singleShot(0, this, [=, this] {  // the card goes away, so not while it is busy
        if (!on) return;
        if (!moved) { if (col >= 0) add(col, -1, false); else pick(i); return; }
        if (!room.contains(g)) return;
        if (col >= 0) { add(col, d.before, d.beside); return; }
        bool was = false;
        for (auto& x : cards()) if (x.item == i) was = x.beside;
        if (d.beside ? d.before != i + 1 : d.before != i && d.before != i + 1) move(i, d.before, d.beside);
        else if (!d.beside && was) move(i, i, false);  // onto a line of its own
    });
    return true;
}
bool Arranger::eventFilter(QObject* o, QEvent* e) {
    const auto t = e->type();
    const bool mouse = t == QEvent::MouseButtonPress || t == QEvent::MouseMove || t == QEvent::MouseButtonRelease;
    if (!on || (!mouse && t != QEvent::KeyPress)) return false;
    if (list_ && o == list_->viewport()) {
        if (!mouse) return false;
        if (t == QEvent::MouseButtonPress) { const auto* i = list_->itemAt(static_cast<QMouseEvent*>(e)->pos()); col_ = i ? i->data(Qt::UserRole).toInt() : -1; }
        return col_ >= 0 && drag(e, -1, col_);
    }
    if (o == page) {
        if (t != QEvent::MouseButtonPress) return false;
        QTimer::singleShot(0, this, [this] { pick(-1); });
        return true;
    }
    if (!o->property("item").isValid()) return false;
    const int i = o->property("item").toInt();
    if (mouse) { drag(e, i, -1); return true; }
    switch (static_cast<QKeyEvent*>(e)->key()) {
        case Qt::Key_Space: case Qt::Key_Return: QTimer::singleShot(0, this, [this, i] { pick(i); }); return true;
        case Qt::Key_Delete: QTimer::singleShot(0, this, [this, i] { remove(i); }); return true;
        default: return false;
    }
}
