#include "theme.h"
#include <QApplication>

namespace {
// Slate blue and gold face each other on the colour wheel (225 and 40 degrees).
// Blue carries the program, gold is kept for the one thing that comes next.
const Theme light{false,
                  "#ffffff", "#ffffff",
                  "#171717", "#53535b", "#63636b",
                  "#dde1ec",
                  "#dfb766", "#78541d",
                  QColor(0, 0, 32, 44), QColor(0, 0, 22, 9), QColor(0, 0, 22, 20),
                  "#5668b0", "#a06a10",
                  "#b3362b"};
const Theme dark{true,
                 "#0c0c10", "#1b1b21",
                 "#f4f2ee", "#b7b6bb", "#8d8d96",
                 "#34384a",
                 "#d4b483", "#d9bd90",
                 QColor(255, 255, 255, 40), QColor(255, 255, 255, 12), QColor(255, 255, 255, 26),
                 "#8697e0", "#b98f4a",
                 "#f0a196"};
const Theme *current = &dark;

const char *const styleSheet = R"(
    QPushButton, QComboBox {
        background: @fill; color: @ink; border: 1px solid @line; border-radius: 6px;
        padding: 6px 12px; selection-background-color: @chosen; selection-color: @ink;
    }
    QLineEdit { background: @fill; color: @ink; border: 1px solid @muted; border-radius: 6px; padding: 8px 10px;
        selection-background-color: @chosen; selection-color: @ink; }
    QLineEdit:focus { border-color: @ink; }
    QLabel#alarm { color: @alarm; }
    QPushButton#link { padding: 2px 9px; }
    QComboBox { padding: 6px 26px 6px 9px; combobox-popup: 0; }
    QComboBox::drop-down { width: 26px; border: none; }
    QComboBox::down-arrow { image: none; }
    QComboBox QAbstractItemView { background: @surface; color: @ink; border: 1px solid @line; outline: none;
        selection-background-color: @chosen; selection-color: @ink; }
    QComboBox QAbstractItemView::item { min-height: 28px; }
    QPushButton:enabled:hover, QComboBox:enabled:hover { border-color: @muted; background: @hover; }
    QPushButton:pressed { background: @line; }
    QPushButton:disabled, QComboBox:disabled { color: @muted; background: transparent; }
    QPushButton:focus, QComboBox:focus { border-color: @ink; }
    QPushButton#primary, QPushButton#goal { font-weight: bold; }
    QPushButton#primary:enabled { background: @chosen; border-color: @chosen; }
    QPushButton#primary:enabled:hover { border-color: @second; }
    QPushButton#primary:enabled:focus { border-color: @ink; }
    QPushButton#goal, QPushButton#open { padding: 9px 22px; font-size: 14px; font-weight: bold; }
    QPushButton#goal:enabled, QPushButton#open:enabled { background: @gold; color: #19140e; border-color: @gold; }
    QPushButton#goal:enabled:hover, QPushButton#open:enabled:hover { background: @bright; border-color: @bright; }
    QPushButton#goal:enabled:focus, QPushButton#open:enabled:focus { border: 2px solid @ink; padding: 8px 21px; }
    QRadioButton { background: @fill; color: @second; border: 1px solid @line; padding: 6px 16px; spacing: 0; }
    QRadioButton#pace0 { border-top-left-radius: 6px; border-bottom-left-radius: 6px; }
    QRadioButton#pace2 { border-top-right-radius: 6px; border-bottom-right-radius: 6px; }
    QRadioButton::indicator { height: 0; width: 0; }
    QRadioButton:enabled:hover { background: @hover; color: @ink; }
    QRadioButton:checked { background: @chosen; color: @ink; font-weight: bold; border-color: @data; }
    QRadioButton:focus { border: 2px solid @ink; padding: 5px 15px; }
    QRadioButton:disabled { color: @muted; background: transparent; border-color: @line; }
    QPushButton#icon { background: transparent; border-color: transparent; padding: 6px; }
    QPushButton#icon:enabled:hover { background: @hover; }
    QPushButton#icon:focus { border-color: @ink; }
    QPushButton#updateAvailable { color: @ink; background: @chosen; border-color: @data; font-weight: bold; }
    QPushButton#updateAvailable:hover, QPushButton#updateAvailable:focus { border-color: @ink; }
    QLabel#appTitle { font-size: 21px; font-weight: bold; }
    QLabel#updateState { font-size: 14px; font-weight: bold; }
    QCheckBox { spacing: 8px; }
    QCheckBox::indicator { width: 18px; height: 18px; }
    QLabel#field, QLabel#detail { color: @second; }
    QLabel#summary { font-size: 14px; }
    QToolTip { background: @surface; color: @ink; border: 1px solid @line; padding: 4px; }
    QScrollBar:vertical { background: transparent; width: 7px; }
    QScrollBar::handle:vertical { background: rgba(145,145,160,80); border-radius: 3px; min-height: 30px; }
    QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
)";
} // namespace

const Theme &theme() { return *current; }

void setTheme(bool on) {
    current = on ? &dark : &light;
    const auto &t = *current;
    QPalette colors;
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText}) {
        colors.setColor(role, t.ink);
        colors.setColor(QPalette::Disabled, role, t.muted);
    }
    for (auto role : {QPalette::Base, QPalette::Button, QPalette::ToolTipBase})
        colors.setColor(role, t.surface);
    colors.setColor(QPalette::Window, t.base);
    colors.setColor(QPalette::AlternateBase, t.base);
    colors.setColor(QPalette::PlaceholderText, t.muted);
    colors.setColor(QPalette::Highlight, t.chosen);
    colors.setColor(QPalette::HighlightedText, t.ink);
    colors.setColor(QPalette::Accent, t.ink);
    colors.setColor(QPalette::Link, t.sign);
    QApplication::setPalette(colors);

    const auto name = [](const QColor &c) {
        return QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    };
    QString style(styleSheet);
    for (const auto &[token, color] :
         {std::pair{"@fill", t.fill}, {"@hover", t.hover}, {"@line", t.line}, {"@surface", t.surface},
          {"@ink", t.ink}, {"@second", t.second}, {"@muted", t.muted}, {"@chosen", t.chosen},
          {"@gold", t.gold}, {"@bright", t.gold.lighter(110)}, {"@data", t.data}, {"@alarm", t.alarm}})
        style.replace(token, name(color));
    qApp->setStyleSheet(style);
}

void paintBackdrop(QWidget *widget) {
    QPainter p(widget);
    p.fillRect(widget->rect(), theme().base);
    p.scale(widget->width(), widget->height());
    const auto glow = [&](double x, double y, double radius, QColor color) {
        QRadialGradient gradient(x, y, radius);
        gradient.setColorAt(0, color);
        color.setAlpha(0);
        gradient.setColorAt(1, color);
        p.fillRect(QRectF(0, 0, 1, 1), gradient);
    };
    const bool on = theme().dark;
    glow(.08, .04, .62, on ? "#1a2035" : "#e2e7f6");
    glow(.94, .18, .48, on ? "#151725" : "#edf0f7");
    glow(.19, .98, .38, on ? "#101423" : "#edf0f7");
    glow(.81, .96, .48, on ? "#2a2115" : "#fbecd0");
}
