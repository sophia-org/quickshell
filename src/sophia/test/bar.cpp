#include "bar.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include <qcolor.h>
#include <qimage.h>
#include <qlist.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qset.h>
#include <qsize.h>
#include <qtenvironmentvariables.h>
#include <qtest.h>
#include <qtestcase.h>
#include <unistd.h>

#include "../../window/panelinterface.hpp"
#include "../panel_window.hpp"
#include "../session.h"

using qs::sophia::SophiaPanelWindow;

namespace {

constexpr auto SIZE = QSize(640, 24);

// Stands in for session.c: all of session.h is defined here, so the linker
// leaves the real one in its library. It grants the bar its space, shows each
// picture at once unless told to cancel, and delivers a click on request.
struct {
	qs_sophia_host host {};
	int starts = 0;
	bool granted = false;
	bool dirty = false;
	// Refuse to show pictures, as a locked Session does.
	bool cancel = false;
	int cancelled = 0;
	quint64 clicked = 0;
	quint64 generation = 0;
	// What is on screen.
	quint64 shown = 0;
	QImage picture;
	QList<qs_sophia_target> targets;
} session; // NOLINT

} // namespace

extern "C" {
void qs_sophia_private() {}
void qs_sophia_interrupt() {}
int qs_sophia_interrupted() { return 0; }
const sophia_la_client* qs_sophia_login() { return nullptr; }
short qs_sophia_events() { return 0; }
int qs_sophia_timeout() { return 5; }
void qs_sophia_dirty() { session.dirty = true; }
void qs_sophia_stop() {}

int qs_sophia_start(const qs_sophia_host* host) {
	// Something to watch that never has anything to say.
	static auto ends = std::array {-1, -1}; // NOLINT
	session.host = *host;
	session.starts++;
	return pipe(ends.data()) == 0 ? ends[0] : -1;
}

int qs_sophia_turn() {
	auto& s = session;
	if (!s.granted) {
		s.granted = true;
		s.host.granted(s.host.self, SIZE.width(), SIZE.height());
	}
	if (s.clicked != 0) s.host.click(s.host.self, s.shown, std::exchange(s.clicked, 0));
	if (!s.dirty) return 0;

	auto picture = QImage(SIZE, QImage::Format_ARGB32_Premultiplied);
	auto found = std::array<qs_sophia_target, 64>();
	s.host.paint(s.host.self, picture.bits(), SIZE.width(), SIZE.height());
	s.generation++;
	auto count = s.host.targets(s.host.self, s.generation, s.shown, found.data(), found.size());
	if (s.cancel) {
		s.cancelled++;
		return 0;
	}
	s.dirty = false;
	s.shown = s.generation;
	s.picture = picture;
	s.targets = QList(found.begin(), found.begin() + count);
	return 0;
}
}

namespace {

std::unique_ptr<SophiaPanelWindow> topBar(SophiaPanelWindow* old = nullptr) {
	auto panel = std::make_unique<SophiaPanelWindow>();
	auto anchors = Anchors();
	anchors.mLeft = true;
	anchors.mRight = true;
	anchors.mTop = true;
	panel->setAnchors(anchors);
	panel->setImplicitHeight(SIZE.height());
	panel->setVisible(true);
	panel->reload(old);
	return panel;
}

QQuickItem* addButton(SophiaPanelWindow& panel, int x, const char* color, int width = 20) {
	static auto engine = QQmlEngine(); // NOLINT
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQuick\nMouseArea {\n"
	    "property int clicks: 0; property alias color: fill.color\n"
	    "height: 10; onClicked: clicks++\n"
	    "Rectangle { id: fill; anchors.fill: parent }\n}",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.createWithInitialProperties(
	    {{"x", x}, {"width", width}, {"color", QColor(color)}}
	));
	if (item == nullptr) qFatal() << component.errors();
	// The panel owns it, as it owns what a shell puts in it.
	item->setParent(panel.contentItem());
	item->setParentItem(panel.contentItem());
	return item;
}

int clicks(QQuickItem* item) { return item->property("clicks").toInt(); }

QColor shownAt(int x) {
	return session.picture.isNull() ? QColor() : session.picture.pixelColor(x, 5);
}

// The id of the target whose left edge is at x, or 0.
quint64 idAt(int x) {
	auto it = std::ranges::find(session.targets, x, &qs_sophia_target::x);
	return it == session.targets.end() ? 0 : it->id;
}

bool isEmpty() {
	auto empty = QImage(SIZE, QImage::Format_ARGB32_Premultiplied);
	empty.fill(Qt::transparent);
	return session.targets.isEmpty() && session.picture == empty;
}

// Long enough for several turns of the connection.
void settle() { QTest::qWait(50); }

void click(quint64 id) {
	session.clicked = id;
	QTRY_COMPARE(session.clicked, 0);
}

} // namespace

void TestSophiaBar::initTestCase() {
	qputenv("SOPHIA_LAUNCH_AUTH_FD", "3");
	qunsetenv("SOPHIA_SERVICE_9P_SOCKET");
}

void TestSophiaBar::cleanup() {
	session.cancel = false;
	// Every panel is gone, and the one connection outlives them all.
	QTRY_VERIFY(isEmpty());
	QCOMPARE(session.starts, 1);
}

void TestSophiaBar::reloadKeepsTheBar() { // NOLINT
	auto old = topBar();
	addButton(*old, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));
	const auto oldId = idAt(10);
	QVERIFY(oldId != 0);

	// As a reload does it: the new panel takes over from the old one, which goes
	// away afterwards.
	auto panel = topBar(old.get());
	auto* button = addButton(*panel, 100, "#00ff00");
	old.release()->deleteLater();

	QTRY_COMPARE(shownAt(105), QColor(0, 255, 0));
	QCOMPARE(shownAt(15), shownAt(300));
	QCOMPARE(session.targets.size(), 1);
	QVERIFY(idAt(100) != 0 && idAt(100) != oldId);
	click(idAt(100));
	QCOMPARE(clicks(button), 1);

	// Later changes still arrive.
	button->setX(200);
	QTRY_COMPARE(shownAt(205), QColor(0, 255, 0));
	QVERIFY(idAt(200) != 0);
}

void TestSophiaBar::recreatedPanelTakesOver() { // NOLINT
	auto panel = topBar();
	addButton(*panel, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));

	panel.reset();
	QTRY_VERIFY(isEmpty());

	panel = topBar();
	auto* button = addButton(*panel, 100, "#00ff00");
	QTRY_COMPARE(shownAt(105), QColor(0, 255, 0));
	click(idAt(100));
	QCOMPARE(clicks(button), 1);
}

void TestSophiaBar::hiddenBarIsEmpty() { // NOLINT
	auto panel = topBar();
	auto* button = addButton(*panel, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));
	const auto id = idAt(10);

	panel->setVisible(false);
	QTRY_VERIFY(isEmpty());
	click(id);
	QCOMPARE(clicks(button), 0);

	// The picture has not changed, and still has to come back.
	panel->setVisible(true);
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));
	QCOMPARE(idAt(10), id);
	click(id);
	QCOMPARE(clicks(button), 1);
}

void TestSophiaBar::idsLastAsLongAsItems() { // NOLINT
	auto panel = topBar();
	auto* first = addButton(*panel, 10, "#ff0000");
	auto* wide = addButton(*panel, 100, "#0000ff", 60);
	QTRY_COMPARE(session.targets.size(), 2);
	const auto firstId = idAt(10);
	const auto wideId = idAt(100);
	QVERIFY(firstId != 0 && wideId != 0 && firstId != wideId);

	// Another on top splits the wide one, and takes no id from either.
	auto* top = addButton(*panel, 120, "#00ff00");
	QTRY_COMPARE(session.targets.size(), 4);
	QCOMPARE(idAt(10), firstId);
	QCOMPARE(idAt(100), wideId);
	auto seen = QSet<quint64>();
	for (const auto& target: session.targets) seen.insert(target.id);
	QCOMPARE(seen.size(), 4);

	first->setX(40);
	QTRY_VERIFY(idAt(40) != 0);
	QCOMPARE(idAt(40), firstId);

	// Each part of the wide one, and the one on top, reach their own item.
	click(idAt(100));
	click(idAt(140));
	click(idAt(120));
	QCOMPARE(clicks(wide), 2);
	QCOMPARE(clicks(top), 1);
	QCOMPARE(clicks(first), 0);

	// A new item in the same place gets an id that none has had.
	delete first;
	QTRY_COMPARE(session.targets.size(), 3);
	addButton(*panel, 40, "#ff0000");
	QTRY_COMPARE(session.targets.size(), 4);
	QVERIFY(idAt(40) != 0 && !seen.contains(idAt(40)));
}

void TestSophiaBar::cancelledFramesKeepShownTargets() { // NOLINT
	auto panel = topBar();
	auto* button = addButton(*panel, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));

	const auto before = session.cancelled;
	session.cancel = true;
	addButton(*panel, 100, "#00ff00");
	QTRY_VERIFY(session.cancelled >= before + 3);
	QCOMPARE(idAt(100), 0);
	click(idAt(10));
	QCOMPARE(clicks(button), 1);

	session.cancel = false;
	QTRY_VERIFY(idAt(100) != 0);
}

void TestSophiaBar::staleClickIsDropped() { // NOLINT
	auto panel = topBar();
	auto* button = addButton(*panel, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));
	const auto id = idAt(10);

	// Another item is there by now, but the screen does not show it yet.
	session.cancel = true;
	auto* cover = addButton(*panel, 10, "#00ff00");
	settle();
	QCOMPARE(shownAt(15), QColor(255, 0, 0));
	click(id);
	QCOMPARE(clicks(button), 0);
	QCOMPARE(clicks(cover), 0);
}

QTEST_MAIN(TestSophiaBar);
