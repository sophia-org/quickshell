#pragma once

#include <array>

#include <qhash.h>
#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qpointer.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qtimer.h>
#include <qtmetamacros.h>

#include "session.h"

namespace qs::sophia {

class SophiaPanelWindow;
class SophiaPopupWindow;
class SophiaScreen;

// Carries panels to Sophia as bars. Sophia's pull profile has one bar on one
// output, so one panel that reserves the top edge is taken and the others are
// drawn nowhere. When the bar goes away, as on a reload, another that qualifies
// takes its place on the same connection.
//
// Where Session wants a bar on each output, there is a Qt screen for each output
// with one, and the same holds for the panels of each screen. A screen lasts as
// long as Sophia's binding of its output: one that comes back or changes is new.
//
// A popup anchored to that panel is shown as the bar's popout, one at a time:
// the newest closes the one before it. Its size and place are fixed while it is
// open, so one that changes either is closed and opened again.
// shortcut: no other panels, no popup on a popup, scale 1 assumed;
// upgrade as each is needed.
class SophiaConnection: public QObject {
	Q_OBJECT;

public:
	static SophiaConnection* instance();
	// Before any QML runs: keep the launch descriptors private and answer
	// Session's request to stop.
	static void prepare();
	// Session started this process, so there is a bar to be, or the launcher.
	static bool isLaunched();
	// It started this process as its application launcher. A launcher has no bar.
	static bool isLauncher();
	// End the session and the process.
	void quit(int code);

	// A panel appeared, went away or changed.
	void offer(SophiaPanelWindow* panel);
	// A popup was shown, was hidden or wants another size.
	void offer(SophiaPopupWindow* popup);

signals:
	void stopping();

private:
	// A rectangle that can be clicked, and the item it stands for.
	struct Place {
		qs_sophia_target target;
		QPointer<QQuickItem> item;
	};

	struct Surface {
		QSize grant;
		QImage picture;
		// The places of the current picture, topmost first, and those of the
		// picture last handed over.
		QList<Place> places;
		QList<Place> painted;
		// The rest is for a bar. Its panel, and if it had one when last shown.
		QPointer<SophiaPanelWindow> panel;
		bool hasPanel = false;
		// Where each output has a bar, the output's screen and Sophia's binding.
		SophiaScreen* screen = nullptr;
		quint64 binding = 0;
		// The places of the frames sent.
		QHash<quint64, QList<Place>> sent;
	};

	SophiaConnection();
	void chooseLater();
	void choose();
	void leave(uint32_t surface);
	// Pixels in one of Qt's units. Sophia counts in pixels, and Qt does not.
	[[nodiscard]] qreal scaleOf(uint32_t surface) const;
	// The size in units that covers the grant.
	[[nodiscard]] QSize grantedUnits(uint32_t surface) const;
	// The bar with this panel, or QS_SOPHIA_MOST_SURFACES.
	[[nodiscard]] uint32_t barOf(const QObject* panel) const;
	[[nodiscard]] const QList<Place>* frame(quint64 generation) const;
	bool start();
	void turn();
	void arrange();
	[[nodiscard]] struct qs_sophia_popout place(SophiaPopupWindow* popup) const;
	void onFrame(uint32_t surface, const QImage& image);
	[[nodiscard]] QQuickWindow* window(uint32_t surface) const;
	void collect(uint32_t surface);
	quint64 idFor(QQuickItem* item, qsizetype part);

	static void outputs(void* self, const qs_sophia_output* list, uint32_t count);
	static void granted(void* self, uint32_t surface, uint32_t width, uint32_t height);
	static void closed(void* self, uint64_t id);
	static void workspaces(void* self, const qs_sophia_workspace* list, uint32_t count);
	static void
	paint(void* self, uint32_t surface, uint8_t* pixels, uint32_t width, uint32_t height);
	static uint32_t targets(
	    void* self,
	    uint32_t bar,
	    uint64_t generation,
	    uint64_t shown,
	    int popout,
	    qs_sophia_target* out,
	    uint32_t max
	);
	static void click(void* self, uint64_t generation, uint64_t id);
	static void press(void* self, uint64_t generation, uint64_t id);
	static void drag(void* self, double x, double y);
	static void release(void* self, int cancelled);
	static void steps(void* self, uint64_t generation, uint64_t id, int vertical, int horizontal);
	[[nodiscard]] const Place* pointerPlace(uint64_t generation, uint64_t id) const;

	QList<QPointer<SophiaPanelWindow>> offered;
	// Visible popups, the newest last, and the one that is the popout.
	QList<QPointer<SophiaPopupWindow>> popups;
	QPointer<SophiaPopupWindow> popup;
	quint64 popupId = 0;
	quint64 nextPopupId = 1;
	struct qs_sophia_popout popupPlace = {};
	std::array<Surface, QS_SOPHIA_MOST_SURFACES> surfaces;
	QHash<QObject*, QList<quint64>> ids;
	// The area that the user holds, and where it was then.
	Place held;
	quint64 nextId = 1;
	QSocketNotifier* readable = nullptr;
	QSocketNotifier* writable = nullptr;
	QTimer timer;
	bool choosing = false;
	bool arranging = false;
	bool failed = false;
};

} // namespace qs::sophia
