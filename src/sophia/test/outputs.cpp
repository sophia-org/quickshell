#include "outputs.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <utility>

#include <qcolor.h>
#include <qguiapplication.h>
#include <qimage.h>
#include <qlist.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qscreen.h>
#include <qsize.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>
#include <qtest.h>
#include <qtestcase.h>
#include <unistd.h>

#include "../../core/popupanchor.hpp"
#include "../../core/qmlglobal.hpp"
#include "../../window/panelinterface.hpp"
#include "../../window/proxywindow.hpp"
#include "../connection.hpp"
#include "../panel_window.hpp"
#include "../popup_window.hpp"
#include "../services/workspaces.hpp"
#include "../session.h"

extern void qml_register_types_Quickshell_Services_Sophia();

using qs::sophia::SophiaConnection;
using qs::sophia::SophiaPanelWindow;
using qs::sophia::SophiaPopupWindow;

namespace {

constexpr auto HEIGHT = 24;

struct Bar {
	qs_sophia_output output {};
	bool granted = false;
	bool dirty = false;
	quint64 shown = 0;
	QImage picture;
	QList<qs_sophia_target> targets;
};

// Stands in for session.c, as in bar.cpp, with a bar on each output.
struct {
	qs_sophia_host host {};
	int starts = 0;
	std::map<quint32, Bar> bars;
	bool changed = false;
	quint64 generation = 0;
	struct qs_sophia_popout wanted {};
	quint64 open = 0;
	quint32 pointer = 0;
} session; // NOLINT

QImage painted(quint32 surface, QSize size) {
	auto image = QImage(size, QImage::Format_ARGB32_Premultiplied);
	session.host.paint(session.host.self, surface, image.bits(), image.width(), image.height());
	return image;
}

} // namespace

extern "C" {
short qs_sophia_events() { return 0; }
int qs_sophia_timeout() { return 5; }
uint32_t qs_sophia_pointer() { return session.pointer; }
void qs_sophia_dirty(uint32_t surface) {
	if (session.bars.contains(surface)) session.bars[surface].dirty = true;
}
void qs_sophia_popout(const struct qs_sophia_popout* popout) {
	if (popout == nullptr) session.wanted = {};
	else session.wanted = *popout;
}
void qs_sophia_stop() {}

int qs_sophia_start(const qs_sophia_host* host) {
	static auto ends = std::array {-1, -1}; // NOLINT
	session.host = *host;
	session.starts++;
	return pipe(ends.data()) == 0 ? ends[0] : -1;
}

int qs_sophia_turn() {
	auto& s = session;
	if (std::exchange(s.changed, false)) {
		auto list = QList<qs_sophia_output>();
		for (const auto& [surface, bar]: s.bars) list.append(bar.output);
		s.host.outputs(s.host.self, list.constData(), list.size());
	}
	s.open = s.wanted.id;
	for (auto& [surface, bar]: s.bars) {
		const auto size = QSize(static_cast<int>(bar.output.width), qRound(HEIGHT * bar.output.scale));
		if (!std::exchange(bar.granted, true)) {
			s.host.granted(s.host.self, surface, size.width(), size.height());
		}
		if (!std::exchange(bar.dirty, false)) continue;
		bar.picture = painted(surface, size);
		auto found = std::array<qs_sophia_target, 64>();
		const auto count =
		    s.host.targets(s.host.self, surface, ++s.generation, bar.shown, 0, found.data(), found.size());
		bar.shown = s.generation;
		bar.targets = QList(found.begin(), found.begin() + count);
	}
	return 0;
}
}

namespace {

void attach(quint32 surface, quint64 id, quint64 binding, int width, double scale = 1) {
	session.bars[surface] = Bar();
	session.bars[surface].output = {
	    .surface = surface,
	    .id = id,
	    .binding = binding,
	    .width = static_cast<uint32_t>(width),
	    .height = 480,
	    .scale = scale,
	};
	session.changed = true;
}

QuickshellScreenInfo* screen(const QString& name) {
	for (auto* info: QuickshellTracked::instance()->screens) {
		if (info->name() == name) return info;
	}
	return nullptr;
}

QStringList names() {
	auto names = QStringList();
	for (auto* info: QuickshellTracked::instance()->screens) names.append(info->name());
	names.sort();
	return names;
}

QQuickItem* addButton(ProxyWindowBase& window, const char* color) {
	static auto* engine = new QQmlEngine(); // NOLINT
	auto component = QQmlComponent(engine);
	component.setData(
	    "import QtQuick\nMouseArea { property int clicks: 0; property alias color: fill.color\n"
	    "x: 10; width: 20; height: 10; onClicked: clicks++\n"
	    "Rectangle { id: fill; anchors.fill: parent } }",
	    QUrl()
	);
	auto* item =
	    qobject_cast<QQuickItem*>(component.createWithInitialProperties({{"color", QColor(color)}}));
	if (item == nullptr) qFatal() << component.errors();
	item->setParent(window.contentItem());
	item->setParentItem(window.contentItem());
	return item;
}

std::unique_ptr<SophiaPanelWindow> barOn(const QString& name) {
	auto panel = std::make_unique<SophiaPanelWindow>();
	auto anchors = Anchors();
	anchors.mLeft = anchors.mRight = anchors.mTop = true;
	panel->setScreen(screen(name));
	panel->setAnchors(anchors);
	panel->setImplicitHeight(HEIGHT);
	panel->setVisible(true);
	panel->reload();
	return panel;
}

std::unique_ptr<SophiaPopupWindow> popupOn(ProxyWindowBase& panel) {
	auto popup = std::make_unique<SophiaPopupWindow>();
	popup->setImplicitWidth(200);
	popup->setImplicitHeight(100);
	popup->anchor()->setWindow(&panel);
	popup->anchor()->setRect(Box(100, HEIGHT, 1, 1));
	popup->reload();
	return popup;
}

QColor shownOn(quint32 surface) {
	const auto& picture = session.bars[surface].picture;
	return picture.isNull() ? QColor() : picture.pixelColor(15, 5);
}

void click(quint32 surface) {
	const auto& bar = session.bars[surface];
	QCOMPARE(bar.targets.size(), 1);
	session.host.click(session.host.self, bar.shown, bar.targets.first().id);
}

int clicks(QQuickItem* item) { return item->property("clicks").toInt(); }

} // namespace

void TestSophiaOutputs::twoBarsOneConnection() { // NOLINT
	qputenv("SOPHIA_LAUNCH_AUTH_FD", "3");
	qputenv("SOPHIA_SHELL_BAR_THICKNESS", "24");
	qputenv("SOPHIA_PIXEL_SOURCE_FDS", "4,5");
	qunsetenv("SOPHIA_SERVICE_9P_SOCKET");
	QuickshellTracked::init();
	QCOMPARE(names().size(), 1);

	// The connection comes first, and brings the screens. Qt's own is not one.
	attach(QS_SOPHIA_BAR, 7, 1, 640);
	attach(QS_SOPHIA_BAR_2, 9, 2, 800);
	SophiaConnection::prepare();
	QVERIFY(names().isEmpty());
	QTRY_COMPARE(names(), QStringList({"sophia-7", "sophia-9"}));
	QCOMPARE(screen("sophia-9")->width(), 800);
	QCOMPARE(QGuiApplication::primaryScreen()->name(), "sophia-7");

	// Each has its own size, picture and clicks.
	auto left = barOn("sophia-7");
	auto right = barOn("sophia-9");
	auto* onLeft = addButton(*left, "#ff0000");
	auto* onRight = addButton(*right, "#00ff00");
	QTRY_COMPARE(shownOn(QS_SOPHIA_BAR), QColor(255, 0, 0));
	QTRY_COMPARE(shownOn(QS_SOPHIA_BAR_2), QColor(0, 255, 0));
	QCOMPARE(left->width(), 640);
	QCOMPARE(right->width(), 800);
	click(QS_SOPHIA_BAR_2);
	QCOMPARE(std::pair(clicks(onLeft), clicks(onRight)), std::pair(0, 1));
	click(QS_SOPHIA_BAR);
	QCOMPARE(std::pair(clicks(onLeft), clicks(onRight)), std::pair(1, 1));
	// A new picture on one leaves the frame of the other good for a click.
	onLeft->setProperty("color", QColor("#0000ff"));
	QTRY_COMPARE(shownOn(QS_SOPHIA_BAR), QColor(0, 0, 255));
	click(QS_SOPHIA_BAR_2);
	QCOMPARE(clicks(onRight), 2);

	// One popout for both.
	auto first = popupOn(*right);
	auto second = popupOn(*left);
	first->setVisible(true);
	QTRY_VERIFY(session.open != 0);
	QCOMPARE(session.wanted.bar, quint32(QS_SOPHIA_BAR_2));
	const auto id = session.open;
	second->setVisible(true);
	QTRY_VERIFY(session.open > id);
	QCOMPARE(session.wanted.bar, quint32(QS_SOPHIA_BAR));
	QVERIFY(!first->isVisible() && second->isVisible());
	second->setVisible(false);
	QTRY_COMPARE(session.open, 0);

	// A workspace says where it is.
	const auto list = std::array<qs_sophia_workspace, 2> {{
	    {.id = 1, .action = 5, .state = 0, .name = "1", .name_bytes = 1, .output = 7},
	    {.id = 2, .action = 6, .state = 0, .name = "2", .name_bytes = 1, .output = 9},
	}};
	session.host.workspaces(session.host.self, list.data(), list.size());
	const auto& feed = qs::sophia::services::WorkspaceFeed::instance()->list;
	QCOMPARE(feed.at(0).screen, "sophia-7");
	QCOMPARE(feed.at(1).screen, "sophia-9");

	// The second output changes, so its screen and bar are new. The first goes on.
	auto* kept = screen("sophia-7");
	attach(QS_SOPHIA_BAR_2, 9, 3, 1024);
	QTRY_VERIFY(screen("sophia-9") != nullptr && screen("sophia-9")->width() == 1024);
	QCOMPARE(screen("sophia-7"), kept);
	QCOMPARE(names().size(), 2);
	right = barOn("sophia-9");
	addButton(*right, "#ffff00");
	QTRY_COMPARE(shownOn(QS_SOPHIA_BAR_2), QColor(255, 255, 0));
	QCOMPARE(right->width(), 1024);
	click(QS_SOPHIA_BAR);
	QCOMPARE(clicks(onLeft), 2);

	// The first one goes.
	session.bars.erase(QS_SOPHIA_BAR);
	session.changed = true;
	QTRY_COMPARE(names(), QStringList("sophia-9"));
	QCOMPARE(QGuiApplication::primaryScreen()->name(), "sophia-9");
	left.reset();
	click(QS_SOPHIA_BAR_2);

	// An output with two pixels to a unit. Qt counts in units, and Sophia in pixels.
	attach(QS_SOPHIA_BAR, 7, 4, 1600, 2);
	QTRY_VERIFY(screen("sophia-7") != nullptr);
	QCOMPARE(screen("sophia-7")->width(), 800);
	QCOMPARE(screen("sophia-7")->height(), 240);
	QCOMPARE(screen("sophia-7")->devicePixelRatio(), 2);
	auto fine = barOn("sophia-7");
	auto* onFine = addButton(*fine, "#ff00ff");
	const auto& drawn = session.bars[QS_SOPHIA_BAR].picture;
	QTRY_COMPARE(drawn.pixelColor(59, 19), QColor(255, 0, 255));
	QCOMPARE(std::pair(fine->width(), fine->height()), std::pair(800, HEIGHT));
	QCOMPARE(drawn.size(), QSize(1600, 2 * HEIGHT));
	QCOMPARE(drawn.pixelColor(20, 0), QColor(255, 0, 255));
	const auto empty = drawn.pixelColor(0, 47);
	QVERIFY(empty != QColor(255, 0, 255));
	QCOMPARE(drawn.pixelColor(19, 0), empty);
	QCOMPARE(drawn.pixelColor(60, 19), empty);
	QCOMPARE(drawn.pixelColor(59, 20), empty);
	click(QS_SOPHIA_BAR);
	QCOMPARE(clicks(onFine), 1);
	const auto place = session.bars[QS_SOPHIA_BAR].targets.first();
	QCOMPARE(QRect(place.x, place.y, place.width, place.height), QRect(20, 0, 40, 20));
	// The other bar is still drawn at its own scale.
	QCOMPARE(session.bars[QS_SOPHIA_BAR_2].picture.size(), QSize(1024, HEIGHT));

	// Its popup is at that scale too, and at the other one when it hangs from the other bar.
	auto popup = popupOn(*fine);
	auto* inside = addButton(*popup, "#00ffff");
	const auto shows = [&](quint32 bar, int scale) {
		const auto last = session.open;
		popup->setVisible(true);
		QTRY_VERIFY(session.open > last);
		const auto& w = session.wanted;
		QCOMPARE(w.bar, bar);
		QCOMPARE(QSize(w.width, w.height), QSize(200, 100) * scale);
		QCOMPARE(w.x, uint32_t(100 * scale));
		session.host.granted(session.host.self, QS_SOPHIA_POPOUT, w.width, w.height);
		const auto at = QPoint(30, 10) * scale - QPoint(1, 1);
		QTRY_COMPARE(
		    painted(QS_SOPHIA_POPOUT, QSize(w.width, w.height)).pixelColor(at),
		    QColor(0, 255, 255)
		);
		QCOMPARE(std::pair(popup->width(), popup->height()), std::pair(200, 100));
		auto found = std::array<qs_sophia_target, 64>();
		const auto shown = session.bars[bar].shown;
		const auto count = session.host.targets(
		    session.host.self,
		    bar,
		    ++session.generation,
		    shown,
		    1,
		    found.data(),
		    found.size()
		);
		QCOMPARE(count, 2);
		QCOMPARE(found[0].surface, quint32(QS_SOPHIA_POPOUT));
		QCOMPARE(
		    QRect(found[0].x, found[0].y, found[0].width, found[0].height),
		    QRect(10 * scale, 0, 20 * scale, 10 * scale)
		);
		const auto before = clicks(inside);
		session.host.click(session.host.self, session.generation, found[0].id);
		QCOMPARE(clicks(inside), before + 1);
		popup->setVisible(false);
		QTRY_COMPARE(session.open, 0);
	};
	shows(QS_SOPHIA_BAR, 2);
	popup->anchor()->setWindow(right.get());
	shows(QS_SOPHIA_BAR_2, 1);
	popup->anchor()->setWindow(fine.get());
	shows(QS_SOPHIA_BAR, 2);

	// A drag over the part of an area that can be seen.
	session.pointer = QS_SOPHIA_DRAG_X;
	qml_register_types_Quickshell_Services_Sophia();
	auto engine = QQmlEngine();
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQuick\nimport Quickshell.Services.Sophia\n"
	    "Item { x: 100; width: 150; height: 20; clip: true; property string log\n"
	    "Rectangle { anchors.fill: parent; color: area.available ? 'red' : 'blue' }\n"
	    "SophiaPointerArea { id: area; x: 50; width: 200; height: 20; dragX: true\n"
	    "onMoved: (x, y) => parent.log += x + ' ' } }",
	    QUrl()
	);
	auto* area = qobject_cast<QQuickItem*>(component.create());
	QVERIFY2(area != nullptr, qPrintable(component.errorString()));
	area->setParent(fine->contentItem());
	area->setParentItem(fine->contentItem());
	const auto& targets = session.bars[QS_SOPHIA_BAR].targets;
	QTRY_COMPARE(targets.size(), 2);
	auto dragged = std::ranges::find(targets, quint32(QS_SOPHIA_DRAG_X), &qs_sophia_target::pointer);
	QVERIFY(dragged != targets.end());
	QCOMPARE(QRect(dragged->x, dragged->y, dragged->width, dragged->height), QRect(300, 0, 200, 40));
	session.host.press(session.host.self, session.bars[QS_SOPHIA_BAR].shown, dragged->id);
	session.host.drag(session.host.self, 0.5, 0.5);
	session.host.drag(session.host.self, 1, 0.5);
	session.host.release(session.host.self, 0);
	QCOMPARE(area->property("log").toString(), "0.25 0.5 ");
	session.pointer = 0;

	// No whole number of units has 1600 pixels at this scale. The picture and its
	// targets end at the grant.
	popup.reset();
	fine.reset();
	attach(QS_SOPHIA_BAR, 7, 5, 1600, 1.5);
	QTRY_VERIFY(screen("sophia-7") != nullptr && screen("sophia-7")->devicePixelRatio() == 1.5);
	fine = barOn("sophia-7");
	auto* wide = addButton(*fine, "#123456");
	wide->setX(0);
	wide->setWidth(2000);
	QTRY_COMPARE(shownOn(QS_SOPHIA_BAR), QColor("#123456"));
	QCOMPARE(session.bars[QS_SOPHIA_BAR].picture.size(), QSize(1600, 36));
	QCOMPARE(session.bars[QS_SOPHIA_BAR].picture.pixelColor(1599, 14), QColor("#123456"));
	const auto whole = session.bars[QS_SOPHIA_BAR].targets.first();
	QCOMPARE(QRect(whole.x, whole.y, whole.width, whole.height), QRect(0, 0, 1600, 15));
	click(QS_SOPHIA_BAR);
	QCOMPARE(clicks(wide), 1);
	QCOMPARE(session.starts, 1);
}

QTEST_MAIN(TestSophiaOutputs);
