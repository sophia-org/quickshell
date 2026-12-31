#include "offscreenrender.hpp"

#include <qcolor.h>
#include <qimage.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qquickrendercontrol.h>
#include <qquickwindow.h>
#include <qtest.h>
#include <qtestcase.h>

#include "../proxywindow.hpp"

namespace {

// A proxy window that is drawn only on request, into an image.
class OffscreenProxyWindow: public ProxyWindowBase {
public:
	ProxiedWindow* createQQuickWindow() override { return new ProxiedWindow(this, &this->control); }
	QImage render() { return this->backingWindow()->grabWindow(); }

	QQuickRenderControl control;
};

QQuickItem* addRect(QQmlEngine& engine, ProxyWindowBase& window, const char* color) {
	auto component = QQmlComponent(&engine);
	component.setData(
	    QByteArray("import QtQuick\nRectangle { x: 10; y: 5; width: 20; height: 10; color: \"")
	        + color + "\" }",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.create());
	if (item != nullptr) item->setParentItem(window.contentItem());
	return item;
}

} // namespace

void TestOffscreenRender::rendersPanel() { // NOLINT
	auto engine = QQmlEngine();
	auto window = OffscreenProxyWindow();
	window.setColor(QColor(0, 0, 255));
	window.setImplicitWidth(64);
	window.setImplicitHeight(24);
	window.setVisible(true);
	window.reload();
	QVERIFY(addRect(engine, window, "#ff0000") != nullptr);

	QVERIFY(window.isVisible());
	auto image = window.render();
	QCOMPARE(image.size(), QSize(64, 24));
	QCOMPARE(image.pixelColor(15, 8), QColor(255, 0, 0));
	QCOMPARE(image.pixelColor(2, 2), QColor(0, 0, 255));
	QCOMPARE(image.pixelColor(40, 20), QColor(0, 0, 255));
}

void TestOffscreenRender::repaintsAfterChange() { // NOLINT
	auto engine = QQmlEngine();
	auto window = OffscreenProxyWindow();
	window.setColor(QColor(0, 0, 0));
	window.setImplicitWidth(64);
	window.setImplicitHeight(24);
	window.setVisible(true);
	window.reload();
	auto* rect = addRect(engine, window, "#ff0000");
	QVERIFY(rect != nullptr);
	QCOMPARE(window.render().pixelColor(15, 8), QColor(255, 0, 0));

	rect->setProperty("color", QColor(0, 255, 0));
	rect->setX(30);
	auto image = window.render();
	QCOMPARE(image.pixelColor(35, 8), QColor(0, 255, 0));
	QCOMPARE(image.pixelColor(15, 8), QColor(0, 0, 0));
}

QTEST_MAIN(TestOffscreenRender);
