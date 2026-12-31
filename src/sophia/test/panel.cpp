#include "panel.hpp"

#include <qcolor.h>
#include <qimage.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qsignalspy.h>
#include <qsize.h>
#include <qtest.h>
#include <qtestcase.h>

#include "../../window/panelinterface.hpp"
#include "../panel_window.hpp"

using qs::sophia::SophiaPanelWindow;

namespace {

QQuickItem* addRect(QQmlEngine& engine, SophiaPanelWindow& panel) {
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQuick\nRectangle { x: 10; width: 20; height: 10; color: \"#ff0000\" }",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.create());
	if (item != nullptr) item->setParentItem(panel.contentItem());
	return item;
}

void topBar(SophiaPanelWindow& panel) {
	auto anchors = Anchors();
	anchors.mLeft = true;
	anchors.mRight = true;
	anchors.mTop = true;
	panel.setAnchors(anchors);
	panel.setOutputSize(QSize(640, 480));
	panel.setImplicitHeight(24);
	panel.setColor(QColor(0, 0, 255));
}

QImage lastFrame(QSignalSpy& spy) { return spy.last().first().value<QImage>(); }

} // namespace

void TestSophiaPanel::spansTheOutput() { // NOLINT
	auto panel = SophiaPanelWindow();
	topBar(panel);
	auto spy = QSignalSpy(&panel, &SophiaPanelWindow::frame);
	panel.setVisible(true);
	panel.reload();

	QCOMPARE(panel.edge(), Qt::TopEdge);
	QTRY_VERIFY(!spy.isEmpty());
	QCOMPARE(lastFrame(spy).size(), QSize(640, 24));

	auto anchors = panel.anchors();
	anchors.mTop = false;
	anchors.mBottom = true;
	panel.setAnchors(anchors);
	QCOMPARE(panel.edge(), Qt::BottomEdge);
}

void TestSophiaPanel::framesFollowChanges() { // NOLINT
	auto engine = QQmlEngine();
	auto panel = SophiaPanelWindow();
	topBar(panel);
	auto spy = QSignalSpy(&panel, &SophiaPanelWindow::frame);
	panel.setVisible(true);
	panel.reload();
	auto* rect = addRect(engine, panel);
	QVERIFY(rect != nullptr);

	QTRY_VERIFY(!spy.isEmpty() && lastFrame(spy).pixelColor(15, 5) == QColor(255, 0, 0));
	QCOMPARE(lastFrame(spy).pixelColor(100, 5), QColor(0, 0, 255));

	// Nothing changes, so nothing is drawn.
	spy.clear();
	QTest::qWait(50);
	QCOMPARE(spy.count(), 0);

	rect->setX(100);
	QTRY_VERIFY(!spy.isEmpty() && lastFrame(spy).pixelColor(105, 5) == QColor(255, 0, 0));
	QCOMPARE(lastFrame(spy).pixelColor(15, 5), QColor(0, 0, 255));
}

void TestSophiaPanel::hiddenPanelIsSilent() { // NOLINT
	auto engine = QQmlEngine();
	auto panel = SophiaPanelWindow();
	topBar(panel);
	panel.setVisible(true);
	panel.reload();
	auto* rect = addRect(engine, panel);
	QVERIFY(rect != nullptr);
	auto spy = QSignalSpy(&panel, &SophiaPanelWindow::frame);
	QTRY_VERIFY(!spy.isEmpty());

	panel.setVisible(false);
	spy.clear();
	rect->setX(50);
	QTest::qWait(50);
	QCOMPARE(spy.count(), 0);

	// Shown again, it sends the picture it has now.
	panel.setVisible(true);
	QTRY_VERIFY(!spy.isEmpty() && lastFrame(spy).pixelColor(55, 5) == QColor(255, 0, 0));
}

QTEST_MAIN(TestSophiaPanel);
