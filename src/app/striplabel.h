// The texts beside the menus: messages, sums and so on.
#pragma once
#include <QEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QStyle>
#include <QToolTip>
#include <algorithm>
#include <map>
#include <vector>

// One line that is cut short with "..." when there is no room, and is then shown whole in a tooltip
class StripLabel : public QLabel {
public:
    explicit StripLabel(const QString& name) {
        setObjectName(name);
        setTextFormat(Qt::PlainText);
        setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        hide();
    }
    void setText(const QString& t) {
        QLabel::setText(t);
        setVisible(!t.isEmpty());
    }
    void reserve(const QStringList& texts) { reserved_ = texts; updateGeometry(); }  // room for the longest of these
    void setBrief(const QString& t) { brief_ = t; updateGeometry(); }  // shown instead when the text doesn't fit
    int briefWidth() const { return brief_.isEmpty() ? 0 : fontMetrics().horizontalAdvance(brief_) + 1; }
    bool isCut() const { return fontMetrics().horizontalAdvance(text()) > width(); }

    QSize sizeHint() const override {
        int w = fontMetrics().horizontalAdvance(text());
        for (const QString& t : reserved_) w = std::max(w, fontMetrics().horizontalAdvance(t));
        return {w + 1, fontMetrics().height()};
    }
    QSize minimumSizeHint() const override { return {0, fontMetrics().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QString& t = isCut() && briefWidth() && briefWidth() <= width() ? brief_ : text();
        style()->drawItemText(&p, rect(), alignment() | Qt::TextSingleLine, palette(), isEnabled(),
                              fontMetrics().elidedText(t, Qt::ElideRight, width()), foregroundRole());
    }
    bool event(QEvent* e) override {
        if (e->type() == QEvent::ToolTip) {
            if (isCut()) QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), text().toHtmlEscaped(), this);
            else QToolTip::hideText();
            return true;
        }
        return QLabel::event(e);
    }

private:
    QStringList reserved_;
    QString brief_;
};

// Labels in a row against the right edge. When there isn't room for all of them, the most important get theirs first
class Strip : public QWidget {
public:
    Strip(std::vector<StripLabel*> leftToRight, std::vector<StripLabel*> byImportance) : row_(std::move(leftToRight)), important_(std::move(byImportance)) {
        for (auto* l : row_) l->setParent(this);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    QSize sizeHint() const override { return {0, fontMetrics().height()}; }

protected:
    bool event(QEvent* e) override {
        if (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) place();
        return QWidget::event(e);
    }

private:
    static constexpr int kGap = 16;
    void place() {
        std::map<StripLabel*, int> widths;
        int room = width();
        for (auto* l : important_) {
            if (l->isHidden()) continue;
            const int full = l->sizeHint().width(), w = std::min(full, room - kGap);
            if (w < std::min(full, l->briefWidth() ? l->briefWidth() : 8 * fontMetrics().averageCharWidth())) continue;  // too little to read
            widths[l] = w;
            room -= w + kGap;
        }
        int x = width();
        for (auto it = row_.rbegin(); it != row_.rend(); ++it) {
            const auto w = widths.find(*it);
            if (w == widths.end()) { (*it)->setGeometry(0, 0, 0, 0); continue; }
            x -= w->second + kGap;
            (*it)->setGeometry(x, 0, w->second, height());
        }
    }
    std::vector<StripLabel*> row_, important_;
};
