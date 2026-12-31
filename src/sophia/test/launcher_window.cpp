#include "launcher_window.hpp"
#include <array>
#include <memory>

#include <qcolor.h>
#include <qimage.h>
#include <qlist.h>
#include <qlogging.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qsignalspy.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>
#include <qtest.h>
#include <qtestcase.h>
#include <qtypes.h>
#include <qurl.h>
#include <unistd.h>

#include "../../window/panelinterface.hpp"
#include "../connection.hpp"
#include "../launcher.h"
#include "../launcher_window.hpp"
#include "../panel_window.hpp"
#include "../services/launcher.hpp"

// NOLINTNEXTLINE: the name that Qt generates
extern void qml_register_types_Quickshell_Services_Sophia();

using qs::sophia::SophiaLauncherWindow;
using qs::sophia::services::LauncherFeed;

namespace {

// Stands in for launcher.c: all of launcher.h is defined here, so the linker
// leaves the real one in its library. It does what it is told at the next turn.
struct Edit {
	quint16 kind = 0;
	QByteArray text;
};
struct {
	qs_launcher_host host {};
	int starts = 0;
	bool wanted = false;
	bool open = false;
	bool dirty = false;
	QList<Edit> edits;
	int used = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	int pictures = 0;
	QImage picture;
	qs_launcher_rows rows {};
} session; // NOLINT

} // namespace

extern "C" {
short qs_launcher_events() { return 0; }
int qs_launcher_timeout() { return 5; }
void qs_launcher_dirty() { session.dirty = true; }
void qs_launcher_stop() {}

int qs_launcher_start(const qs_launcher_host* host) {
	// Something to watch that never has anything to say.
	static auto ends = std::array {-1, -1}; // NOLINT
	session.host = *host;
	session.starts++;
	return pipe(ends.data()) == 0 ? ends[0] : -1;
}

int qs_launcher_turn() {
	auto& s = session;
	if (s.wanted != s.open) {
		s.open = s.wanted;
		s.width = s.height = 0;
		s.dirty = s.open;
		(s.open ? s.host.opened : s.host.closed)(s.host.self);
	}
	if (!s.open) return 0;
	for (const auto& edit: s.edits) {
		s.used += s.host.input(
		    s.host.self,
		    edit.kind,
		    edit.text.constData(),
		    static_cast<uint32_t>(edit.text.size())
		);
		s.dirty = true;
	}
	s.edits.clear();
	if (s.width == 0) s.host.size(s.host.self, &s.width, &s.height);
	if (!s.dirty || s.width == 0 || s.height == 0) return 0;
	auto rows = qs_launcher_rows();
	const auto* pixels = s.host.paint(s.host.self, s.width, s.height, &rows);
	if (pixels == nullptr) return 0;
	s.dirty = false;
	s.pictures++;
	s.rows = rows;
	s.picture = QImage(
	                static_cast<const uchar*>(pixels),
	                static_cast<int>(s.width),
	                static_cast<int>(s.height),
	                QImage::Format_ARGB32_Premultiplied
	)
	                .copy();
	return 0;
}
}

namespace {

QQmlEngine* engine() {
	// Not destroyed at exit, when Qt's own globals are gone already.
	static auto* engine = new QQmlEngine(); // NOLINT
	return engine;
}

std::unique_ptr<SophiaLauncherWindow>
launcher(const char* content = "", SophiaLauncherWindow* old = nullptr) {
	auto window = std::make_unique<SophiaLauncherWindow>();
	window->setImplicitWidth(200);
	window->setImplicitHeight(100);
	window->setVisible(true);
	window->reload(old);

	auto component = QQmlComponent(engine());
	component.setData(
	    QByteArray("import QtQuick\nimport Quickshell.Services.Sophia\nItem { id: root\n"
	               "anchors.fill: parent\n")
	        + content + "\n}",
	    QUrl()
	);
	auto* item = qobject_cast<QQuickItem*>(component.create());
	if (item == nullptr) qFatal() << component.errors();
	item->setParent(window->contentItem());
	item->setParentItem(window->contentItem());
	return window;
}

void open() {
	session.wanted = true;
	const auto before = session.pictures;
	QTRY_VERIFY(session.pictures > before);
}

void type(quint16 kind, const QString& text = QString()) {
	session.edits.append({kind, text.toUtf8()});
	QTRY_VERIFY(session.edits.isEmpty());
}

// Long enough for several turns of the connection.
void settle() { QTest::qWait(50); }

QList<int> slotsShown() {
	auto out = QList<int>();
	for (uint32_t i = 0; i < session.rows.count; i++) out.append(session.rows.row[i].slot); // NOLINT
	return out;
}

} // namespace

void TestSophiaLauncher::initTestCase() {
	qml_register_types_Quickshell_Services_Sophia();
	qputenv("SOPHIA_LAUNCH_AUTH_FD", "3");
	qunsetenv("SOPHIA_SHELL_BAR_THICKNESS");
	LauncherFeed::instance()->setApplications({
	    {.slot = 1, .label = "Files", .keywords = "folder", .available = true},
	    {.slot = 2, .label = "Gone", .keywords = "", .available = false},
	    {.slot = 3, .label = "Terminal", .keywords = "shell", .available = true},
	    {.slot = 4, .label = "Zebra", .keywords = "", .available = true},
	});
}

void TestSophiaLauncher::cleanup() {
	session.wanted = false;
	session.edits.clear();
	QTRY_VERIFY(!session.open);
	QVERIFY(!LauncherFeed::instance()->opened);
	QCOMPARE(session.starts, 1);
}

void TestSophiaLauncher::opensAtItsOwnSize() { // NOLINT
	auto window = launcher("Rectangle { anchors.fill: parent; color: SophiaLauncher.opened ? \"#00ff00\" "
	                       ": \"#ff0000\" }");
	settle();
	QCOMPARE(session.pictures, 0);
	open();
	QCOMPARE(session.picture.size(), QSize(200, 100));
	QCOMPARE(session.picture.pixelColor(199, 99), QColor(0, 255, 0));
	// The window's own picture of the same thing is not another one.
	settle();
	QCOMPARE(session.pictures, 1);
}

void TestSophiaLauncher::editsAreInTheNextPicture() { // NOLINT
	auto window = launcher("Rectangle { height: 10; width: 10 * SophiaLauncher.query.length\n"
	                       "color: \"#0000ff\" }");
	open();
	const auto before = session.pictures;
	session.edits = {{QS_LAUNCHER_TEXT, "a"}, {QS_LAUNCHER_TEXT, "b"}, {QS_LAUNCHER_TEXT, "c"}};
	QTRY_COMPARE(session.pictures, before + 1);
	QCOMPARE(session.picture.pixelColor(29, 5), QColor(0, 0, 255));
	QVERIFY(session.picture.pixelColor(31, 5) != QColor(0, 0, 255));
	settle();
	QCOMPARE(session.pictures, before + 1);
}

void TestSophiaLauncher::edits_data() { // NOLINT
	QTest::addColumn<QString>("typed");
	QTest::addColumn<QList<int>>("kinds");
	QTest::addColumn<QString>("query");
	QTest::addColumn<int>("cursor");

	using Kinds = QList<int>;
	const auto text = QString("one two");
	QTest::newRow("text") << text << Kinds {} << text << 7;
	QTest::newRow("backspace") << text << Kinds {QS_LAUNCHER_BACKSPACE} << "one tw" << 6;
	QTest::newRow("left") << text << Kinds {QS_LAUNCHER_LEFT, QS_LAUNCHER_BACKSPACE} << "one to" << 5;
	QTest::newRow("delete") << text << Kinds {QS_LAUNCHER_HOME, QS_LAUNCHER_DELETE} << "ne two" << 0;
	QTest::newRow("end") << text << Kinds {QS_LAUNCHER_HOME, QS_LAUNCHER_END} << text << 7;
	QTest::newRow("right") << text << Kinds {QS_LAUNCHER_HOME, QS_LAUNCHER_RIGHT} << text << 1;
	QTest::newRow("word") << text << Kinds {QS_LAUNCHER_DELETE_WORD} << "one " << 4;
	QTest::newRow("words") << text << Kinds {QS_LAUNCHER_DELETE_WORD, QS_LAUNCHER_DELETE_WORD} << ""
	                       << 0;
	QTest::newRow("to start") << text << Kinds {QS_LAUNCHER_LEFT, QS_LAUNCHER_DELETE_TO_START} << "o"
	                          << 0;
	QTest::newRow("to end") << text << Kinds {QS_LAUNCHER_HOME, QS_LAUNCHER_DELETE_TO_END} << "" << 0;
	// One character to the user, and more than one to Qt.
	const auto family = QString::fromUtf8("a\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7");
	QTest::newRow("whole character") << family << Kinds {QS_LAUNCHER_BACKSPACE} << "a" << 1;
	QTest::newRow("nothing to delete") << "" << Kinds {QS_LAUNCHER_BACKSPACE, QS_LAUNCHER_LEFT} << ""
	                                   << 0;
	QTest::newRow("too long") << QString(257, 'x') << Kinds {} << "" << 0;
}

void TestSophiaLauncher::edits() { // NOLINT
	QFETCH(QString, typed);
	QFETCH(QList<int>, kinds);
	QFETCH(QString, query);
	QFETCH(int, cursor);
	auto window = launcher();
	open();
	// Nothing is left of the last opening.
	QCOMPARE(LauncherFeed::instance()->query, "");
	if (!typed.isEmpty()) type(QS_LAUNCHER_TEXT, typed);
	for (auto kind: kinds) type(static_cast<quint16>(kind));
	QCOMPARE(LauncherFeed::instance()->query, query);
	QCOMPARE(LauncherFeed::instance()->cursor, cursor);
}

void TestSophiaLauncher::stepsReachTheShell() { // NOLINT
	auto window = launcher("property int at: 5\n"
	                       "Connections { target: SophiaLauncher\n"
	                       "function onNext() { root.at++ } function onPrevious() { root.at-- }\n"
	                       "function onNextPage() { root.at += 10 } function onPreviousPage() { root.at -= 10 }\n"
	                       "function onFirst() { root.at = 0 } function onLast() { root.at = 99 } }");
	auto* root = window->contentItem()->childItems().first();
	open();
	const auto used = session.used;
	const auto steps = QList<std::pair<quint16, int>> {
	    {QS_LAUNCHER_NEXT, 6},
	    {QS_LAUNCHER_PREVIOUS, 5},
	    {QS_LAUNCHER_NEXT_PAGE, 15},
	    {QS_LAUNCHER_PREVIOUS_PAGE, 5},
	    {QS_LAUNCHER_LAST, 99},
	    {QS_LAUNCHER_FIRST, 0},
	};
	for (const auto& [kind, at]: steps) {
		type(kind);
		QCOMPARE(root->property("at").toInt(), at);
	}
	QCOMPARE(session.used, used + steps.size());
}

void TestSophiaLauncher::rowsAreWhatSophiaTakes() { // NOLINT
	// Out of order, one not available, one twice, one covered, one hidden, one
	// half out of a list and one out of it.
	auto window = launcher(R"(
		SophiaLauncherRow { slot: 3; y: 40; width: 200; height: 20; selected: true }
		SophiaLauncherRow { slot: 2; y: 20; width: 200; height: 20 }
		SophiaLauncherRow { slot: 3; y: 60; width: 200; height: 20 }
		SophiaLauncherRow { slot: 4; y: 50; width: 200; height: 20 }
		SophiaLauncherRow { slot: 4; y: 0; width: 200; height: 20; visible: false }
		SophiaLauncherRow { slot: 9; y: 0; width: 200; height: 20 }
		Item { y: 80; width: 200; height: 10; clip: true
			SophiaLauncherRow { slot: 1; y: -10; width: 200; height: 15 }
			SophiaLauncherRow { slot: 4; y: 10; width: 200; height: 10 }
		}
	)");
	open();
	QCOMPARE(slotsShown(), QList<int>({3, 1}));
	QCOMPARE(session.rows.selected, 3);
	QCOMPARE(session.rows.row[0].y, 40);
	QCOMPARE(session.rows.row[1].y, 80);
	QCOMPARE(session.rows.row[1].height, 5U);
}

void TestSophiaLauncher::rowsThatTouchDoNotOverlap() { // NOLINT
	auto window = launcher(R"(
		SophiaLauncherRow { slot: 1; y: 0.3; width: 200; height: 20.4; selected: true }
		SophiaLauncherRow { slot: 3; y: 20.7; width: 200; height: 20.4 }
		SophiaLauncherRow { slot: 4; y: 41.1; width: 200; height: 20.4 }
	)");
	open();
	QCOMPARE(slotsShown(), QList<int>({1, 3, 4}));
}

void TestSophiaLauncher::noSelectionMeansNoRows() { // NOLINT
	auto window = launcher(R"(
		SophiaLauncherRow { slot: 1; width: 200; height: 20 }
		SophiaLauncherRow { slot: 2; y: 20; width: 200; height: 20; selected: true }
	)");
	open();
	QCOMPARE(session.rows.count, 0U);
	QCOMPARE(session.rows.selected, 0);
}

void TestSophiaLauncher::laterChangeIsSentOnce() { // NOLINT
	auto window = launcher("Rectangle { objectName: \"fill\"; anchors.fill: parent; color: \"#ff0000\" }");
	open();
	settle();
	const auto before = session.pictures;
	auto* fill = window->contentItem()->childItems().first()->childItems().first();
	fill->setProperty("color", QColor("#00ff00"));
	QTRY_COMPARE(session.picture.pixelColor(5, 5), QColor(0, 255, 0));
	settle();
	QCOMPARE(session.pictures, before + 1);
}

void TestSophiaLauncher::sizeIsFixedWhileOpen() { // NOLINT
	auto window = launcher();
	open();
	window->setImplicitHeight(60);
	settle();
	QCOMPARE(window->height(), 100);
	QCOMPARE(session.picture.size(), QSize(200, 100));
	session.wanted = false;
	QTRY_COMPARE(window->height(), 60);
	open();
	QCOMPARE(session.picture.size(), QSize(200, 60));
}

void TestSophiaLauncher::closedWindowIsNotDrawn() { // NOLINT
	auto window = launcher("Rectangle { anchors.fill: parent; color: \"#ff0000\" }");
	auto frames = QSignalSpy(window.get(), &SophiaLauncherWindow::frame);
	open();
	session.wanted = false;
	QTRY_VERIFY(!session.open);
	settle();
	frames.clear();
	auto* fill = window->contentItem()->childItems().first()->childItems().first();
	fill->setProperty("color", QColor("#00ff00"));
	settle();
	QCOMPARE(frames.size(), 0);
}

void TestSophiaLauncher::reloadKeepsTheLauncher() { // NOLINT
	auto old = launcher("Rectangle { anchors.fill: parent; color: \"#ff0000\" }");
	open();
	QCOMPARE(session.picture.pixelColor(5, 5), QColor(255, 0, 0));
	auto window = launcher("Rectangle { anchors.fill: parent; color: \"#00ff00\" }", old.get());
	old.release()->deleteLater();
	QTRY_COMPARE(session.picture.pixelColor(5, 5), QColor(0, 255, 0));
}

void TestSophiaLauncher::barIsNotTaken() { // NOLINT
	QVERIFY(qs::sophia::SophiaConnection::isLauncher());
	// A bar would sign in as another role, and that ends the process.
	auto panel = qs::sophia::SophiaPanelWindow();
	auto anchors = Anchors();
	anchors.mLeft = anchors.mRight = anchors.mTop = true;
	panel.setAnchors(anchors);
	panel.setImplicitHeight(24);
	panel.setVisible(true);
	panel.reload(nullptr);
	auto window = launcher();
	open();
	settle();
	QVERIFY(session.open);
}

QTEST_MAIN(TestSophiaLauncher);
