// plumbprobe <probe.qml> [dump | toggle <src> <dst>]
// PLUMB_IMPORT: directory holding de/labystudio/plumb/private (the build's bin dir).
#include <QGuiApplication>
#include <QQmlApplicationEngine>

int main(int argc, char **argv)
{
    qputenv("QT_FORCE_STDERR_LOGGING", "1");
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.addImportPath(qEnvironmentVariable("PLUMB_IMPORT"));
    engine.load(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
    if (engine.rootObjects().isEmpty()) {
        return 2;
    }
    return app.exec();
}
