#pragma once

#include <qhash.h>
#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qpoint.h>
#include <qpointer.h>
#include <qquickitem.h>
#include <qsocketnotifier.h>
#include <qtimer.h>
#include <qtmetamacros.h>

#include "session.h"

namespace qs::sophia {

class SophiaPanelWindow;

// Carries one panel to Sophia as the bar. Sophia's pull profile has one bar on
// one output, so the first panel that reserves space is taken and the others
// are drawn nowhere.
// shortcut: no popouts, no other panels, one output, scale 1 assumed;
// upgrade as each is needed.
class SophiaConnection: public QObject {
	Q_OBJECT;

public:
	static SophiaConnection* instance();

	// A panel became visible or changed. Takes it as the bar if none is taken.
	void offer(SophiaPanelWindow* panel);

private:
	SophiaConnection();
	void turn();
	void onFrame(const QImage& image);

	static void granted(void* self, uint32_t width, uint32_t height);
	static void paint(void* self, uint8_t* pixels, uint32_t width, uint32_t height);
	static uint32_t targets(void* self, uint64_t generation, qs_sophia_target* out, uint32_t max);
	static void click(void* self, uint64_t generation, uint32_t index);

	QPointer<SophiaPanelWindow> bar;
	QImage picture;
	// Where to click for each target of the last few pictures sent.
	QHash<quint64, QList<QPointF>> sent;
	QSocketNotifier* readable = nullptr;
	QSocketNotifier* writable = nullptr;
	QTimer timer;
	bool failed = false;
};

} // namespace qs::sophia
