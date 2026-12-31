#include "language.h"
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
    chooseLanguage();
    QtWords words;
    app.installTranslator(&words);
    auto window = new Window; // another one takes its place when the language is changed
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    window->take(app.arguments().mid(1));
    return app.exec();
}
