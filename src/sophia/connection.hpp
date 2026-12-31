#pragma once

#include <qhash.h>
#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qpointer.h>
#include <qquickitem.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qtimer.h>
#include <qtmetamacros.h>

#include "session.h"

namespace qs::sophia {

class SophiaPanelWindow;

// Carries one panel to Sophia as the bar. Sophia's pull profile has one bar on
// one output, so one panel that reserves the top edge is taken and the others
// are drawn nowhere. When the bar goes away, as on a reload, another that
// qualifies takes its place on the same connection.
// shortcut: no popouts, no other panels, one output, scale 1 assumed;
// upgrade as each is needed.
class SophiaConnection: public QObject {
	Q_OBJECT;

public:
	static SophiaConnection* instance();
	// Before any QML runs: keep the launch descriptors private and answer
	// Session's request to stop.
	static void prepare();

	// A panel appeared, went away or changed.
	void offer(SophiaPanelWindow* panel);

private:
	// A rectangle that can be clicked, and the item it stands for.
	struct Place {
		qs_sophia_target target;
		QPointer<QQuickItem> item;
	};

	SophiaConnection();
	void choose();
	bool start();
	void quit(int code);
	void turn();
	void onFrame(const QImage& image);
	void collect();
	quint64 idFor(QQuickItem* item, qsizetype part);

	static void granted(void* self, uint32_t width, uint32_t height);
	static void paint(void* self, uint8_t* pixels, uint32_t width, uint32_t height);
	static uint32_t
	targets(void* self, uint64_t generation, uint64_t shown, qs_sophia_target* out, uint32_t max);
	static void click(void* self, uint64_t generation, uint64_t id);

	QList<QPointer<SophiaPanelWindow>> offered;
	QPointer<SophiaPanelWindow> bar;
	QSize grant;
	QImage picture;
	// The places of the current picture, topmost first, and those of the
	// pictures sent.
	QList<Place> painted;
	QHash<quint64, QList<Place>> sent;
	QHash<QObject*, QList<quint64>> ids;
	quint64 nextId = 1;
	QSocketNotifier* readable = nullptr;
	QSocketNotifier* writable = nullptr;
	QTimer timer;
	bool choosing = false;
	bool hasBar = false;
	bool failed = false;
};

} // namespace qs::sophia
