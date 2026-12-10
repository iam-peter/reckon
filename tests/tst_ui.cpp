// Loads the real UI offscreen and fails on any QML warning. Set
// RECKON_SCREENSHOT_DIR to also save screenshots of the window.

#include "core/Calculator.h"
#include "core/ScriptLibrary.h"
#include "ui/Fonts.h"
#include "ui/GraphView.h"

#include <QDir>
#include <QPainter>
#include <QGuiApplication>
#include <QStyleHints>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/qqmlextensionplugin.h>
#include <QtQuickTest/quicktest.h>

Q_IMPORT_QML_PLUGIN(Reckon_CorePlugin)
Q_IMPORT_QML_PLUGIN(ReckonPlugin)

using namespace Qt::StringLiterals;

namespace {

void screenshot(QQuickWindow *window, const QString &name)
{
    const QString dir = qEnvironmentVariable("RECKON_SCREENSHOT_DIR");
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    window->grabWindow().save(dir + u'/' + name + u".png"_s);
}

// Every item under `root` in the visual tree, where list delegates are.
QList<QQuickItem *> itemsUnder(QQuickItem *root)
{
    QList<QQuickItem *> items;
    for (QQuickItem *child : root->childItems()) {
        items.append(child);
        items.append(itemsUnder(child));
    }
    return items;
}

void type(QQuickWindow *window, const QString &text)
{
    for (const QChar &c : text)
        QTest::keyClick(window, c.unicode() >= 'a' && c.unicode() <= 'z' ? Qt::Key(c.toUpper().unicode()) : Qt::Key(c.unicode()),
                        Qt::NoModifier, 10);
}

} // namespace

class TestUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Settings and the saved state go to a throwaway location, not the user's.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"reckon-test"_s);
        QCoreApplication::setOrganizationDomain(u"reckon.test"_s);
        QCoreApplication::setApplicationName(u"reckon-test"_s);
        QSettings().clear();
        if (qEnvironmentVariableIsEmpty("RECKON_TEST_DEFAULT_RHI"))
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        QQuickStyle::setStyle(u"Fusion"_s);
        Fonts::registerBundled();
        QSettings settings;
        settings.setValue(u"view/page"_s, 0);
        settings.setValue(u"view/keypad"_s, true);
        settings.setValue(u"view/sidePanel"_s, true);
    }

    void graphTicksFollowTheScale()
    {
        GraphView graph;
        graph.setSize({460, 300});
        graph.resetView();
        QCOMPARE(graph.xStep(), 2.0);
        QCOMPARE(graph.yStep(), 2.0);
        // Resizing keeps the scale, and with it the spacing. Counting the
        // ticks the width holds instead flipped it to 5 at 419 pixels.
        for (int width = 200; width <= 1200; width += 3) {
            graph.setSize({qreal(width), qreal(150 + width / 3)});
            QCOMPARE(graph.xStep(), 2.0);
            QCOMPARE(graph.yStep(), 2.0);
        }
        graph.setSize({419, 300});
        QCOMPARE(graph.xStep(), 2.0);
        // Zooming changes it, through 1, 2 and 5 times powers of ten.
        graph.zoomOut();
        QCOMPARE(graph.xStep(), 5.0);
        for (int i = 0; i < 5; ++i)
            graph.zoomIn();
        QCOMPARE(graph.xStep(), 1.0);
        graph.setRange(0, 0.05, 0, 1000);
        QCOMPARE(graph.xStep(), 0.01);
        QCOMPARE(graph.yStep(), 200.0);
    }

    void graphDrawsCurvesOfEveryShape()
    {
        Calculator calc;
        GraphView graph;
        graph.setCalculator(&calc);
        graph.setSize({400, 400});
        graph.setRange(-10, 10, -10, 10);
        graph.setProperty("backgroundColor", QColor(Qt::white));
        auto curve = [](const QString &expression, const QString &color, const QString &from = {},
                        const QString &to = {}) {
            return QVariantMap{{u"expression"_s, expression}, {u"color"_s, color}, {u"visible"_s, true},
                               {u"from"_s, from}, {u"to"_s, to}};
        };
        graph.setCurves({curve(u"y = 8"_s, u"#000000"_s), curve(u"(3cos(t), 3sin(t))"_s, u"#ff0000"_s),
                         curve(u"r = 5"_s, u"#00ff00"_s, u"0"_s, u"pi"_s), curve(u"x^2 + y^2 = 49"_s, u"#0000ff"_s),
                         curve(u"1/x = y"_s, u"#ff00ff"_s)});
        QCOMPARE(graph.shapes(),
                 (QStringList{u"function"_s, u"parametric"_s, u"polar"_s, u"implicit"_s, u"implicit"_s}));
        QCOMPARE(graph.errors(), QStringList(5));
        QImage image(400, 400, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        graph.paint(&painter);
        painter.end();
        // Whether a color is drawn within a few pixels of (x, y).
        auto drawnNear = [&image](qreal x, qreal y, QColor color) {
            const int px = qRound((x + 10) / 20 * 400);
            const int py = qRound((10 - y) / 20 * 400);
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    const QColor c = image.pixelColor(px + dx, py + dy);
                    if (std::abs(c.red() - color.red()) + std::abs(c.green() - color.green())
                            + std::abs(c.blue() - color.blue()) < 60)
                        return true;
                }
            }
            return false;
        };
        QVERIFY(drawnNear(-4, 8, Qt::black));
        QVERIFY(drawnNear(0, 3, Qt::red));
        QVERIFY(drawnNear(-3, 0, Qt::red));
        // Half a turn: the top of the circle, not the bottom.
        QVERIFY(drawnNear(0, 5, Qt::green));
        QVERIFY(!drawnNear(0, -5, Qt::green));
        QVERIFY(drawnNear(7, 0, Qt::blue));
        QVERIFY(drawnNear(0, -7, Qt::blue));
        QVERIFY(drawnNear(2, 0.5, Qt::magenta));
        QVERIFY(drawnNear(-0.5, -2, Qt::magenta));
        // Not the jump across the pole at x = 0.
        QVERIFY(!drawnNear(0, 5.5, Qt::magenta));
        QVERIFY(!drawnNear(0, -5.5, Qt::magenta));
        // A table has the curves y = f(x) only.
        QVariantMap table = graph.table(u"-1"_s, u"1/2"_s, 3);
        QCOMPARE(table.value(u"columns"_s).toList(), QVariantList{0});
        QCOMPARE(table.value(u"rows"_s).toList(),
                 (QVariantList{QStringList{u"-1"_s, u"8"_s}, QStringList{u"-0.5"_s, u"8"_s},
                               QStringList{u"0"_s, u"8"_s}}));
        graph.setCurves({curve(u"1/x"_s, u"#000000"_s), curve(u"sqrt(x)"_s, u"#000000"_s)});
        table = graph.table(u"0"_s, u"pi"_s, 2);
        QCOMPARE(table.value(u"rows"_s).toList(),
                 (QVariantList{QStringList{u"0"_s, u"—"_s, u"0"_s},
                               QStringList{u"3.14159"_s, u"0.31831"_s, u"1.77245"_s}}));
        QCOMPARE(graph.table(u"0"_s, u"0"_s, 2).value(u"error"_s).toString(),
                 u"The table needs a finite start and a step other than 0"_s);
        QVERIFY(!graph.table(u"("_s, u"1"_s, 2).value(u"error"_s).toString().isEmpty());
        // Mistakes in a range or an expression are shown.
        graph.setCurves({curve(u"cos(t), sin(t)"_s, u"#ff0000"_s, u"2"_s, u"1"_s), curve(u"x^2 + = 1"_s, u"#000000"_s)});
        QCOMPARE(graph.errors().size(), 2);
        QVERIFY(!graph.errors()[0].isEmpty());
        QVERIFY(!graph.errors()[1].isEmpty());
        // What a curve is drawn over is not counted as a variable of the user's.
        calc.evaluate(u"t = 4"_s);
        calc.setCurveExpressions({u"cos(t), sin(t)"_s});
        QCOMPARE(calc.replaceInCurve(u"cos(t), a sin(t)"_s, u"t"_s, u"4"_s), u"cos(t), a sin(t)"_s);
        QCOMPARE(calc.replaceInCurve(u"a x"_s, u"a"_s, u"4"_s), u"(4) x"_s);
    }

    void loadsWithoutWarnings()
    {
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&warnings](const QList<QQmlError> &w) { warnings += w; });

        // Scripts go to a folder of this run, where the example is the only one.
        QTemporaryDir scripts;
        engine.setInitialProperties({{u"initialSession"_s, QString()}, {u"restoreSession"_s, false},
                                     {u"scriptDirectory"_s, scripts.path()}});
        engine.loadFromModule("Reckon", "Main");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QCOMPARE(window->property("font").value<QFont>().family(), u"Inter"_s);

        auto *calc = window->property("calculator").value<Calculator *>();
        QVERIFY(calc);
        auto *editor = window->findChild<QQuickItem *>(u"editor"_s);
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("inputFocused").toBool());

        // Typing an expression and pressing Enter puts it into the history.
        type(window, u"x = 2 + 3"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->count(), 1);
        QCOMPARE(calc->history()->resultAt(0), u"5"_s);
        type(window, u"sin(x) + 1 / 0"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->count(), 2);
        auto *status = window->findChild<QQuickItem *>(u"statusMessage"_s);
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), u"Division by zero"_s);

        // The preview shows the result while typing.
        type(window, u"x * 10"_s);
        auto *preview = window->findChild<QQuickItem *>(u"preview"_s);
        QVERIFY(preview);
        QTRY_COMPARE(preview->property("text").toString(), u"50"_s);
        // Completing "sq" with Tab gives sqrt(.
        QTest::keyClick(window, Qt::Key_Escape);
        type(window, u"sq"_s);
        QTRY_VERIFY(editor->property("completing").toBool());
        QTest::keyClick(window, Qt::Key_Tab);
        QCOMPARE(editor->property("text").toString(), u"sqrt("_s);
        QTest::keyClick(window, Qt::Key_Escape);
        // Up brings the last expression back.
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(editor->property("text").toString(), u"sin(x) + 1 / 0"_s);
        QTest::keyClick(window, Qt::Key_Escape);

        // The script pane runs against the same calculator and plots into
        // a graph of its own, leaving the Graph tab and the tab alone.
        auto *scriptPane = window->findChild<QQuickItem *>(u"scriptPane"_s);
        QVERIFY(scriptPane);
        auto *library = scriptPane->property("library").value<ScriptLibrary *>();
        QVERIFY(library);
        QCOMPARE(library->directory(), scripts.path());
        // Three tabs, the calculator first.
        auto *pages = window->findChild<QQuickItem *>(u"pages"_s);
        QVERIFY(pages);
        QCOMPARE(pages->property("currentIndex").toInt(), 0);
        auto *graphPane = window->findChild<QQuickItem *>(u"graphPane"_s);
        QVERIFY(graphPane);
        auto *graph = graphPane->property("graph").value<QQuickItem *>();
        QVERIFY(graph);
        const QVariantList ownCurves = graph->property("curves").toList();
        QVERIFY(QMetaObject::invokeMethod(scriptPane, "run"));
        QCOMPARE(library->names(), QStringList{u"Example"_s});
        QTRY_VERIFY(calc->script()->output().contains(u"cube(3) = 27"_s));
        // Each run makes the figure's axes, and their graphs, anew.
        QQuickItem *scriptGraph = nullptr;
        const auto fetchGraph = [&] {
            scriptGraph = scriptPane->property("graph").value<QQuickItem *>();
            return scriptGraph != nullptr;
        };
        QTRY_VERIFY(fetchGraph());
        // The first of an item of the axes' views, which the window does not own.
        const auto axesItem = [scriptPane](const QString &name) -> QQuickItem * {
            for (QQuickItem *item : itemsUnder(scriptPane)) {
                if (item->objectName() == name)
                    return item;
            }
            return nullptr;
        };
        // Two curves of expressions and a series of data, MATLAB style.
        QTRY_COMPARE(scriptGraph->property("errors").toStringList(), (QStringList{QString(), QString(), QString()}));
        QCOMPARE(scriptGraph->property("curves").toList().size(), 0);
        QVariantList values;
        QVERIFY(QMetaObject::invokeMethod(scriptGraph, "valuesAt", Q_RETURN_ARG(QVariantList, values),
                                          Q_ARG(qreal, 2.0)));
        QCOMPARE(values.size(), 3);
        QCOMPARE(values[0].toDouble(), 0.4);
        QVERIFY(std::isnan(values[2].toDouble()));
        QCOMPARE(scriptPane->property("curves").toList().size(), 2);
        QCOMPARE(graph->property("curves").toList(), ownCurves);
        QCOMPARE(pages->property("currentIndex").toInt(), 0);
        // The picture has the script's curves in the Graph tab, as copied.
        QVERIFY(QMetaObject::invokeMethod(graphPane, "clear"));
        QVERIFY(QMetaObject::invokeMethod(scriptPane, "copyToGraphRequested",
                                          Q_ARG(QVariant, scriptPane->property("curves"))));
        QTRY_COMPARE(graph->property("curves").toList().size(), 2);

        // A few more for the pictures: the calculator, the graph, the script.
        for (const QString &expression : {u"f(x) = x^2 - 3x + 2"_s, u"f(4)"_s, u"pi sqrt(2)"_s,
                                          u"0xFF and 0b1111"_s, u"12!"_s, u"average(3, 5, 8)"_s}) {
            type(window, expression);
            QTest::keyClick(window, Qt::Key_Return);
        }
        QTRY_COMPARE(calc->history()->count(), 8);
        QVERIFY(QMetaObject::invokeMethod(graphPane, "addCurve", Q_ARG(QString, u"f(x)"_s), Q_ARG(QString, QString())));
        type(window, u"2 ans"_s);
        QTRY_COMPARE(preview->property("text").toString(), u"10.6666666666667"_s);
        screenshot(window, u"main"_s);
        QTest::keyClick(window, Qt::Key_Escape);

        // The bit field: the bits of what is typed, which clicks flip.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        auto *bitField = window->findChild<QQuickItem *>(u"bitField"_s);
        QVERIFY(bitField);
        QTRY_VERIFY(bitField->isVisible());
        type(window, u"0xF0"_s);
        QTRY_COMPARE(bitField->property("bits").toString(), QString(56, u'0') + u"11110000"_s);
        QQuickItem *bit0 = nullptr;
        for (QQuickItem *item : itemsUnder(bitField)) {
            if (item->objectName() == u"bit0"_s)
                bit0 = item;
        }
        QVERIFY(bit0);
        QTRY_VERIFY(bit0->width() > 0);
        QTest::mouseClick(window, Qt::LeftButton, {}, bit0->mapToScene({bit0->width() / 2, bit0->height() / 2}).toPoint());
        QTRY_COMPARE(editor->property("text").toString(), u"241"_s);
        QCOMPARE(bitField->property("bits").toString(), QString(56, u'0') + u"11110001"_s);
        QTest::qWait(50);
        screenshot(window, u"bits"_s);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(!bitField->isVisible());

        // The View menu's shortcuts pick the tab, one at a time.
        QTest::keyClick(window, Qt::Key_G, Qt::ControlModifier);
        QTRY_COMPARE(pages->property("currentIndex").toInt(), 1);
        QTRY_VERIFY(graph->isVisible());
        QVERIFY(!editor->isVisible());
        // Names from the side panel go into the curve typed in last.
        QQuickItem *curveField = nullptr;
        for (QQuickItem *item : itemsUnder(graphPane)) {
            if (QString::fromLatin1(item->metaObject()->className()).contains(u"TextField"_s)
                && item->property("text").toString() == u"f(x)"_s) {
                curveField = item;
            }
        }
        QVERIFY(curveField);
        // Once the tab is laid out.
        QTRY_VERIFY(curveField->isVisible() && curveField->width() > 0);
        QTest::qWait(50);
        QTest::mouseClick(window, Qt::LeftButton, {},
                          curveField->mapToScene({curveField->width() - 6, curveField->height() / 2}).toPoint());
        QTRY_VERIFY(curveField->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(window, "insert", Q_ARG(QString, u" + pi"_s)));
        QCOMPARE(curveField->property("text").toString(), u"f(x) + pi"_s);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        type(window, u"f(x)"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(graph->property("curves").toList().size(), 3);
        QCOMPARE(graph->property("curves").toList()[2].toMap().value(u"expression"_s).toString(), u"f(x)"_s);
        screenshot(window, u"graph"_s);

        // Curves of other shapes, and a table of values beside them.
        const QVariantList ownGraph = graph->property("curves").toList();
        QVERIFY(QMetaObject::invokeMethod(graphPane, "clear"));
        for (const QString &expression : {u"sin(x)"_s, u"(2cos(3t), 2sin(2t))"_s, u"r = 4 - 2sin(θ)"_s,
                                          u"x^2 / 9 + y^2 / 4 = 9"_s})
            QVERIFY(QMetaObject::invokeMethod(graphPane, "addCurve", Q_ARG(QString, expression), Q_ARG(QString, QString())));
        QObject *settings = engine.singletonInstance<QObject *>("Reckon", "AppSettings");
        QVERIFY(settings);
        QObject *graphSettings = settings->property("graph").value<QObject *>();
        graphSettings->setProperty("tableStep", u"pi/8"_s);
        graphSettings->setProperty("showTable", true);
        QTRY_COMPARE(graph->property("shapes").toStringList(),
                     (QStringList{u"function"_s, u"parametric"_s, u"polar"_s, u"implicit"_s}));
        QCOMPARE(graph->property("errors").toStringList(), QStringList(4));
        auto *valueTable = window->findChild<QQuickItem *>(u"valueTable"_s);
        QVERIFY(valueTable);
        QTRY_VERIFY(valueTable->isVisible() && valueTable->width() > 100);
        QTest::qWait(50);
        screenshot(window, u"curves"_s);
        graphSettings->setProperty("showTable", false);
        graphSettings->setProperty("tableStep", u"1"_s);
        QVERIFY(QMetaObject::invokeMethod(graphPane, "clear"));
        for (const QVariant &curve : ownGraph) {
            const QVariantMap map = curve.toMap();
            QVERIFY(QMetaObject::invokeMethod(graphPane, "addCurve", Q_ARG(QString, map.value(u"expression"_s).toString()),
                                              Q_ARG(QString, map.value(u"color"_s).toString())));
        }

        QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
        QTRY_COMPARE(pages->property("currentIndex").toInt(), 2);
        auto *scriptEditor = window->findChild<QQuickItem *>(u"scriptEditor"_s);
        QVERIFY(scriptEditor);
        QTRY_VERIFY(scriptEditor->hasActiveFocus());
        QCOMPARE(scriptEditor->property("text").toString().left(10), u"// Scripts"_s);
        QTest::qWait(100);
        // The script is drawn, not only held: its lines show up as pixels
        // that differ from the editor's background.
        const QImage grab = window->grabWindow();
        const QRectF editorRect = scriptEditor->mapRectToScene(QRectF(0, 0, 300, 200));
        const QRgb background = grab.pixel(editorRect.bottomRight().toPoint());
        int inked = 0;
        for (int y = int(editorRect.top()); y < int(editorRect.bottom()); ++y) {
            for (int x = int(editorRect.left()); x < int(editorRect.right()); ++x)
                inked += grab.pixel(x, y) != background;
        }
        QVERIFY2(inked > 3000, qPrintable(u"only %1 pixels of script text drawn"_s.arg(inked)));
        // The run's graph sits between the script and its output.
        QVERIFY(scriptGraph->isVisible());
        auto *output = window->findChild<QQuickItem *>(u"scriptOutput"_s);
        QVERIFY(output);
        QVERIFY(output->isVisible());
        QVERIFY(scriptGraph->mapToScene({}).y() > scriptEditor->mapToScene({}).y());
        QVERIFY(scriptGraph->mapToScene({}).y() < output->mapToScene({}).y());
        screenshot(window, u"script"_s);
        // Its button copies the curves to the Graph tab, which stays out of view.
        auto *copyButton = window->findChild<QQuickItem *>(u"copyToGraph"_s);
        QVERIFY(copyButton);
        QTest::mouseClick(window, Qt::LeftButton, {},
                          copyButton->mapToScene({copyButton->width() / 2, copyButton->height() / 2}).toPoint());
        QTRY_COMPARE(graph->property("curves").toList().size(), 5);
        QCOMPARE(pages->property("currentIndex").toInt(), 2);
        QCOMPARE(status->property("text").toString(), u"Copied 2 curves to the Graph tab"_s);
        // MATLAB's figure: the view fits the data, log axes count in
        // decades, limits and axis equal hold, and the labels show.
        QVERIFY(calc->script()->run(u"semilogy([1, 2, 3], [1, 100, 10000], 'r-o'); grid('off'); "
                                    "title('Growth'); xlabel('step'); ylabel('size')"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->property("yLog").toBool());
        QVERIFY(!scriptGraph->property("xLog").toBool());
        QCOMPARE(scriptGraph->property("yMin").toDouble(), 1.0);
        QCOMPARE(scriptGraph->property("yMax").toDouble(), 10000.0);
        QVERIFY(scriptGraph->property("xMin").toDouble() <= 1);
        QVERIFY(scriptGraph->property("xMax").toDouble() >= 3);
        QVERIFY(scriptGraph->property("yStep").toDouble() >= 1);
        QVERIFY(!scriptGraph->property("showGrid").toBool());
        auto *figureTitle = axesItem(u"figureTitle"_s);
        QVERIFY(figureTitle);
        QTRY_VERIFY(figureTitle->isVisible());
        QCOMPARE(figureTitle->property("text").toString(), u"Growth"_s);
        auto *xLabel = axesItem(u"figureXLabel"_s);
        QVERIFY(xLabel && xLabel->isVisible());
        QVERIFY(xLabel->mapToScene({}).y() > scriptGraph->mapToScene({}).y());
        auto *yLabel = axesItem(u"figureYLabel"_s);
        QVERIFY(yLabel && yLabel->isVisible());
        QQuickItem *yLabelBox = yLabel->parentItem();
        QTRY_VERIFY(yLabelBox->width() > 0
                    && yLabelBox->mapToScene({yLabelBox->width(), 0}).x() <= scriptGraph->mapToScene({}).x());
        // Without a legend() call, no legend; calc.plot's curves show theirs.
        auto *legend = axesItem(u"figureLegend"_s);
        QVERIFY(legend);
        QTRY_COMPARE(legend->height(), 0.0);
        QVERIFY(calc->script()->run(u"plot([0, 10], [0, 1]); axis([2, 4, 0, 0.5])"_s));
        QTRY_VERIFY(fetchGraph() && !scriptGraph->property("yLog").toBool());
        QTRY_COMPARE(scriptGraph->property("xMin").toDouble(), 2.0);
        QCOMPARE(scriptGraph->property("xMax").toDouble(), 4.0);
        QCOMPARE(scriptGraph->property("yMax").toDouble(), 0.5);
        QTRY_VERIFY(axesItem(u"figureTitle"_s) && !axesItem(u"figureTitle"_s)->isVisible());
        QVERIFY(calc->script()->run(u"plot([0, 4], [0, 1]); axis('equal')"_s));
        QTRY_VERIFY(fetchGraph());
        // A unit as long across as up.
        const auto unitRatio = [&scriptGraph] {
            const qreal across = (scriptGraph->property("xMax").toDouble() - scriptGraph->property("xMin").toDouble())
                                 / scriptGraph->width();
            const qreal up = (scriptGraph->property("yMax").toDouble() - scriptGraph->property("yMin").toDouble())
                             / scriptGraph->height();
            return across / up;
        };
        QTRY_VERIFY(std::fabs(unitRatio() - 1) < 1e-9);
        QVERIFY(calc->script()->run(u"plot([1, 2]); legend('rising')"_s));
        QTRY_VERIFY(axesItem(u"figureLegend"_s) && axesItem(u"figureLegend"_s)->height() > 0);

        // subplot: axes in a grid, each with its own graph, under one sgtitle.
        QVERIFY(calc->script()->run(u"subplot(2, 2, 1); bar([3, 1, 2]); subplot(2, 2, 2); "
                                    "scatter([1, 2, 3], [3, 1, 2], 80, [1, 2, 3], 'filled'); "
                                    "subplot(2, 2, 3); histogram([1, 2, 2, 3, 3, 3]); "
                                    "subplot(2, 2, 4); polarplot(linspace(0, 2 * Math.PI, 50), "
                                    "linspace(0, 1, 50)); sgtitle('Four')"_s));
        QList<QQuickItem *> graphs;
        QTRY_VERIFY([&] {
            graphs.clear();
            for (QQuickItem *item : itemsUnder(scriptPane)) {
                if (item->objectName() == u"scriptGraph"_s)
                    graphs.append(item);
            }
            return graphs.size() == 4;
        }());
        auto *superTitle = window->findChild<QQuickItem *>(u"figureSuperTitle"_s);
        QVERIFY(superTitle);
        QTRY_VERIFY(superTitle->isVisible());
        QCOMPARE(superTitle->property("text").toString(), u"Four"_s);
        // Left and right, top and bottom, none over another.
        std::sort(graphs.begin(), graphs.end(), [](QQuickItem *a, QQuickItem *b) {
            const QPointF pa = a->mapToScene({});
            const QPointF pb = b->mapToScene({});
            return pa.y() + 1 < pb.y() || (std::fabs(pa.y() - pb.y()) <= 1 && pa.x() < pb.x());
        });
        QTRY_VERIFY(graphs[0]->width() > 0 && graphs[0]->height() > 0);
        for (int i = 0; i < 4; ++i) {
            for (int j = i + 1; j < 4; ++j) {
                QVERIFY(!graphs[i]->mapRectToScene(graphs[i]->boundingRect())
                             .intersects(graphs[j]->mapRectToScene(graphs[j]->boundingRect())));
            }
        }
        QTRY_VERIFY(graphs[3]->property("polar").toBool());
        QVERIFY(!graphs[0]->property("polar").toBool());
        // The bars stand on 0 and reach above 3.
        QTRY_VERIFY(graphs[0]->property("yMin").toDouble() <= 0 && graphs[0]->property("yMax").toDouble() >= 3);
        screenshot(window, u"subplots"_s);

        // Contours and images: a colorbar beside the graph, spanning their
        // values; an image's first row on top.
        QVERIFY(calc->script()->run(u"contourf(peaks(30)); colorbar(); title('Peaks')"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->width() > 0);
        QTRY_VERIFY(axesItem(u"colorBar"_s) && axesItem(u"colorBar"_s)->isVisible());
        QQuickItem *colorBar = axesItem(u"colorBar"_s);
        QTRY_VERIFY(colorBar->width() > 20);
        QTRY_VERIFY(colorBar->mapToScene({}).x() >= scriptGraph->mapToScene({scriptGraph->width(), 0}).x());
        QCOMPARE(colorBar->property("minimum").toDouble(), calc->script()->figure()->current()->colorMin());
        QVERIFY(!scriptGraph->property("yReverse").toBool());
        screenshot(window, u"contours"_s);
        QVERIFY(calc->script()->run(u"imagesc([[1, 2, 3], [4, 5, 6]])"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->property("yReverse").toBool());
        QTRY_COMPARE(scriptGraph->property("yMin").toDouble(), 0.5);
        QCOMPARE(scriptGraph->property("yMax").toDouble(), 2.5);
        QVERIFY(!axesItem(u"colorBar"_s)->isVisible());
        // The first row, the smaller values, is drawn at the top.
        QTest::qWait(50);
        const QImage picture = window->grabWindow();
        const QPointF top = scriptGraph->mapToScene({scriptGraph->width() / 2, scriptGraph->height() / 4});
        const QPointF bottom = scriptGraph->mapToScene({scriptGraph->width() / 2, scriptGraph->height() * 3 / 4});
        const qreal scale = picture.width() / window->width();
        QVERIFY(QColor(picture.pixel((top * scale).toPoint())).lightnessF()
                < QColor(picture.pixel((bottom * scale).toPoint())).lightnessF());
        QVERIFY(calc->script()->run(u"heatmap(['mon', 'tue', 'wed'], ['am', 'pm'], [[1, 2, 3], [6, 5, 4]])"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->property("yReverse").toBool());
        QTRY_VERIFY(axesItem(u"colorBar"_s) && axesItem(u"colorBar"_s)->isVisible());
        screenshot(window, u"heatmap"_s);

        // 3D: a box seen from MATLAB's angles, which dragging turns and
        // a double click brings back; the labels go along the axes.
        QVERIFY(calc->script()->run(u"surf(peaks(25)); xlabel('x'); zlabel('height'); colorbar()"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->property("threeD").toBool());
        QCOMPARE(scriptGraph->property("azimuth").toDouble(), -37.5);
        QCOMPARE(scriptGraph->property("elevation").toDouble(), 30.0);
        QTRY_VERIFY(scriptGraph->property("zMin").toDouble() <= -6.5
                    && scriptGraph->property("zMax").toDouble() >= 8);
        QCOMPARE(scriptGraph->property("xMin").toDouble(), 0.0);
        QVERIFY(!axesItem(u"figureXLabel"_s)->isVisible());
        QTRY_VERIFY(axesItem(u"colorBar"_s)->isVisible());
        screenshot(window, u"surface"_s);
        const QPoint start = scriptGraph->mapToScene({scriptGraph->width() / 2, scriptGraph->height() / 2}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, start);
        QTest::mouseMove(window, start + QPoint(50, 20));
        QTest::mouseRelease(window, Qt::LeftButton, {}, start + QPoint(50, 20));
        QTRY_COMPARE(scriptGraph->property("azimuth").toDouble(), -57.5);
        QCOMPARE(scriptGraph->property("elevation").toDouble(), 38.0);
        QVERIFY(QMetaObject::invokeMethod(scriptGraph, "resetView"));
        QCOMPARE(scriptGraph->property("azimuth").toDouble(), -37.5);
        QVERIFY(calc->script()->run(u"const t = linspace(0, 6 * Math.PI, 200); "
                                    "plot3(t.map(Math.sin), t.map(Math.cos), t, 'r'); view(2)"_s));
        QTRY_VERIFY(fetchGraph() && scriptGraph->property("threeD").toBool());
        QCOMPARE(scriptGraph->property("elevation").toDouble(), 90.0);
        QVERIFY(calc->script()->run(u"plot([1, 2])"_s));
        QTRY_VERIFY(fetchGraph() && !scriptGraph->property("threeD").toBool());

        // A run that plots nothing has no graph.
        QVERIFY(calc->script()->run(u"print('just text')"_s));
        QTRY_COMPARE(scriptPane->property("graph").value<QQuickItem *>(), nullptr);
        QVERIFY(!window->findChild<QQuickItem *>(u"figureSuperTitle"_s)->isVisible());
        QVERIFY(output->isVisible());
        // Names from the side panel go where the script's cursor is.
        const QString script = scriptEditor->property("text").toString();
        scriptEditor->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(window, "insert", Q_ARG(QString, u"sqrt("_s)));
        QCOMPARE(scriptEditor->property("text").toString().size(), script.size() + 5);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(scriptEditor->property("text").toString(), script);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(pages->property("currentIndex").toInt(), 0);
        QTRY_VERIFY(editor->property("inputFocused").toBool());

        // A later assignment takes the name over; the earlier entry says so.
        type(window, u"x = 7"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->count(), 9);
        QCOMPARE(calc->history()->data(calc->history()->index(0), HistoryModel::ReplacedRole).toString(),
                 u"x is redefined in $9"_s);
        QVERIFY(QMetaObject::invokeMethod(calc, "removeEntry", Q_ARG(int, 8)));
        QTRY_COMPARE(calc->history()->count(), 8);
        // The editor keeps the focus while the row goes.
        QTest::qWait(50);
        QVERIFY(editor->property("inputFocused").toBool());

        // A double-click edits an entry in place; Enter updates it and
        // what depends on it, and the editor takes over again.
        auto *display = window->findChild<QQuickItem *>(u"display"_s);
        QVERIFY(display);
        QVERIFY(QMetaObject::invokeMethod(display, "positionViewAtBeginning"));
        QQuickItem *first = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(display, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, first),
                                              Q_ARG(int, 0))
                    && first);
        QQuickItem *expressionText = nullptr;
        QQuickItem *resultText = nullptr;
        for (QQuickItem *item : first->findChildren<QQuickItem *>()) {
            if (item->property("text").toString() == u"x = 2 + 3"_s && !expressionText)
                expressionText = item;
            if (item->property("text").toString() == u"5"_s && !resultText)
                resultText = item;
        }
        QVERIFY(expressionText);
        QVERIFY(resultText);
        type(window, u"10 + "_s);
        QTest::mouseClick(window, Qt::LeftButton, {}, resultText->mapToScene({resultText->width() - 4, 6}).toPoint());
        // A click on a result binds to it by name.
        QTRY_COMPARE(editor->property("text").toString(), u"10 + $1"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->count(), 9);
        QCOMPARE(calc->history()->resultAt(8), u"15"_s);
        // The new entry scrolled the view to the end, after a moment.
        QTest::qWait(50);
        QVERIFY(QMetaObject::invokeMethod(display, "positionViewAtBeginning"));
        QTRY_VERIFY(display->property("atYBeginning").toBool());
        const qreal rowHeight = first->height();
        QTest::mouseDClick(window, Qt::LeftButton, {}, expressionText->mapToScene({4, 6}).toPoint());
        auto *entryEditor = first->findChild<QQuickItem *>(u"entryEditor"_s);
        QVERIFY(entryEditor);
        QTRY_VERIFY(entryEditor->hasActiveFocus());
        QCOMPARE(entryEditor->property("text").toString(), u"x = 2 + 3"_s);
        // The editor takes the expression's place without moving the rows
        // below, also while the change gives no result yet.
        QCOMPARE(entryEditor->height(), expressionText->height());
        QCOMPARE(first->height(), rowHeight);
        type(window, u"x = "_s);
        QTest::qWait(20);
        QCOMPARE(first->height(), rowHeight);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        type(window, u"x = 4"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->resultAt(0), u"4"_s);
        QCOMPARE(calc->history()->resultAt(8), u"14"_s);
        QVERIFY(!entryEditor->isVisible());
        QTRY_VERIFY(editor->property("inputFocused").toBool());
        // Escape leaves the entry as it was. A double-click right after
        // the last one would count as part of it.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseDClick(window, Qt::LeftButton, {}, expressionText->mapToScene({4, 6}).toPoint());
        QTRY_VERIFY(entryEditor->hasActiveFocus());
        type(window, u"x = 100"_s);
        QTest::qWait(50);
        screenshot(window, u"edit"_s);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!entryEditor->isVisible());
        QCOMPARE(calc->history()->expressionAt(0), u"x = 4"_s);
        // Nor does an entry with an error, whose message is smaller.
        QQuickItem *second = nullptr;
        QVERIFY(QMetaObject::invokeMethod(display, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, second), Q_ARG(int, 1)));
        QVERIFY(second);
        const qreal errorRowHeight = second->height();
        QVERIFY(QMetaObject::invokeMethod(display, "edit", Q_ARG(int, 1)));
        auto *errorEditor = second->findChild<QQuickItem *>(u"entryEditor"_s);
        QTRY_VERIFY(errorEditor->hasActiveFocus());
        QCOMPARE(second->height(), errorRowHeight);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!errorEditor->isVisible());
        // An edit that fails says why in the status bar, though the last
        // entry is fine.
        QVERIFY(QMetaObject::invokeMethod(display, "edit", Q_ARG(int, 0)));
        QTRY_VERIFY(entryEditor->hasActiveFocus());
        type(window, u"x = 1 / 0"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(status->property("text").toString(), u"Division by zero"_s);
        QVERIFY(calc->history()->data(calc->history()->index(7), HistoryModel::ErrorRole).toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(display, "edit", Q_ARG(int, 0)));
        QTRY_VERIFY(entryEditor->hasActiveFocus());
        type(window, u"x = 4"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(status->property("text").toString(), QString());

        // Variables in the side panel are added and edited as
        // "name = expression" in one editor, which says what is wrong as
        // it is typed and applies nothing while it is.
        auto findItem = [window](const QString &objectName, const QString &rowName = {}) -> QQuickItem * {
            for (QQuickItem *item : itemsUnder(window->contentItem())) {
                if (item->objectName() != objectName || !item->isVisible())
                    continue;
                if (rowName.isEmpty())
                    return item;
                for (QQuickItem *parent = item; parent; parent = parent->parentItem()) {
                    if (parent->property("name").toString() == rowName && parent->property("editText").isValid())
                        return item;
                }
            }
            return nullptr;
        };
        auto click = [window](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        };
        auto problem = [&findItem]() {
            QQuickItem *label = findItem(u"variableProblem"_s);
            return label ? label->property("text").toString() : QString();
        };
        auto retype = [window](const QString &text) {
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            type(window, text);
        };
        QQuickItem *editButton = findItem(u"editVariable"_s, u"x"_s);
        QVERIFY(editButton);
        click(editButton);
        QTRY_VERIFY(findItem(u"variableEditor"_s));
        QQuickItem *variableEditor = findItem(u"variableEditor"_s);
        QTRY_VERIFY(variableEditor->hasActiveFocus());
        QCOMPARE(variableEditor->property("text").toString(), u"x = 4"_s);
        QCOMPARE(problem(), QString());
        retype(u"x = 1 +"_s);
        QTRY_COMPARE(problem(), u"Expression is incomplete"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QTest::qWait(20);
        QVERIFY(variableEditor->isVisible());
        QCOMPARE(calc->history()->expressionAt(0), u"x = 4"_s);
        retype(u"x = 2 * 3"_s);
        QTRY_COMPARE(problem(), QString());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->expressionAt(0), u"x = 2 * 3"_s);
        QCOMPARE(calc->history()->resultAt(0), u"6"_s);
        QTRY_VERIFY(!findItem(u"variableEditor"_s));
        QTRY_VERIFY(editor->property("inputFocused").toBool());

        // The values form one column, the built-in ones' included.
        auto valueOf = [&findItem](const QString &rowName, const QString &value) -> QQuickItem * {
            QQuickItem *button = findItem(u"editVariable"_s, rowName);
            if (!button)
                return nullptr;
            for (QQuickItem *item : button->parentItem()->childItems()) {
                if (item->property("text").toString() == value)
                    return item;
            }
            return nullptr;
        };
        QQuickItem *piValue = valueOf(u"pi"_s, u"3.14159265358979"_s);
        QQuickItem *xValue = valueOf(u"x"_s, u"6"_s);
        QVERIFY(piValue);
        QVERIFY(xValue);
        QCOMPARE(piValue->mapToScene({piValue->width(), 0}).x(), xValue->mapToScene({xValue->width(), 0}).x());

        // The plus adds one, as an entry binding it.
        const int rows = calc->history()->count();
        QQuickItem *addButton = findItem(u"addVariable"_s);
        QVERIFY(addButton);
        click(addButton);
        QTRY_VERIFY(findItem(u"variableEditor"_s));
        QTRY_VERIFY(findItem(u"variableEditor"_s)->hasActiveFocus());
        QCOMPARE(findItem(u"variableEditor"_s)->property("text").toString(), QString());
        type(window, u"rate"_s);
        QTRY_COMPARE(problem(), u"Expected a name, = and its value"_s);
        type(window, u" = 3"_s);
        QTRY_COMPARE(problem(), QString());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->count(), rows + 1);
        QCOMPARE(calc->history()->expressionAt(rows), u"rate = 3"_s);
        QTRY_VERIFY(!findItem(u"variableEditor"_s));
        // Its badge counts where it is used.
        QVERIFY(!findItem(u"referenceCount"_s, u"rate"_s));
        editor->setProperty("text", QString());
        QTRY_VERIFY(editor->property("inputFocused").toBool());
        type(window, u"rate * 2"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(QMetaObject::invokeMethod(graphPane, "addCurve", Q_ARG(QString, u"rate x"_s), Q_ARG(QString, QString())));
        QTRY_VERIFY(findItem(u"referenceCount"_s, u"rate"_s));
        QCOMPARE(findItem(u"referenceCount"_s, u"rate"_s)->property("text").toString(), u"2"_s);
        // Another name renames it wherever it is used; a taken one is refused.
        click(findItem(u"editVariable"_s, u"rate"_s));
        QTRY_VERIFY(findItem(u"variableEditor"_s));
        QTRY_VERIFY(findItem(u"variableEditor"_s)->hasActiveFocus());
        retype(u"x = 3"_s);
        QTRY_COMPARE(problem(), u"x is a variable already"_s);
        retype(u"speed = 3"_s);
        QTRY_COMPARE(problem(), QString());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calc->history()->expressionAt(rows), u"speed = 3"_s);
        QCOMPARE(calc->history()->expressionAt(rows + 1), u"speed * 2"_s);
        QCOMPARE(graph->property("curves").toList().last().toMap().value(u"expression"_s).toString(),
                 u"speed x"_s);
        QVERIFY(!calc->isVariable(u"rate"_s));
        // Removing it leaves its value wherever it was used.
        QTRY_VERIFY(findItem(u"removeName"_s, u"speed"_s));
        click(findItem(u"removeName"_s, u"speed"_s));
        QTRY_VERIFY(!calc->isVariable(u"speed"_s));
        QCOMPARE(calc->history()->expressionAt(rows), u"3"_s);
        QCOMPARE(calc->history()->expressionAt(rows + 1), u"3 * 2"_s);
        QCOMPARE(calc->history()->resultAt(rows + 1), u"6"_s);
        const QVariantList curves = graph->property("curves").toList();
        QCOMPARE(curves.last().toMap().value(u"expression"_s).toString(), u"(3) x"_s);
        // Removing the variable x leaves the curves' own x alone.
        calc->removeVariable(u"x"_s);
        QTRY_VERIFY(!calc->isVariable(u"x"_s));
        QCOMPARE(graph->property("curves").toList(), curves);

        // The Algebra tab draws the vectors and matrices among the
        // variables, with what it knows of each.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(pages->property("currentIndex").toInt(), 3);
        auto *algebra = window->findChild<QQuickItem *>(u"algebraView"_s);
        QVERIFY(algebra);
        QTRY_VERIFY(algebra->isVisible() && algebra->width() > 100);
        QVERIFY(calc->evaluate(u"v = [-1; 2]"_s));
        QVERIFY(calc->evaluate(u"A = [2 1; 1 2]"_s));
        QVERIFY(calc->evaluate(u"w = A * v"_s));
        const auto object = [algebra](const QString &name) {
            for (const QVariant &entry : algebra->property("objects").toList()) {
                if (entry.toMap().value(u"name"_s).toString() == name)
                    return entry.toMap();
            }
            return QVariantMap();
        };
        QTRY_VERIFY(!object(u"w"_s).isEmpty());
        QCOMPARE(object(u"A"_s).value(u"kind"_s).toString(), u"matrix"_s);
        QCOMPARE(object(u"A"_s).value(u"info"_s).toString(), u"det 3 · λ 1, 3"_s);
        QVERIFY(object(u"v"_s).value(u"plain"_s).toBool());
        QVERIFY(!object(u"w"_s).value(u"plain"_s).toBool());
        QVERIFY(!algebra->property("threeD").toBool());
        // Away from the side panel's buttons, which light up under it.
        QTest::mouseMove(window, QPoint(150, window->height() - 60));
        QTest::qWait(50);
        screenshot(window, u"algebra"_s);
        // Dragging v's tip changes v, and w follows.
        const auto at = [algebra](double x, double y) {
            QPointF pixel;
            QMetaObject::invokeMethod(algebra, "toPixel", Q_RETURN_ARG(QPointF, pixel), Q_ARG(double, x),
                                      Q_ARG(double, y), Q_ARG(double, 0));
            return algebra->mapToScene(pixel).toPoint();
        };
        const QPoint from = at(-1, 2);
        const QPoint to = at(1, 2);
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        for (int step = 1; step <= 8; ++step)
            QTest::mouseMove(window, from + (to - from) * step / 8);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        const auto valueText = [calc](const QString &name) {
            for (const auto &[variable, value] : calc->variableValues()) {
                if (variable == name)
                    return value.source();
            }
            return QString();
        };
        QTRY_COMPARE(valueText(u"v"_s), u"[1; 2]"_s);
        QCOMPARE(valueText(u"w"_s), u"[4; 5]"_s);
        // Three elements go into space.
        QVERIFY(calc->evaluate(u"u = [1, 2, 3]"_s));
        QTRY_VERIFY(algebra->property("threeD").toBool());
        auto *spaceButton = window->findChild<QQuickItem *>(u"spaceButton"_s);
        QVERIFY(spaceButton);
        click(spaceButton);
        QTRY_VERIFY(!algebra->property("threeD").toBool());
        QVERIFY(!object(u"u"_s).value(u"drawn"_s).toBool());

        // In add mode a click makes a vector, named after the free ones.
        auto *addVectorButton = window->findChild<QQuickItem *>(u"addVectorButton"_s);
        QVERIFY(addVectorButton);
        click(addVectorButton);
        QTRY_VERIFY(algebra->property("addMode").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, at(2, -1));
        QTRY_COMPARE(valueText(u"v1"_s), u"[2, -1]"_s);
        click(addVectorButton);
        QTRY_VERIFY(!algebra->property("addMode").toBool());

        // Constructions typed in the input line are drawn and listed.
        auto *algebraInput = window->findChild<QQuickItem *>(u"algebraInput"_s);
        QVERIFY(algebraInput);
        auto *algebraPane = algebraInput->parentItem();
        while (algebraPane && !algebraPane->property("error").isValid())
            algebraPane = algebraPane->parentItem();
        QVERIFY(algebraPane);
        const auto enter = [&](const QString &text) {
            QMetaObject::invokeMethod(algebraInput, "forceActiveFocus");
            QTRY_VERIFY(algebraInput->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            type(window, text);
            QTest::keyClick(window, Qt::Key_Return);
        };
        enter(u"line(v, w)"_s);
        QTRY_COMPARE(object(u"line(v, w)"_s).value(u"kind"_s).toString(), u"construction"_s);
        QCOMPARE(object(u"line(v, w)"_s).value(u"info"_s).toString(), u"through (1, 2), along (3, 3)"_s);
        QCOMPARE(algebraInput->property("text").toString(), QString());
        enter(u"point(v1)"_s);
        QTRY_COMPARE(object(u"point(v1)"_s).value(u"info"_s).toString(), u"(2, -1)"_s);
        enter(u"line(v, v)"_s);
        QTRY_COMPARE(algebraPane->property("error").toString(), u"The points of a line need to differ"_s);
        QVERIFY(object(u"line(v, v)"_s).isEmpty());
        // They follow the vectors they are made of.
        QVERIFY(calc->evaluate(u"v = [0; 1]"_s));
        QTRY_COMPARE(object(u"line(v, w)"_s).value(u"info"_s).toString(), u"through (0, 1), along (1, 1)"_s);

        // In space: planes, spans, a 3×3 matrix' eigenvector lines, and
        // tips that drag in the plane facing the viewer.
        click(spaceButton);
        QTRY_VERIFY(algebra->property("threeD").toBool());
        QVERIFY(calc->evaluate(u"B = [2 0 0; 0 3 1; 0 1 3]"_s));
        enter(u"plane(u, [0, 0, 1], [1, 0, 0])"_s);
        QTRY_COMPARE(object(u"plane(u, [0, 0, 1], [1, 0, 0])"_s).value(u"info"_s).toString(),
                     u"2x − 3y + 2z = 2"_s);
        enter(u"span([1, 1, 0], [0, 0, 1])"_s);
        QTRY_COMPARE(object(u"span([1, 1, 0], [0, 0, 1])"_s).value(u"info"_s).toString(), u"x − y = 0"_s);
        QTest::qWait(50);
        screenshot(window, u"algebra3d"_s);
        const auto at3 = [algebra](double x, double y, double z) {
            QPointF pixel;
            QMetaObject::invokeMethod(algebra, "toPixel", Q_RETURN_ARG(QPointF, pixel), Q_ARG(double, x),
                                      Q_ARG(double, y), Q_ARG(double, z));
            return algebra->mapToScene(pixel).toPoint();
        };
        const QPoint tipStart = at3(1, 2, 3);
        QTest::mousePress(window, Qt::LeftButton, {}, tipStart);
        for (int step = 1; step <= 8; ++step)
            QTest::mouseMove(window, tipStart + QPoint(0, -5 * step));
        QTest::mouseRelease(window, Qt::LeftButton, {}, tipStart + QPoint(0, -40));
        QTRY_VERIFY(valueText(u"u"_s) != u"[1, 2, 3]"_s);
        // Up the screen is mostly up along z, and the tip is still under the pointer.
        const QStringList moved = valueText(u"u"_s).mid(1).chopped(1).split(u", "_s);
        QCOMPARE(moved.size(), 3);
        QVERIFY(moved[2].toDouble() > 3);
        QVERIFY((at3(moved[0].toDouble(), moved[1].toDouble(), moved[2].toDouble()) - (tipStart + QPoint(0, -40)))
                    .manhattanLength() < 6);

        window->close();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
};

QTEST_MAIN(TestUi)
#include "tst_ui.moc"
