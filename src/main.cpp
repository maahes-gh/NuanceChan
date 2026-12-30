#include "window.h"
#include <QApplication>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("NuanceChan");
    app.setApplicationName("NuanceChan");
    app.setApplicationVersion(VERSION);
    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(":/src/app.ico"));
    QFont font("Yu Gothic UI");
    font.setPixelSize(13);
    app.setFont(font);
    Window window;
    window.show();
    window.take(app.arguments().mid(1));
    return app.exec();
}
