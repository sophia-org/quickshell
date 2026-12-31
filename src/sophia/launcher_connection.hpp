#pragma once

#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qpointer.h>
#include <qsocketnotifier.h>
#include <qtimer.h>
#include <qtmetamacros.h>

#include "launcher.h"

namespace qs::sophia {

class SophiaLauncherWindow;

// Carries one window to Sophia as its application launcher. A process has one
// role, which Session gives it at launch: this one or the bar.
class LauncherConnection: public QObject {
	Q_OBJECT;

public:
	static LauncherConnection* instance();

	// A window was shown or hidden. The newest that is visible is used.
	void offer(SophiaLauncherWindow* window);

private:
	LauncherConnection();
	void start();
	void stop();
	void turn();
	[[nodiscard]] SophiaLauncherWindow* window() const;

	static void catalog(void* self, const qs_launcher_app* list, uint32_t count);
	static void opened(void* self);
	static void closed(void* self);
	static int input(void* self, uint16_t kind, const char* text, uint32_t bytes);
	static void size(void* self, uint32_t* width, uint32_t* height);
	static const void* paint(void* self, uint32_t width, uint32_t height, qs_launcher_rows* rows);

	QList<QPointer<SophiaLauncherWindow>> offered;
	// As drawn, and as Sophia takes it.
	QImage drawn;
	QImage picture;
	QSocketNotifier* readable = nullptr;
	QSocketNotifier* writable = nullptr;
	QTimer timer;
	bool starting = false;
	bool stopped = false;
};

} // namespace qs::sophia
