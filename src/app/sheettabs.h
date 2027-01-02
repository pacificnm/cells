// The sheets' tabs. A tab that is dragged slides along with the mouse, and the workbook only hears about it when it is
// dropped: every change to the workbook is worked out, saved and sent to others, which is too much for each tab it passes.
#pragma once
#include <QGuiApplication>
#include <QMouseEvent>
#include <QTabBar>
#include <QVariant>
#include <functional>
#include <utility>

class SheetTabs : public QTabBar {
public:
    SheetTabs() {
        connect(this, &QTabBar::tabMoved, this, [this](int, int to) { if (held_) moved_ = true; else if (dropped) dropped(to); });
    }
    std::function<void(int at)> dropped;  // a tab has a new place

    bool held() const { return held_; }  // the mouse button is down on a tab
    void letGo() {  // as if the button came up now
        if (!held_) return;
        QMouseEvent e(QEvent::MouseButtonRelease, last_, mapToGlobal(last_), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        mouseReleaseEvent(&e);
    }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        const QVariant tab = tabData(tabAt(e->position().toPoint()));
        QTabBar::mousePressEvent(e);  // may go to another sheet
        last_ = e->position();
        if (e->button() != Qt::LeftButton || !tab.isValid()) return;
        held_ = true;
        moved_ = false;
        tab_ = tab;
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        last_ = e->position();
        QTabBar::mouseMoveEvent(e);
        if (held_ && !(e->buttons() & Qt::LeftButton)) letGo();  // it came up where nobody saw it
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        const bool was = e->button() == Qt::LeftButton && std::exchange(held_, false);
        QTabBar::mouseReleaseEvent(e);
        if (was) drop();
    }
    bool event(QEvent* e) override {
        const auto t = e->type();
        if (t == QEvent::Hide || t == QEvent::WindowDeactivate || (t == QEvent::Enter && !(QGuiApplication::mouseButtons() & Qt::LeftButton))) letGo();
        return QTabBar::event(e);
    }

private:
    void drop() {
        if (!std::exchange(moved_, false) || !dropped) return;
        // Qt says which tabs made room, not where the dragged one is
        for (int i = 0; i < count(); ++i) if (tabData(i) == tab_) { dropped(i); return; }
    }
    bool held_ = false, moved_ = false;
    QVariant tab_;  // the one that is held
    QPointF last_;
};
