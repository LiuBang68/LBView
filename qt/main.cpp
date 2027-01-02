#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>
#include <QImage>
#include <QFileInfo>
#include <QStringList>
#include "serial/serialmanager.h"
#include "ui/thememanager.h"
#include "rtt/rttmanager.h"
#include "rtt/freertosmanager.h"
#include "logic/logicmanager.h"
#include "logic/logicwaveitem.h"
#include "plot/plotview.h"

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("LBView"));
    QCoreApplication::setApplicationName(QStringLiteral("LBView"));
    QCoreApplication::setApplicationVersion(QStringLiteral(LBVIEW_VERSION));
    // 窗口/任务栏图标（与 exe 内嵌图标一致）
    app.setWindowIcon(QIcon(QStringLiteral(":/app.ico")));
    QQuickStyle::setStyle("Basic");
    qmlRegisterType<LogicWaveItem>("LBView.Widgets", 1, 0, "LogicWaveItem");
    qmlRegisterType<PlotView>("LBView.Widgets", 1, 0, "PlotView");
    const QStringList args = app.arguments();

    ThemeManager themeManager;
    const int themeIdx = args.indexOf(QStringLiteral("--theme"));
    if (themeIdx >= 0 && themeIdx + 1 < args.size())
        themeManager.setCurrentTheme(args.at(themeIdx + 1));

    SerialManager manager;
    RttManager rttManager;
    FreeRtosManager freeRtosManager;
    LogicManager logicManager;
    QObject::connect(&rttManager, &RttManager::aboutToConnect, &freeRtosManager, &FreeRtosManager::stop);
    QObject::connect(&freeRtosManager, &FreeRtosManager::aboutToConnect, &rttManager, &RttManager::stop);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("themeManager"), &themeManager);
    engine.rootContext()->setContextProperty(QStringLiteral("serialManager"), &manager);
    engine.rootContext()->setContextProperty(QStringLiteral("rttManager"), &rttManager);
    engine.rootContext()->setContextProperty(QStringLiteral("freeRtosManager"), &freeRtosManager);
    engine.rootContext()->setContextProperty(QStringLiteral("logicManager"), &logicManager);
    engine.rootContext()->setContextProperty(QStringLiteral("appVersion"), QCoreApplication::applicationVersion());
    engine.loadFromModule("LBView", "Main");
    if (engine.rootObjects().isEmpty())
        return -1;

    if (args.contains(QStringLiteral("--demo"))) {
        manager.loadDemoData();
        rttManager.loadDemoData();
        freeRtosManager.loadDemoData();
        logicManager.loadDemoData();
    }

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (window && window->visibility() != QWindow::Maximized) {
        const QRect avail = window->screen()->availableGeometry();
        QRect g = window->geometry();
        if (g.width() > avail.width() || g.height() > avail.height())
            g.setSize(QSize(qMin(g.width(), avail.width()), qMin(g.height(), avail.height())));
        if (g.right() > avail.right()) g.moveRight(avail.right());
        if (g.bottom() > avail.bottom()) g.moveBottom(avail.bottom());
        if (g.left() < avail.left()) g.moveLeft(avail.left());
        if (g.top() < avail.top()) g.moveTop(avail.top());
        window->setGeometry(g);
    }
    const int tabIdx = args.indexOf(QStringLiteral("--tab"));
    if (window && tabIdx >= 0 && tabIdx + 1 < args.size()) {
        QString tab = args.at(tabIdx + 1);
        if (tab == QLatin1String("plot")) // 数据绘图已并入串口工作台
            tab = QStringLiteral("serial");
        window->setProperty("currentTab", tab);
    }
    if (window && args.contains(QStringLiteral("--theme-menu")))
        QMetaObject::invokeMethod(window, "openThemePopup");

    const int idx = args.indexOf(QStringLiteral("--screenshot"));
    if (window && idx >= 0 && idx + 1 < args.size()) {
        const QString out = QFileInfo(args.at(idx + 1)).absoluteFilePath();
        QTimer::singleShot(1800, window, [window, out]() {
            const QImage img = window->grabWindow();
            img.save(out);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
