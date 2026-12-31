#include "targets.hpp"

#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qquickrendercontrol.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qtest.h>
#include <qtestcase.h>

#include "../targets.hpp"

namespace {

const char* const PANEL = R"(
import QtQuick
Item {
	width: 200; height: 30
	property int clicks: 0
	Rectangle { objectName: "plain"; x: 0; width: 20; height: 30 }
	MouseArea { objectName: "a"; x: 20; width: 40; height: 30; onClicked: parent.clicks += 1 }
	MouseArea { objectName: "hidden"; x: 60; width: 40; height: 30; visible: false }
	MouseArea { objectName: "disabled"; x: 100; width: 40; height: 30; enabled: false }
	MouseArea { objectName: "outside"; x: 400; width: 40; height: 30 }
	MouseArea { objectName: "edge"; x: 180; width: 40; height: 30 }
	Item {
		x: 140
		MouseArea { objectName: "nested"; x: 5; y: 2; width: 10; height: 10 }
	}
}
)";

struct Panel {
	Panel() {
		this->window.resize(200, 30);
		auto component = QQmlComponent(&this->engine);
		component.setData(PANEL, QUrl());
		this->root = qobject_cast<QQuickItem*>(component.create());
		if (this->root != nullptr) this->root->setParentItem(this->window.contentItem());
	}

	QQmlEngine engine;
	QQuickRenderControl control;
	QQuickWindow window {&control};
	QQuickItem* root = nullptr;
};

} // namespace

void TestSophiaTargets::collectsClickableItems() { // NOLINT
	auto panel = Panel();
	QVERIFY(panel.root != nullptr);

	auto targets = qs::sophia::collectTargets(&panel.window);
	QCOMPARE(targets.size(), 3);
	QCOMPARE(targets[0].item->objectName(), "a");
	QCOMPARE(targets[0].bounds, QRect(20, 0, 40, 30));
	QCOMPARE(targets[1].item->objectName(), "edge");
	QCOMPARE(targets[1].bounds, QRect(180, 0, 20, 30));
	QCOMPARE(targets[2].item->objectName(), "nested");
	QCOMPARE(targets[2].bounds, QRect(145, 2, 10, 10));
}

void TestSophiaTargets::respectsClipping() { // NOLINT
	auto panel = Panel();
	QVERIFY(panel.root != nullptr);
	// Everything beyond x = 50 is cut off by the root.
	panel.root->setWidth(50);
	panel.root->setClip(true);

	auto targets = qs::sophia::collectTargets(&panel.window);
	QCOMPARE(targets.size(), 1);
	QCOMPARE(targets[0].bounds, QRect(20, 0, 30, 30));
}

void TestSophiaTargets::activationClicks() { // NOLINT
	auto panel = Panel();
	QVERIFY(panel.root != nullptr);

	auto targets = qs::sophia::collectTargets(&panel.window);
	QCOMPARE(targets.size(), 3);
	qs::sophia::activate(&panel.window, targets[0].item);
	QCOMPARE(panel.root->property("clicks").toInt(), 1);
	qs::sophia::activate(&panel.window, targets[2].item);
	QCOMPARE(panel.root->property("clicks").toInt(), 1);
}

QTEST_MAIN(TestSophiaTargets);
