// The colours of the program, in the order of their weight.
#pragma once
#include <QColor>
#include <QPainter>
#include <QWidget>

struct Theme {
    bool dark;
    QColor base, surface;
    QColor ink, second, muted; // text, weaker the less it matters
    QColor chosen;             // slate: what is chosen or confirmed
    QColor gold, sign;         // what to look at first: as a surface, as text
    QColor line, fill, hover;
    QColor tempo, velocity;    // the two curves, 30 degrees to both sides of what faces the gold
    QColor flag;               // the measures that need a look
    QColor alarm;
};

const Theme &theme();
void setTheme(bool dark); // for the whole program
QColor faded(QColor color, double part); // only this part of it is left

// The background of a window with its four faint lights.
void paintBackdrop(QPainter &painter, const QWidget *window);
