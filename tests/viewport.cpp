#include "viewport.hpp"
#include <QSignalSpy>
#include <QTest>

class ViewTest : public QObject {
    Q_OBJECT
  private slots:
    void picking() {
        Part part;
        part.size = {2, 2, 2};
        part.frame.translate(0, 0, -5);
        Ray forward{{0, 0, 0}, {0, 0, -1}};
        QCOMPARE(forward.hit(part), 4.f);
        part.shape = Primitive::Sphere;
        auto corner = Ray{{.95f, .95f, 0}, {0, 0, -1}};
        QVERIFY(!std::isfinite(corner.hit(part)));
        QVERIFY(std::abs(forward.hit(part) - 4) < .001f);
        Camera cam;
        auto center = cam.project(cam.pivot);
        QVERIFY(QLineF(center, QPointF(500, 350)).length() < 0.001);
        QVERIFY((cam.ray(center).direction - cam.forward()).length() < .001f);
    }
    void renderAndTransform() {
        Engine engine;
        QVERIFY(engine.ready());
        auto reply =
            engine.call({{"op", "create"},
                         {"class", "Part"},
                         {"properties", Object{{"Position", Array{0, 3, 0}}, {"Color", "#d65337"}}}});
        QVERIFY2(!reply.contains("error"), qPrintable(reply["error"].toString()));
        auto id = reply["id"].toString();
        Viewport w;
        w.resize(980, 670);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.setDocument(engine.call({{"op", "snapshot"}})["nodes"].toArray(), {id}, true);
        w.setTool(Viewport::Move);
        QVERIFY2(w.graphicsReady(), qPrintable(w.graphicsError()));
        auto image = w.grabFramebuffer();
        QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(10, 10) != image.pixelColor(10, image.height() - 10));
        auto pos = w.camera.project({0, 3, 0}).toPoint();
        auto axis =
            w.camera.project(Vec(0, 3, 0) + Vec(0, 1, 0) * w.camera.unitsPerPixel({0, 3, 0}) * 60).toPoint();
        QSignalSpy edits(&w, &Viewport::editRequested);
        QTest::mousePress(&w, Qt::LeftButton, {}, axis);
        QTest::mouseMove(&w, axis - QPoint(0, 70));
        QTest::mouseRelease(&w, Qt::LeftButton, {}, axis - QPoint(0, 70));
        QCOMPARE(edits.size(), 1);
        auto changes = edits.takeFirst()[0].toJsonArray();
        QCOMPARE(changes.size(), 1);
        auto values = changes.first().toObject()["properties"].toObject()["CFrame"].toArray();
        QVERIFY(values[1].toDouble() > 3.);
        QVERIFY(!engine.call({{"op", "batch"}, {"operations", changes}}).contains("error"));
        auto undo = engine.call({{"op", "undo"}});
        QVERIFY(!undo.contains("error"));
        w.setDocument(engine.call({{"op", "snapshot"}})["nodes"].toArray(), {});
        QSignalSpy picks(&w, &Viewport::selectionRequested);
        QTest::mouseClick(&w, Qt::LeftButton, {}, pos);
        QCOMPARE(picks.size(), 1);
        QCOMPARE(picks[0][0].toStringList(), QStringList{id});
    }
};

int main(int argc, char **argv) {
    configureSurface();
    QApplication app(argc, argv);
    app.setApplicationName("rsl-viewport-test");
    configureDesktop(app);
    ViewTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "viewport.moc"
