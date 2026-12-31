#include "connection.hpp"
#include <csignal>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <qcoreapplication.h>
#include <qimage.h>
#include <qlogging.h>
#include <qobject.h>
#include <qpoint.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qregion.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qtenvironmentvariables.h>
#include <qtimer.h>
#include <qtypes.h>
#include <unistd.h>

#include "../core/generation.hpp"
#include "../window/panelinterface.hpp"
#include "panel_window.hpp"
#include "session.h"
#include "targets.hpp"

namespace qs::sophia {

SophiaConnection* SophiaConnection::instance() {
	static auto* instance = new SophiaConnection(); // NOLINT: lives as long as the process
	return instance;
}

SophiaConnection::SophiaConnection() {
	this->timer.setSingleShot(true);
	QObject::connect(&this->timer, &QTimer::timeout, this, &SophiaConnection::turn);
}

void SophiaConnection::offer(SophiaPanelWindow* panel) {
	if (this->bar != nullptr || this->failed) return;
	// Session's launcher supplies this. Without it there is nothing to sign in to.
	if (!qEnvironmentVariableIsSet("SOPHIA_LAUNCH_AUTH_FD")) return;
	if (!panel->isVisibleDirect() || panel->exclusionMode() == ExclusionMode::Ignore) return;
	// A bar is a strip along one edge: anchored to it and to both of its ends,
	// and not to the edge opposite. A panel over the whole output is not one.
	auto anchors = panel->anchors();
	auto edges = anchors.mLeft + anchors.mRight + anchors.mTop + anchors.mBottom;
	if (edges != 3) return;

	const qs_sophia_host host = {
	    .self = this,
	    .granted = &SophiaConnection::granted,
	    .paint = &SophiaConnection::paint,
	    .targets = &SophiaConnection::targets,
	    .click = &SophiaConnection::click,
	};

	auto fd = qs_sophia_start(&host);
	if (fd < 0) {
		this->failed = true;
		qCritical() << "Could not sign in to Sophia as the bar.";
		QCoreApplication::exit(1);
		return;
	}

	this->bar = panel;

	// Session asks a component to stop with SIGTERM and expects a clean exit.
	static int stopPipe[2] = {-1, -1}; // NOLINT
	if (pipe2(stopPipe, O_CLOEXEC | O_NONBLOCK) == 0) {
		struct sigaction action = {};
		action.sa_handler = [](int) {
			const char byte = 0;
			(void) write(stopPipe[1], &byte, 1);
		};
		sigaction(SIGTERM, &action, nullptr);
		auto* stopping = new QSocketNotifier(stopPipe[0], QSocketNotifier::Read, this);
		QObject::connect(stopping, &QSocketNotifier::activated, this, [this, stopping] {
			stopping->setEnabled(false);
			this->failed = true;
			this->readable->setEnabled(false);
			this->writable->setEnabled(false);
			qs_sophia_stop();
			// Quickshell's own way out, as for its kill command.
			auto* generation = EngineGeneration::currentGeneration();
			if (generation != nullptr) generation->quit();
			else QCoreApplication::exit(0);
		});
	}
	QObject::connect(panel, &SophiaPanelWindow::frame, this, &SophiaConnection::onFrame);

	this->readable = new QSocketNotifier(fd, QSocketNotifier::Read, this);
	this->writable = new QSocketNotifier(fd, QSocketNotifier::Write, this);
	QObject::connect(this->readable, &QSocketNotifier::activated, this, &SophiaConnection::turn);
	QObject::connect(this->writable, &QSocketNotifier::activated, this, &SophiaConnection::turn);
	this->turn();
}

void SophiaConnection::turn() {
	if (this->failed) return;

	if (qs_sophia_turn() != 0) {
		this->failed = true;
		this->readable->setEnabled(false);
		this->writable->setEnabled(false);
		qs_sophia_stop();
		// Session restarts a component that exits.
		qCritical() << "The Sophia session ended.";
		QCoreApplication::exit(1);
		return;
	}

	this->writable->setEnabled((qs_sophia_events() & POLLOUT) != 0);
	this->timer.start(qs_sophia_timeout());
}

void SophiaConnection::onFrame(const QImage& image) {
	this->picture = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	qs_sophia_dirty();
	this->turn();
}

void SophiaConnection::granted(void* self, uint32_t width, uint32_t height) {
	auto* that = static_cast<SophiaConnection*>(self);
	if (that->bar == nullptr) return;
	that->bar->setGrantedSize(QSize(static_cast<int>(width), static_cast<int>(height)));
}

void SophiaConnection::paint(void* self, uint8_t* pixels, uint32_t width, uint32_t height) {
	auto* that = static_cast<SophiaConnection*>(self);
	const auto& picture = that->picture;
	const auto row = static_cast<size_t>(width) * 4;

	// Premultiplied ARGB32 is BGRA in memory on a little-endian machine, which
	// is what Sophia takes. A picture of another size is cut or padded: the
	// panel draws again at the granted size.
	std::memset(pixels, 0, row * height);
	if (picture.isNull()) return;

	const auto rows = qMin(static_cast<int>(height), picture.height());
	const auto bytes = qMin(row, static_cast<size_t>(picture.width()) * 4);
	for (auto y = 0; y < rows; y++) {
		std::memcpy(pixels + row * static_cast<size_t>(y), picture.constScanLine(y), bytes);
	}
}

uint32_t
SophiaConnection::targets(void* self, uint64_t generation, qs_sophia_target* out, uint32_t max) {
	auto* that = static_cast<SophiaConnection*>(self);
	if (that->bar == nullptr || that->bar->backingWindow() == nullptr) return 0;

	// Only the newest two can still be on screen or on their way.
	that->sent.removeIf([generation](auto entry) { return entry.key() + 2 <= generation; });

	auto found = collectTargets(that->bar->backingWindow(), max);
	auto& places = that->sent[generation];
	auto count = 0U;

	// Sophia refuses a picture whose targets overlap, and Qt's items nest. The
	// item drawn on top keeps its whole rectangle; one beneath keeps what is
	// left of its own, as separate rectangles.
	QRegion covered;
	for (auto it = found.crbegin(); it != found.crend() && count < max; ++it) {
		const auto visible = QRegion(it->bounds) - covered;
		covered += it->bounds;
		for (const auto& part: visible) {
			if (count == max) break;
			out[count++] = {
			    .x = part.x(),
			    .y = part.y(),
			    .width = static_cast<uint32_t>(part.width()),
			    .height = static_cast<uint32_t>(part.height()),
			};
			places.append(QRectF(part).center());
		}
	}
	return count;
}

void SophiaConnection::click(void* self, uint64_t generation, uint32_t index) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto places = that->sent.value(generation);
	if (that->bar == nullptr || index >= places.size()) return;
	// Sophia says which rectangle and never where in it, so its centre.
	activateAt(that->bar->backingWindow(), places.at(index));
}

} // namespace qs::sophia
