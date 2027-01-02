#include "theme.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QSvgRenderer>

#include "icons.h"

#include <QHash>

static Theme g;
static QHash<QString, QIcon> drawn;  // icons in the colors of now
const Theme& Theme::current() { return g; }

static Theme light() {
    return {false, "#ffffff", "#f3f5f7", "#ffffff", "#d9dee4", "#e4e8ec", "#1b232d", "#56616e", "#0b6a80", "#ffffff",
            "#e0f0f4", "#e9edf1", "#f6f8f9", "#b3261e", "#1c6b3f", "#e0f2e7", "#8a3fa8", "#1c6b3f"};
}
static Theme dark() {
    return {true, "#171c22", "#20262d", "#1b2127", "#39424c", "#2a323a", "#e8ecf0", "#a3aeba", "#5cc0d6", "#0d1a1f",
            "#1d3a43", "#2b333c", "#1e242b", "#ff9a92", "#7fd3a0", "#1e3a2a", "#d3a0e8", "#7fd3a0"};
}
QColor Theme::person(int i) {
    static const QRgb all[] = {0xB3401F, 0x7B3FB5, 0xB0245E, 0x2F6F3E, 0x8A5A00, 0x3D5AC9, 0x5B6B12, 0x8C3B3B, 0x4A5568, 0x006D5B};
    return QColor::fromRgb(all[size_t(std::max(0, i)) % std::size(all)]);
}
QColor Theme::ref(int i) {
    static const char* const l[] = {"#1f5fc4", "#a8500a", "#1c6b3f", "#8a3fa8", "#b3261e", "#0b6a80"};
    static const char* const d[] = {"#8ab4f8", "#f0a566", "#7fd3a0", "#d3a0e8", "#ff9a92", "#5cc0d6"};
    return QColor((g.dark ? d : l)[i % 6]);
}

static void initResources() { Q_INIT_RESOURCE(app); }
void Theme::apply(int mode) {
    initResources();
    drawn.clear();
    static const QPalette system = qApp->palette();
    g = (mode == 2 || (mode == 0 && system.color(QPalette::Window).lightness() < 128)) ? ::dark() : light();
    qApp->setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window, g.chrome);
    p.setColor(QPalette::WindowText, g.ink);
    p.setColor(QPalette::Base, g.bg);
    p.setColor(QPalette::AlternateBase, g.sect);
    p.setColor(QPalette::Text, g.ink);
    p.setColor(QPalette::Button, g.bar);
    p.setColor(QPalette::ButtonText, g.ink);
    p.setColor(QPalette::Highlight, g.acc);
    p.setColor(QPalette::HighlightedText, g.accInk);
    p.setColor(QPalette::PlaceholderText, g.mute);
    p.setColor(QPalette::ToolTipBase, g.bar);
    p.setColor(QPalette::ToolTipText, g.ink);
    p.setColor(QPalette::Link, g.acc);
    for (auto r : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, g.dark ? QColor("#66717d") : QColor("#9aa4ae"));
    qApp->setPalette(p);
    QString css = R"(
QMenuBar { background: @chrome; padding: 2px 4px; spacing: 1px; }
QMenuBar::item { padding: 5px 4px; border-radius: 5px; background: transparent; }
QMenuBar::item:selected { background: @hover; }
QMenu { background: @bar; border: 1px solid @line; padding: 5px; }
QMenu::item { padding: 6px 26px 6px 26px; border-radius: 4px; }
#borderMenu::item { padding: 5px 26px 5px 54px; }
QMenu::item:selected { background: @tint; color: @acc; }
QMenu::item:disabled { color: @mute; }
QMenu::separator { height: 1px; background: @line; margin: 5px 4px; }
QToolBar { background: @bar; border: 0; border-bottom: 1px solid @line; padding: 6px 10px; spacing: 3px; }
QToolBar::separator { width: 1px; background: @line; margin: 5px 5px; }
QToolButton { border: 0; border-radius: 5px; padding: 6px; color: @ink; background: transparent; }
QToolButton:hover { background: @hover; }
QToolButton:pressed, QToolButton:checked { background: @tint; color: @acc; }
QToolButton[popupMode="1"] { padding-right: 17px; }
QToolButton::menu-button { border: 0; width: 15px; }
QToolButton::menu-button:hover { background: @hover; }
QToolButton[popupMode="2"]::menu-indicator { image: none; }
#qt_toolbar_ext_button { qproperty-icon: url(:/down-@mode.png); min-width: 18px; padding: 4px 1px; }
QToolButton:focus, QPushButton:focus { outline: none; border: 1px solid @acc; }
QComboBox { background: @bar; border: 1px solid @line; border-radius: 5px; padding: 4px 8px; min-height: 20px; }
QComboBox::drop-down { border: 0; width: 22px; }
QComboBox::down-arrow { image: url(:/down-@mode.png); width: 13px; height: 13px; }
QToolButton::menu-arrow, QToolButton::menu-indicator { image: url(:/down-@mode.png); width: 10px; height: 10px; }
QComboBox:focus { border-color: @acc; }
QComboBox QAbstractItemView { background: @bar; border: 1px solid @line; selection-background-color: @tint; selection-color: @acc; }
QLineEdit { background: @bg; border: 1px solid @line; border-radius: 5px; padding: 5px 8px; selection-background-color: @acc; selection-color: @accink; }
QLineEdit:focus { border-color: @acc; }
QPlainTextEdit#columnAbout { background: @bg; border: 1px solid @line; border-radius: 5px; padding: 1px 4px; selection-background-color: @acc; selection-color: @accink; }
QPlainTextEdit#columnAbout:focus { border-color: @acc; }
QPushButton { background: @bar; border: 1px solid @line; border-radius: 5px; padding: 6px 14px; }
QPushButton:hover { background: @hover; }
QPushButton:disabled { color: @mute; }
QPushButton[primary="true"] { background: @acc; color: @accink; border-color: @acc; font-weight: 600; }
QPushButton[primary="true"]:disabled { background: @hover; color: @mute; border-color: @line; }
#topRow { background: @chrome; }
#topRow QLabel { color: @mute; }
QTabBar { background: @chrome; }
QTabBar::tab { background: transparent; color: @mute; padding: 7px 14px; border: 0; border-top: 2px solid transparent; }
QTabBar::tab:hover { color: @ink; background: @hover; }
QTabBar::tab:selected { background: @bar; color: @acc; border-top: 2px solid @acc; font-weight: 600; }
QListWidget { background: transparent; border: 0; outline: none; }
QListWidget::item { padding: 7px 9px; border-radius: 5px; }
QListWidget::item:hover { background: @hover; }
QListWidget::item:selected { background: @tint; color: @acc; }
#formulaRow, #panel { background: @bar; }
#formulaRow { border-bottom: 1px solid @line; }
#panel { border-left: 1px solid @line; }
#tabRow { background: @chrome; border-top: 1px solid @line; }
#notice, #namesNotice { background: @tint; border-bottom: 1px solid @line; }
#syncBar { background: @bar; border-bottom: 1px solid @line; }
#syncBar QLabel { color: @mute; }
#syncBar[bad="true"] { background: @tint; }
#syncBar[bad="true"] QLabel { color: @ink; }
#viewPanel { background: @bar; border: 1px solid @line; border-radius: 8px; }
#viewPanel QScrollArea, #viewBody { background: transparent; }
#conditionSet { background: @sect; border: 1px solid @line; border-radius: 6px; }
#viewPanel QListWidget { background: transparent; }
#cellPopup { background: @bar; border: 1px solid @line; border-radius: 8px; }
#cellPopup QListWidget::item, #cellPopup QListWidget::item:selected { background: transparent; }
#textTools { background: @bar; border-bottom: 1px solid @line; border-top-left-radius: 8px; border-top-right-radius: 8px; }
#richEdit { background: @bg; border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; }
#formBar { background: @bar; border-bottom: 1px solid @line; }
#formName, #formHead, #formQuestion { font-weight: 600; }
#formPage { background: @bg; }
#formLeft { background: @bar; border-right: 1px solid @line; }
#formSettings { background: @bar; border-left: 1px solid @line; }
#formColumns { background: transparent; }
#formTitle { font-size: 24px; font-weight: 700; }
#formSectionTitle { font-size: 17px; font-weight: 700; }
#formSection { border: 1px solid @line; border-radius: 8px; }
#formCard { border: 1px solid transparent; border-radius: 6px; }
#formCard[editable="true"]:hover { border: 1px solid @line; }
#formCard[picked="true"], #formCard[picked="true"]:hover { border: 1px solid @acc; }
#formBadge { color: @acc; }
#formError { color: @neg; }
#formDrop { background: @acc; }
RichEdit[formText="true"] { background: @bg; border: 1px solid @line; border-radius: 5px; }
RichEdit[formText="true"]:focus { border-color: @acc; }
#formView QCheckBox::indicator, #interfaceView QCheckBox::indicator, #newPage QCheckBox::indicator, #reportView QCheckBox::indicator, #formView QRadioButton::indicator, #filterDialog QRadioButton::indicator { width: 14px; height: 14px; border: 1px solid @mute; background: @bg; }
#formView QCheckBox::indicator, #interfaceView QCheckBox::indicator, #newPage QCheckBox::indicator, #reportView QCheckBox::indicator { border-radius: 4px; }
#formView QRadioButton::indicator, #filterDialog QRadioButton::indicator { border-radius: 8px; }
#formView QCheckBox::indicator:checked, #interfaceView QCheckBox::indicator:checked, #newPage QCheckBox::indicator:checked, #reportView QCheckBox::indicator:checked { background: @acc; border-color: @acc; image: url(:/check-@mode.png); }
#formView QRadioButton::indicator:checked, #filterDialog QRadioButton::indicator:checked { border: 5px solid @acc; width: 6px; height: 6px; }
QListWidget::indicator { width: 14px; height: 14px; border: 1px solid @mute; border-radius: 4px; background: @bg; }
QListWidget::indicator:checked { background: @acc; border-color: @acc; image: url(:/check-@mode.png); }
QListWidget::indicator:disabled { border-color: @line; }
QListWidget::indicator:checked:disabled { background: @mute; border-color: @mute; }
#formView QCheckBox:focus, #formView QRadioButton:focus { color: @acc; }
#formView QCheckBox::indicator:disabled, #formView QRadioButton::indicator:disabled { border-color: @line; }
#facesLeft { background: @chrome; border-right: 1px solid @line; }
#facePages { background: transparent; border: 0; outline: 0; }
#facePages::item { padding: 6px 4px; border-radius: 5px; }
#facePages::item:hover { background: @hover; }
#facePages::item:selected { background: @tint; color: @acc; }
#facePage, #recordPage { background: @bg; }
#facePageTitle, #calendarTitle { font-weight: 700; }
#facePageTitle { font-size: 18px; }
#calendarTitle { font-size: 15px; padding-right: 6px; }
#overviewTitle { font-size: 28px; font-weight: 700; }
#nameSide { background: @bg; border-right: 1px solid @line; }
#nameList { background: transparent; border: 0; }
#recordSide { background: @bar; border-left: 1px solid @line; }
#recordScroll, #recordIn, #cardsView { background: transparent; }
#recordLabel { color: @mute; }
QLabel#recordTitle { font-size: 20px; font-weight: 700; }
QLineEdit#recordTitle { font-size: 20px; font-weight: 700; background: transparent; border: 1px solid transparent; padding: 3px 4px; margin-left: -5px; }
QLineEdit#recordTitle:hover { border-color: @line; }
QLineEdit#recordTitle:focus { border-color: @acc; background: @bg; }
#faceSideBox { background: @bar; border-left: 1px solid @line; }
#faceSide { background: @bar; }
#faceSide #formSettings { border: 0; }
#faceTabs { background: @bar; border-bottom: 1px solid @line; }
#faceTabs::tab { padding: 9px 12px 8px 12px; border: 0; border-bottom: 2px solid transparent; }
#faceTabs::tab:selected { background: @bar; color: @acc; border: 0; border-bottom: 2px solid @acc; font-weight: 600; }
#faceTabs::tab:disabled { color: @line; }
#faceTray { background: transparent; border-top: 1px solid @line; }
#faceItems, #faceColumns { background: transparent; border: 0; }
#faceItems::item, #faceColumns::item { padding: 5px 6px; }
#reportView { background: @bg; }
#reportList, #reportFields { background: transparent; border: 0; outline: 0; }
#reportList::item { padding: 5px 4px; border-radius: 5px; }
#reportFields::item { padding: 3px 4px; border-radius: 5px; }
#reportList::item:hover, #reportFields::item:hover { background: @hover; }
#reportList::item:selected, #reportFields::item:selected { background: @tint; color: @acc; }
#reportMarks { background: @bar; border-right: 1px solid @line; }
#reportMarksIn { background: @bar; }
QToolButton[tile="true"] { background: @bg; border: 1px solid @line; border-radius: 6px; padding: 6px 1px 4px 1px; }
QToolButton[tile="true"]:hover { background: @hover; }
QToolButton[tile="true"]:focus, QToolButton[tile="true"][over="true"] { border: 1px solid @acc; background: @tint; }
#shelfRow { background: @bar; border: 1px solid @line; border-radius: 6px; }
#reportFrame { background: @bar; border: 1px solid @line; border-radius: 6px; }
#reportChart { background: transparent; border: 0; }
#reportChart QScrollBar, #reportChart::corner { background: transparent; }
#reportChart QScrollBar:vertical { width: 13px; margin: 8px 2px 8px 0; }
#reportChart QScrollBar:horizontal { height: 13px; margin: 0 8px 2px 8px; }
#reportTitle { font-size: 18px; font-weight: 700; background: transparent; border: 1px solid transparent; padding: 2px 4px; }
#reportAbout { background: transparent; border: 1px solid transparent; padding: 1px 4px; }
#reportTitle:hover, #reportAbout:hover { border-color: @line; }
#reportTitle:focus, #reportAbout:focus { border-color: @acc; background: @bg; }
#toDashboard::menu-indicator { image: none; }
QToolButton[boardFilter="true"] { background: @bar; border: 1px solid @line; border-radius: 6px; padding: 5px 9px; }
QToolButton[boardFilter="true"]:hover { background: @hover; }
QToolButton[boardFilter="true"][on="true"] { border-color: @acc; color: @acc; }
#itemWords, #calcFormula { background: @bg; border: 1px solid @line; border-radius: 5px; }
#optionRows { background: transparent; }
#columnNote { color: @neg; }
#columnRules { font-weight: 600; }
QCalendarWidget QWidget#qt_calendar_navigationbar { background: @bar; }
QCalendarWidget QToolButton { padding: 4px 8px; font-weight: 600; }
QCalendarWidget QToolButton::menu-indicator { image: none; }
QCalendarWidget QToolButton#qt_calendar_prevmonth { qproperty-icon: none; qproperty-text: "\2039"; }
QCalendarWidget QToolButton#qt_calendar_nextmonth { qproperty-icon: none; qproperty-text: "\203A"; }
QCalendarWidget QAbstractItemView { background: @bar; selection-background-color: @acc; selection-color: @accink; outline: 0; }
QCalendarWidget QAbstractItemView:disabled { color: @mute; }
QCalendarWidget QSpinBox { background: @bg; border: 1px solid @line; }
QTimeEdit { background: @bg; border: 1px solid @line; border-radius: 5px; padding: 4px 6px; }
#suggest { background: @bar; border: 1px solid @line; border-radius: 6px; }
#muted, #step { color: @mute; }
#chatScroll, #chat { background: transparent; }
#asked { background: @tint; border-radius: 8px; padding: 8px 11px; }
#step { border-left: 2px solid @line; padding: 1px 0 1px 9px; }
#problem { color: @neg; }
#asking { background: @sect; border: 1px solid @line; border-radius: 8px; }
#assistantInput { background: @bg; border: 1px solid @line; border-radius: 6px; padding: 4px; }
#assistantInput:focus { border-color: @acc; }
#assistantModel { color: @mute; padding: 2px 4px; }
#code { background: @sect; border: 1px solid @line; border-radius: 6px; }
#good { background: @greentint; color: @green; border-radius: 6px; padding: 8px 10px; }
#bad { background: @sect; color: @neg; border: 1px solid @neg; border-radius: 6px; padding: 8px 10px; }
QScrollBar { background: @chrome; border: 0; }
QAbstractScrollArea::corner { background: @chrome; border: 0; }
QScrollBar:vertical { width: 13px; }
QScrollBar:horizontal { height: 13px; }
QScrollBar::handle { background: @handle; border-radius: 4px; margin: 2px; }
QScrollBar::handle:hover { background: @mute; }
QScrollBar::handle:vertical { min-height: 32px; }
QScrollBar::handle:horizontal { min-width: 32px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QToolTip { background: @bar; color: @ink; border: 1px solid @line; padding: 4px; }
)";
    css.replace("@mode", g.dark ? "dark" : "light").replace("@handle", g.dark ? "#55606b" : "#b7bfc7");
    const std::pair<const char*, QColor> names[] = {{"@greentint", g.greenTint}, {"@accink", g.accInk}, {"@chrome", g.chrome}, {"@green", g.green}, {"@hover", g.hover},
        {"@line", g.line}, {"@mute", g.mute}, {"@tint", g.tint}, {"@sect", g.sect}, {"@bar", g.bar}, {"@ink", g.ink}, {"@acc", g.acc}, {"@neg", g.neg}, {"@bg", g.bg}};
    for (auto& [k, c] : names) css.replace(QLatin1String(k), c.name());
    qApp->setStyleSheet(css);
}

static QPixmap render(const QString& body, qreal scale, const QColor& ink) {
    QString svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='" + ink.name() +
                  "' stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'>" + body + "</svg>";
    svg.replace("@neg", g.neg.name()).replace("@acc", g.acc.name()).replace("@bar", g.bar.name());
    QPixmap px(QSize(18, 18) * scale);
    px.fill(Qt::transparent);
    QPainter p(&px);
    QSvgRenderer(svg.toUtf8()).render(&p);
    p.end();
    px.setDevicePixelRatio(scale);
    return px;
}
QIcon icon(const QString& name) {
    if (const auto i = drawn.constFind(name); i != drawn.constEnd()) return *i;
    const QString body = iconPaths().value(name);
    QIcon i;
    for (qreal s : {1.0, 1.5, 2.0, 3.0}) {
        i.addPixmap(render(body, s, g.ink));
        i.addPixmap(render(body, s, g.acc), QIcon::Normal, QIcon::On);
        i.addPixmap(render(body, s, g.dark ? QColor("#55606b") : QColor("#a9b2bb")), QIcon::Disabled);
    }
    return *drawn.insert(name, i);
}
QIcon appIcon() {
    static const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 22 22'><rect width='22' height='22' rx='5' fill='#0b6a80'/>"
        "<path d='M5 5h5v5H5zM12 12h5v5h-5z' fill='#fff'/><path d='M12 5h5v5h-5zM5 12h5v5H5z' fill='#fff' opacity='.45'/></svg>";
    QIcon i;
    for (int s : {16, 32, 48, 128, 256}) {
        QPixmap px(s, s);
        px.fill(Qt::transparent);
        QPainter p(&px);
        QSvgRenderer(svg).render(&p);
        p.end();
        i.addPixmap(px);
    }
    return i;
}
QString aboutTip(const std::string& about) { return "<p style='white-space:pre-wrap'>" + QString::fromStdString(about).toHtmlEscaped() + "</p>"; }
