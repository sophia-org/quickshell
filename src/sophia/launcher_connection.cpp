#include "launcher_connection.hpp"

#include <poll.h>
#include <qimage.h>
#include <qlist.h>
#include <qlogging.h>
#include <qobject.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qstring.h>
#include <qtimer.h>
#include <qtypes.h>

#include "connection.hpp"
#include "launcher.h"
#include "launcher_window.hpp"
#include "services/launcher.hpp"
#include "session.h"

namespace qs::sophia {

using services::LauncherFeed;

LauncherConnection* LauncherConnection::instance() {
	static auto* instance = new LauncherConnection(); // NOLINT: lives as long as the process
	return instance;
}

LauncherConnection::LauncherConnection() {
	this->timer.setSingleShot(true);
	QObject::connect(&this->timer, &QTimer::timeout, this, &LauncherConnection::turn);
	QObject::connect(
	    SophiaConnection::instance(),
	    &SophiaConnection::stopping,
	    this,
	    &LauncherConnection::stop
	);
}

void LauncherConnection::stop() {
	this->stopped = true;
	this->timer.stop();
	if (this->readable != nullptr) this->readable->setEnabled(false);
	if (this->writable != nullptr) this->writable->setEnabled(false);
	qs_launcher_stop();
}

SophiaLauncherWindow* LauncherConnection::window() const {
	for (auto it = this->offered.crbegin(); it != this->offered.crend(); ++it) {
		if (*it != nullptr && (*it)->isVisibleDirect()) return *it;
	}
	return nullptr;
}

void LauncherConnection::offer(SophiaLauncherWindow* window) {
	if (this->stopped || !SophiaConnection::isLauncher()) return;
	if (!this->offered.contains(window)) {
		this->offered.removeIf([](const auto& other) { return other == nullptr; });
		this->offered.append(window);
		QObject::connect(window, &SophiaLauncherWindow::frame, this, [this, window](const QImage& image) {
			// Most are of an edit that was drawn when it was made.
			if (window != this->window() || image == this->drawn) return;
			qs_launcher_dirty();
			this->turn();
		});
	}
	window->setOpened(LauncherFeed::instance()->opened);
	if (this->starting) return;
	// Later, because the first offer comes before the event loop runs, when
	// exit() has no effect.
	this->starting = true;
	QTimer::singleShot(0, this, &LauncherConnection::start);
}

void LauncherConnection::start() {
	if (this->stopped) return;
	const qs_launcher_host host = {
	    .self = this,
	    .catalog = &LauncherConnection::catalog,
	    .opened = &LauncherConnection::opened,
	    .closed = &LauncherConnection::closed,
	    .input = &LauncherConnection::input,
	    .size = &LauncherConnection::size,
	    .paint = &LauncherConnection::paint,
	};

	auto fd = qs_launcher_start(&host);
	if (fd < 0) {
		const auto interrupted = qs_sophia_interrupted() != 0;
		if (!interrupted) qCritical() << "Could not sign in to Sophia as the launcher.";
		SophiaConnection::instance()->quit(interrupted ? 0 : 1);
		return;
	}

	this->readable = new QSocketNotifier(fd, QSocketNotifier::Read, this);
	this->writable = new QSocketNotifier(fd, QSocketNotifier::Write, this);
	QObject::connect(this->readable, &QSocketNotifier::activated, this, &LauncherConnection::turn);
	QObject::connect(this->writable, &QSocketNotifier::activated, this, &LauncherConnection::turn);
	this->turn();
}

void LauncherConnection::turn() {
	if (this->stopped || this->readable == nullptr) return;

	if (qs_launcher_turn() != 0) {
		// Session restarts a component that exits.
		qCritical() << "The Sophia session ended.";
		SophiaConnection::instance()->quit(1);
		return;
	}

	this->writable->setEnabled((qs_launcher_events() & POLLOUT) != 0);
	// Closed, it sleeps until Session has something to say.
	const auto wait = qs_launcher_timeout();
	if (wait < 0) this->timer.stop();
	else this->timer.start(wait);
}

void LauncherConnection::catalog(void* /*self*/, const qs_launcher_app* list, uint32_t count) {
	auto next = QList<services::SophiaApplication>();
	for (uint32_t i = 0; i < count; i++) {
		const auto& from = list[i]; // NOLINT
		auto to = services::SophiaApplication();
		to.slot = from.slot;
		to.label = QString::fromUtf8(from.label, from.label_bytes);
		to.keywords = QString::fromUtf8(from.keywords, from.keywords_bytes);
		to.available = from.available != 0;
		next.append(to);
	}
	LauncherFeed::instance()->setApplications(next);
}

void LauncherConnection::opened(void* self) {
	auto* that = static_cast<LauncherConnection*>(self);
	LauncherFeed::instance()->setOpened(true);
	if (auto* window = that->window()) window->setOpened(true);
}

void LauncherConnection::closed(void* self) {
	auto* that = static_cast<LauncherConnection*>(self);
	LauncherFeed::instance()->setOpened(false);
	that->drawn = QImage();
	that->picture = QImage();
	for (const auto& window: that->offered) {
		if (window != nullptr) window->setOpened(false);
	}
}

int LauncherConnection::input(void* /*self*/, uint16_t kind, const char* text, uint32_t bytes) {
	return LauncherFeed::instance()->input(kind, QString::fromUtf8(text, bytes)) ? 1 : 0;
}

void LauncherConnection::size(void* self, uint32_t* width, uint32_t* height) {
	auto* window = static_cast<LauncherConnection*>(self)->window();
	if (window == nullptr) return;
	*width = static_cast<uint32_t>(qMax(0, window->implicitWidth()));
	*height = static_cast<uint32_t>(qMax(0, window->implicitHeight()));
}

const void*
LauncherConnection::paint(void* self, uint32_t width, uint32_t height, qs_launcher_rows* rows) {
	auto* that = static_cast<LauncherConnection*>(self);
	auto* window = that->window();
	if (window == nullptr) return nullptr;
	const auto size = QSize(static_cast<int>(width), static_cast<int>(height));
	that->drawn = window->draw(size);
	if (that->drawn.isNull()) return nullptr;
	// Premultiplied ARGB32 is BGRA in memory on a little-endian machine, which
	// is what Sophia takes, and Qt puts no gap between its lines.
	that->picture = that->drawn.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	*rows = window->rows();
	return that->picture.constBits();
}

} // namespace qs::sophia
