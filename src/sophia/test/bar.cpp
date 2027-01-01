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
#include <qregularexpression.h>
#include <qset.h>
#include <qsignalspy.h>
#include <qsize.h>
#include <qtenvironmentvariables.h>
#include <qtest.h>
#include <qtestcase.h>
#include <unistd.h>

#include "../../window/panelinterface.hpp"
#include "../../window/proxywindow.hpp"
#include "../panel_window.hpp"
#include "../popup_window.hpp"
#include "../session.h"

// NOLINTNEXTLINE: the name that Qt generates
extern void qml_register_types_Quickshell_Services_Sophia();

using qs::sophia::SophiaPanelWindow;
using qs::sophia::SophiaPopupWindow;

namespace {

constexpr auto SIZE = QSize(640, 24);

// Stands in for session.c: all that it has of session.h is defined here, so the
// linker leaves the real one in its library. It grants the bar its space, shows each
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

	// The popout asked for, the one with space, and what was painted of it.
	struct qs_sophia_popout wanted {};
	quint64 open = 0;
	bool popoutDirty = false;
	QImage popout;
	QList<quint64> opened;

	// What Sophia lets a target follow.
	quint32 pointer = 0;
} session; // NOLINT

} // namespace

extern "C" {
short qs_sophia_events() { return 0; }
int qs_sophia_timeout() { return 5; }
uint32_t qs_sophia_pointer() { return session.pointer; }
void qs_sophia_dirty(uint32_t surface) {
	(surface == QS_SOPHIA_POPOUT ? session.popoutDirty : session.dirty) = true;
}
void qs_sophia_popout(const struct qs_sophia_popout* popout) {
	if (popout == nullptr) session.wanted = {};
	else session.wanted = *popout;
}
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
		s.host.granted(s.host.self, QS_SOPHIA_BAR, SIZE.width(), SIZE.height());
	}
	if (s.clicked != 0) s.host.click(s.host.self, s.shown, std::exchange(s.clicked, 0));
	if (s.open != s.wanted.id) {
		s.open = s.wanted.id;
		s.popout = QImage();
		s.popoutDirty = false;
		s.dirty = true;
		if (s.open != 0) {
			s.opened.append(s.open);
			s.host.granted(s.host.self, QS_SOPHIA_POPOUT, s.wanted.width, s.wanted.height);
		}
	}
	if (s.popoutDirty && s.open != 0 && !s.cancel) {
		const auto size = QSize(static_cast<int>(s.wanted.width), static_cast<int>(s.wanted.height));
		s.popout = QImage(size, QImage::Format_ARGB32_Premultiplied);
		s.host.paint(s.host.self, QS_SOPHIA_POPOUT, s.popout.bits(), s.wanted.width, s.wanted.height);
		s.popoutDirty = false;
		s.dirty = true;
	}
	if (!s.dirty) return 0;

	auto picture = QImage(SIZE, QImage::Format_ARGB32_Premultiplied);
	auto found = std::array<qs_sophia_target, 64>();
	s.host.paint(s.host.self, QS_SOPHIA_BAR, picture.bits(), SIZE.width(), SIZE.height());
	s.generation++;
	auto count = s.host.targets(
	    s.host.self,
	    QS_SOPHIA_BAR,
	    s.generation,
	    s.shown,
	    static_cast<int>(!s.popout.isNull()),
	    found.data(),
	    found.size()
	);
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

QQuickItem* addButton(ProxyWindowBase& panel, int x, const char* color, int width = 20) {
	// Not destroyed at exit, when Qt's own globals are gone already.
	static auto* engine = new QQmlEngine(); // NOLINT
	auto component = QQmlComponent(engine);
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
	qputenv("SOPHIA_SHELL_BAR_THICKNESS", "24");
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

namespace {

// A popup on the bar, below x, with one button in its corner.
std::unique_ptr<SophiaPopupWindow>
popupAt(ProxyWindowBase& parent, int x, const char* color, QSize size = QSize(200, 100)) {
	auto popup = std::make_unique<SophiaPopupWindow>();
	popup->setImplicitWidth(size.width());
	popup->setImplicitHeight(size.height());
	popup->anchor()->setWindow(&parent);
	popup->anchor()->setRect(Box(x, SIZE.height() + 6, 1, 1));
	popup->reload();
	addButton(*popup, 10, color);
	return popup;
}

QColor popoutAt(int x) {
	return session.popout.isNull() ? QColor() : session.popout.pixelColor(x, 5);
}

quint64 popoutTarget() {
	auto it = std::ranges::find(session.targets, QS_SOPHIA_POPOUT, &qs_sophia_target::surface);
	return it == session.targets.end() ? 0 : it->id;
}

} // namespace

void TestSophiaBar::popupIsThePopout() { // NOLINT
	auto panel = topBar();
	auto* onBar = addButton(*panel, 10, "#ff0000");
	auto popup = popupAt(*panel, 300, "#00ff00");
	auto* button = popup->contentItem()->childItems().first();
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));
	settle();
	QCOMPARE(session.open, 0);

	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(0, 255, 0));
	QCOMPARE(session.wanted.x, 300);
	QCOMPARE(session.wanted.gap, 6);
	QCOMPARE(session.popout.size(), QSize(200, 100));
	QTRY_COMPARE(session.targets.size(), 2);

	// Each click reaches its own window, though both buttons are at x 10.
	click(popoutTarget());
	QCOMPARE(clicks(button), 1);
	QCOMPARE(clicks(onBar), 0);
	click(idAt(10) == popoutTarget() ? session.targets.last().id : idAt(10));
	QCOMPARE(clicks(button), 1);
	QCOMPARE(clicks(onBar), 1);

	button->setX(50);
	QTRY_COMPARE(popoutAt(55), QColor(0, 255, 0));

	popup->setVisible(false);
	QTRY_COMPARE(session.open, 0);
	QTRY_COMPARE(session.targets.size(), 1);

	// Opened again, it is a new popout with the same picture.
	const auto before = session.opened.size();
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(55), QColor(0, 255, 0));
	QCOMPARE(session.opened.size(), before + 1);
}

void TestSophiaBar::newestPopupWins() { // NOLINT
	auto panel = topBar();
	auto first = popupAt(*panel, 100, "#ff0000");
	auto second = popupAt(*panel, 300, "#0000ff");
	auto closed = QSignalSpy(first.get(), &ProxyWindowBase::closed);
	first->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));

	second->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(0, 0, 255));
	QVERIFY(!first->isVisible());
	QCOMPARE(closed.size(), 1);

	// The first does not come back.
	second->setVisible(false);
	QTRY_COMPARE(session.open, 0);
	settle();
	QCOMPARE(session.open, 0);
}

void TestSophiaBar::closedPopupHides() { // NOLINT
	auto panel = topBar();
	auto popup = popupAt(*panel, 100, "#ff0000");
	auto closed = QSignalSpy(popup.get(), &ProxyWindowBase::closed);
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));

	// An id that is no longer the popout's changes nothing.
	session.host.closed(session.host.self, session.open + 100);
	QVERIFY(popup->isVisible());

	const auto id = session.open;
	session.wanted = {};
	session.host.closed(session.host.self, id);
	QVERIFY(!popup->isVisible());
	QCOMPARE(closed.size(), 1);

	// Shown again before anything else runs, it opens again.
	popup->setVisible(true);
	QTRY_VERIFY(session.open > id && popoutAt(15) == QColor(255, 0, 0));
	QCOMPARE(closed.size(), 1);
}

void TestSophiaBar::resizedPopupOpensAgain() { // NOLINT
	auto panel = topBar();
	auto popup = popupAt(*panel, 100, "#ff0000");
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));
	const auto id = session.open;

	popup->setImplicitWidth(250);
	popup->setImplicitHeight(150);
	QTRY_VERIFY(session.open > id && popoutAt(15) == QColor(255, 0, 0));
	QCOMPARE(session.popout.size(), QSize(250, 150));
	// Both changes together open it once.
	QCOMPARE(session.opened.last(), id + 1);
	QVERIFY(popup->isVisible());
}

void TestSophiaBar::movedPopupOpensAgain() { // NOLINT
	auto panel = topBar();
	auto popup = popupAt(*panel, 100, "#ff0000");
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));
	const auto id = session.open;

	// As for another item of the bar, with the size unchanged.
	popup->anchor()->setRect(Box(300, SIZE.height() + 6, 1, 1));
	QTRY_VERIFY(session.open == id + 1 && popoutAt(15) == QColor(255, 0, 0));
	QCOMPARE(session.wanted.x, 300);
	QVERIFY(popup->isVisible());

	// The same place in other words.
	popup->anchor()->setRect(Box(300, SIZE.height() + 6, 9, 9));
	settle();
	QCOMPARE(session.open, id + 1);
}

void TestSophiaBar::popupFollowsItsAnchorItem() { // NOLINT
	auto panel = topBar();
	auto* first = addButton(*panel, 100, "#00ff00");
	auto* second = addButton(*panel, 300, "#0000ff");
	auto popup = popupAt(*panel, 0, "#ff0000");
	popup->anchor()->setRect(Box(0, 0, 1, 1));
	popup->anchor()->setItem(first);
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));
	QCOMPARE(session.wanted.x, 100);
	const auto id = session.open;

	popup->anchor()->setItem(second);
	QTRY_VERIFY(session.open == id + 1 && popoutAt(15) == QColor(255, 0, 0));
	QCOMPARE(session.wanted.x, 300);

	// Margins that leave the anchor's own rectangle as it last was in the window.
	popup->anchor()->setMargins(Margins {.left = 300, .right = -300});
	QTRY_VERIFY(session.open == id + 2 && popoutAt(15) == QColor(255, 0, 0));
	QCOMPARE(session.wanted.x, 600);
	QVERIFY(popup->isVisible());
}

void TestSophiaBar::emptyPopupWaitsForItsSize() { // NOLINT
	auto panel = topBar();
	auto popup = popupAt(*panel, 100, "#ff0000", QSize(200, 0));
	auto closed = QSignalSpy(popup.get(), &ProxyWindowBase::closed);
	popup->setVisible(true);
	settle();
	QCOMPARE(session.open, 0);
	QCOMPARE(session.wanted.id, 0);
	QVERIFY(popup->isVisible());

	popup->setImplicitHeight(100);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));
	QCOMPARE(session.popout.size(), QSize(200, 100));
	QCOMPARE(closed.size(), 0);
}

void TestSophiaBar::goneOrMisplacedPopup() { // NOLINT
	auto panel = topBar();
	auto popup = popupAt(*panel, 100, "#ff0000");
	popup->setVisible(true);
	QTRY_COMPARE(popoutAt(15), QColor(255, 0, 0));

	// A popup on the popup is refused, and leaves it alone.
	auto nested = popupAt(*popup, 10, "#00ff00");
	const auto id = session.open;
	QTest::ignoreMessage(QtWarningMsg, QRegularExpression("on the bar only"));
	nested->setVisible(true);
	QTRY_VERIFY(!nested->isVisible());
	settle();
	QCOMPARE(session.open, id);

	nested.reset();
	popup.reset();
	QTRY_COMPARE(session.open, 0);
}

void TestSophiaBar::workspacesHaveTheirOwnTargets() { // NOLINT
	qml_register_types_Quickshell_Services_Sophia();
	auto panel = topBar();
	auto engine = QQmlEngine();
	auto component = QQmlComponent(&engine);
	// As in Omarchy's bar, a press handler lies over the whole widget.
	component.setData(
	    "import QtQuick\nimport Quickshell.Services.Sophia\nItem {\n"
	    "property int clicks: 0; width: 200; height: 20\n"
	    "property string text: SophiaWorkspaces.workspaces.map(w =>"
	    " w.name + (w.active ? '*' : '') + (w.occupied ? '+' : '') + (w.urgent ? '!' : '')).join(' ')\n"
	    "Row { Repeater { model: SophiaWorkspaces.workspaces\n"
	    "SophiaWorkspaceArea { required property var modelData; workspace: modelData\n"
	    "width: 20; height: 20; Rectangle { anchors.fill: parent; color: 'red' } } } }\n"
	    "MouseArea { anchors.fill: parent; onClicked: parent.clicks++ }\n}",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.create());
	QVERIFY2(item != nullptr, qPrintable(component.errorString()));
	item->setParent(panel->contentItem());
	item->setParentItem(panel->contentItem());
	QTRY_COMPARE(session.targets.size(), 1);
	const auto overlay = idAt(0);

	// The first has the overlay's id. The third cannot be chosen.
	auto list = std::array<qs_sophia_workspace, 3> {{
	    {.id = overlay, .action = 7, .state = QS_SOPHIA_ACTIVE, .name = "1x", .name_bytes = 1},
	    {.id = ~0ULL, .action = 8, .state = QS_SOPHIA_OCCUPIED, .name = "web", .name_bytes = 3},
	    {.id = 5, .action = 0, .state = QS_SOPHIA_URGENT, .name = "3", .name_bytes = 1},
	}};
	auto& host = session.host;
	host.workspaces(host.self, list.data(), list.size());
	QCOMPARE(item->property("text").toString(), "1* web+ 3!");
	auto target = [](int x) {
		auto it = std::ranges::find(session.targets, x, &qs_sophia_target::x);
		if (it == session.targets.end()) return std::pair<quint64, quint64>();
		return std::pair<quint64, quint64>(it->id, it->action);
	};
	QTRY_COMPARE(target(0), std::pair(overlay, quint64(7)));
	QCOMPARE(target(20), std::pair(~quint64(0), quint64(8)));
	QCOMPARE(target(40), std::pair(overlay, quint64(0)));
	QCOMPARE(session.targets.size(), 3);

	// The rest of the overlay still works.
	click(overlay);
	QCOMPARE(item->property("clicks").toInt(), 1);

	// New ids arrive though the picture stays the same.
	list[0].id = 99;
	host.workspaces(host.self, list.data(), list.size());
	QTRY_COMPARE(target(0), std::pair(quint64(99), quint64(7)));

	host.workspaces(host.self, nullptr, 0);
	QCOMPARE(item->property("text").toString(), "");
	QTRY_COMPARE(session.targets.size(), 1);
	delete item;
}

void TestSophiaBar::pointerAreaFollowsDragsAndSteps() { // NOLINT
	qml_register_types_Quickshell_Services_Sophia();
	auto panel = topBar();
	auto engine = QQmlEngine();
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQuick\nimport Quickshell.Services.Sophia\nItem {\n"
	    "property int clicks: 0; property string log; width: 200; height: 20\n"
	    "MouseArea { width: 300; height: 20; onClicked: parent.clicks++ }\n"
	    "Rectangle { width: 150; height: 20; clip: true; color: area.available ? 'red' : 'blue'\n"
	    "SophiaPointerArea { id: area; x: 50; width: 200; height: 20; dragX: true; stepsVertical: true\n"
	    "onPressedChanged: parent.parent.log += pressed ? 'P ' : 'p '\n"
	    "onMoved: (x, y) => parent.parent.log += x + ',' + y + ' '\n"
	    "onReleased: cancelled => parent.parent.log += cancelled ? 'cancel ' : 'end '\n"
	    "onStepped: (v, h) => parent.parent.log += 'step' + v + ' ' } } }",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.create());
	QVERIFY2(item != nullptr, qPrintable(component.errorString()));
	item->setParent(panel->contentItem());
	item->setParentItem(panel->contentItem());

	// Without the right to it the area is nothing, and the clicks go beneath.
	QTRY_COMPARE(shownAt(10), QColor("blue"));
	QCOMPARE(session.targets.size(), 1);
	click(idAt(0));
	QCOMPARE(item->property("clicks").toInt(), 1);

	session.pointer = QS_SOPHIA_STEPS_VERTICAL;
	settle();
	QCOMPARE(shownAt(10), QColor("blue"));
	session.pointer |= QS_SOPHIA_DRAG_X;
	QTRY_COMPARE(shownAt(10), QColor("red"));
	const auto id = idAt(50);
	auto it = std::ranges::find(session.targets, id, &qs_sophia_target::id);
	QVERIFY(id != 0 && it != session.targets.end());
	QCOMPARE(it->width, 100U);
	QCOMPARE(it->pointer, quint32(QS_SOPHIA_DRAG_X | QS_SOPHIA_STEPS_VERTICAL));

	// Half of the area is cut off, so the end of the target is its middle.
	auto& host = session.host;
	host.press(host.self, session.shown, id);
	host.drag(host.self, 0.5, 0.7);
	host.drag(host.self, 1, 0);
	host.release(host.self, 0);
	host.drag(host.self, 0, 0);
	QCOMPARE(item->property("log").toString(), "P 0.25,0 0.5,0 p end ");
	item->setProperty("log", "");
	host.press(host.self, session.shown, id);
	host.release(host.self, 1);
	host.steps(host.self, session.shown, id, -2, 0);
	QCOMPARE(item->property("log").toString(), "P p cancel step-2 ");

	// Not one that is gone, nor an item that asked for no such thing.
	item->setProperty("log", "");
	host.steps(host.self, session.shown + 9, id, 1, 0);
	host.press(host.self, session.shown, idAt(0));
	host.drag(host.self, 0.5, 0.5);
	host.release(host.self, 0);
	QCOMPARE(item->property("log").toString(), "");
	QCOMPARE(item->property("clicks").toInt(), 1);

	host.press(host.self, session.shown, id);
	delete item;
	host.drag(host.self, 0.5, 0.5);
	host.release(host.self, 0);
	session.pointer = 0;
	settle();
}

void TestSophiaBar::otherPanelsAreNotDrawn() { // NOLINT
	auto bar = topBar();
	addButton(*bar, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));

	// A panel over the whole output, as Omarchy's shell makes for its menus.
	auto panel = SophiaPanelWindow();
	auto anchors = Anchors();
	anchors.mLeft = anchors.mRight = anchors.mTop = anchors.mBottom = true;
	panel.setAnchors(anchors);
	panel.setExclusionMode(ExclusionMode::Ignore);
	const auto frames = QSignalSpy(&panel, &SophiaPanelWindow::frame);
	panel.reload(nullptr);

	const auto warning = QRegularExpression("shows only one panel");
	QTest::ignoreMessage(QtWarningMsg, warning);
	panel.setVisible(true);
	settle();

	// It says so once, however often it is shown.
	QTest::failOnWarning(warning);
	auto* button = addButton(panel, 10, "#00ff00");
	panel.setVisible(false);
	settle();
	panel.setVisible(true);
	button->setX(50);
	settle();
	QCOMPARE(frames.count(), 0);
	QCOMPARE(shownAt(15), QColor(255, 0, 0));

	// The one that becomes the bar is drawn, and the one before it no more.
	const auto before = QSignalSpy(bar.get(), &SophiaPanelWindow::frame);
	bar->setVisible(false);
	anchors.mBottom = false;
	panel.setAnchors(anchors);
	panel.setExclusionMode(ExclusionMode::Auto);
	QTRY_COMPARE(shownAt(55), QColor(0, 255, 0));
	QVERIFY(frames.count() > 0);
	// Now it is the second strip, and says so.
	QTest::ignoreMessage(QtWarningMsg, warning);
	bar->setVisible(true);
	addButton(*bar, 300, "#0000ff");
	settle();
	QCOMPARE(before.count(), 0);
	QCOMPARE(shownAt(55), QColor(0, 255, 0));
}

void TestSophiaBar::reloadedBarDoesNotWarn() { // NOLINT
	QTest::failOnWarning(QRegularExpression("shows only one panel"));
	auto engines = std::array<QQmlEngine, 2>();
	auto old = topBar();
	QQmlEngine::setContextForObject(old.get(), engines[0].rootContext());
	addButton(*old, 10, "#ff0000");
	QTRY_COMPARE(shownAt(15), QColor(255, 0, 0));

	auto panel = topBar(old.get());
	QQmlEngine::setContextForObject(panel.get(), engines[1].rootContext());
	addButton(*panel, 100, "#00ff00");
	settle();
	old.reset();
	QTRY_COMPARE(shownAt(105), QColor(0, 255, 0));
}

QTEST_MAIN(TestSophiaBar);
