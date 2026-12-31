#include "connection.hpp"
#include <csignal>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <qcoreapplication.h>
#include <qimage.h>
#include <qlogging.h>
#include <qobject.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qregion.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qtenvironmentvariables.h>
#include <qtimer.h>
#include <qtypes.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../core/generation.hpp"
#include "../window/panelinterface.hpp"
#include "panel_window.hpp"
#include "services/client.hpp"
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

namespace {

// In Sophia's sandbox the bar is process 1, and Session signs in no other
// process. Process 1 adopts what detached and stopped commands leave behind,
// and each counts as a task until it is collected.
void collectOrphans(QObject* parent) {
	if (getpid() != 1) return;
	auto* timer = new QTimer(parent);
	timer->setInterval(1000);
	QObject::connect(timer, &QTimer::timeout, timer, [timer, last = pid_t(0), seen = 0]() mutable {
		siginfo_t info = {};
		(void) waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT);
		seen = info.si_pid != 0 && info.si_pid == last ? seen + 1 : 1;
		last = info.si_pid;
		// QProcess collects its own within two turns of the event loop: one for
		// its start and one for its end. A timer runs once in a turn, so a child
		// seen three times belongs to nobody.
		// shortcut: Quickshell's PAM service waits for its child itself; collect
		// by process id when a Sophia component uses it.
		if (last != 0 && seen == 3) {
			(void) waitpid(last, nullptr, WNOHANG);
			last = 0;
			seen = 0;
			timer->start(0);
			return;
		}
		timer->start(last != 0 ? 20 : 1000);
	});
	timer->start();
}

} // namespace

void SophiaConnection::prepare() {
	// Session's launcher supplies this. Without it there is nothing to sign in to.
	if (!qEnvironmentVariableIsSet("SOPHIA_LAUNCH_AUTH_FD")) return;
	qs_sophia_private();
	collectOrphans(instance());

	// Session asks a component to stop with SIGTERM and expects a clean exit.
	static int stopPipe[2] = {-1, -1}; // NOLINT
	if (stopPipe[0] != -1 || pipe2(stopPipe, O_CLOEXEC | O_NONBLOCK) != 0) return;
	struct sigaction action = {};
	action.sa_handler = [](int) {
		const char byte = 0;
		qs_sophia_interrupt();
		(void) write(stopPipe[1], &byte, 1);
	};
	sigaction(SIGTERM, &action, nullptr);
	auto* self = instance();
	auto* stopping = new QSocketNotifier(stopPipe[0], QSocketNotifier::Read, self);
	QObject::connect(stopping, &QSocketNotifier::activated, self, [self, stopping] {
		stopping->setEnabled(false);
		self->quit(0);
	});
}

void SophiaConnection::quit(int code) {
	this->failed = true;
	this->timer.stop();
	if (this->readable != nullptr) this->readable->setEnabled(false);
	if (this->writable != nullptr) this->writable->setEnabled(false);
	services::ServicesClient::instance()->stop();
	qs_sophia_stop();
	// Quickshell's own way out, as for its kill command.
	auto* generation = EngineGeneration::currentGeneration();
	if (code == 0 && generation != nullptr) generation->quit();
	else QCoreApplication::exit(code);
}

void SophiaConnection::offer(SophiaPanelWindow* panel) {
	if (this->failed || !qEnvironmentVariableIsSet("SOPHIA_LAUNCH_AUTH_FD")) return;
	if (!this->offered.contains(panel)) {
		this->offered.append(panel);
		QObject::connect(panel, &QObject::destroyed, this, [this] { this->offer(nullptr); });
	}
	if (this->choosing) return;
	// Later, because the first offer comes before the event loop runs, when
	// exit() has no effect, and because a reload swaps panels in one go.
	this->choosing = true;
	QTimer::singleShot(0, this, &SophiaConnection::choose);
}

void SophiaConnection::choose() {
	this->choosing = false;
	if (this->failed) return;

	auto qualifies = [](SophiaPanelWindow* panel) {
		if (panel == nullptr || panel->backingWindow() == nullptr || !panel->isVisibleDirect()) {
			return false;
		}
		// The bar is a strip along the top: anchored there and to both sides. A
		// panel over the whole output is not one.
		auto anchors = panel->anchors();
		return panel->exclusionMode() != ExclusionMode::Ignore && anchors.mTop && anchors.mLeft
		    && anchors.mRight && !anchors.mBottom;
	};

	this->offered.removeIf([](const auto& panel) { return panel == nullptr; });
	if (qualifies(this->bar)) return;

	SophiaPanelWindow* next = nullptr;
	for (const auto& panel: this->offered) {
		if (qualifies(panel)) {
			next = panel;
			break;
		}
	}

	if (this->bar != nullptr) {
		QObject::disconnect(this->bar, &SophiaPanelWindow::frame, this, nullptr);
	}
	this->bar = next;

	if (next == nullptr) {
		// The bar is hidden or gone: show nothing in its place, with no targets.
		if (!this->hasBar) return;
		this->hasBar = false;
		this->picture = QImage();
		this->painted.clear();
		qs_sophia_dirty();
		this->turn();
		return;
	}

	this->hasBar = true;
	if (this->readable == nullptr && !this->start()) return;
	QObject::connect(next, &SophiaPanelWindow::frame, this, &SophiaConnection::onFrame);
	if (this->grant.isValid()) next->setGrantedSize(this->grant);
	next->resend();
	this->turn();
}

bool SophiaConnection::start() {
	const qs_sophia_host host = {
	    .self = this,
	    .granted = &SophiaConnection::granted,
	    .paint = &SophiaConnection::paint,
	    .targets = &SophiaConnection::targets,
	    .click = &SophiaConnection::click,
	};

	auto fd = qs_sophia_start(&host);
	if (fd < 0) {
		if (qs_sophia_interrupted() != 0) {
			this->quit(0);
			return false;
		}
		qCritical() << "Could not sign in to Sophia as the bar.";
		this->quit(1);
		return false;
	}

	// Session supplies this when the bar may read host services.
	const auto path = qEnvironmentVariable("SOPHIA_SERVICE_9P_SOCKET");
	if (!path.isEmpty()) {
		services::ServicesClient::instance()->start(path, qs_sophia_login());
	}

	this->readable = new QSocketNotifier(fd, QSocketNotifier::Read, this);
	this->writable = new QSocketNotifier(fd, QSocketNotifier::Write, this);
	QObject::connect(this->readable, &QSocketNotifier::activated, this, &SophiaConnection::turn);
	QObject::connect(this->writable, &QSocketNotifier::activated, this, &SophiaConnection::turn);
	return true;
}

void SophiaConnection::turn() {
	if (this->failed) return;

	if (qs_sophia_turn() != 0) {
		// Session restarts a component that exits.
		qCritical() << "The Sophia session ended.";
		this->quit(1);
		return;
	}

	this->writable->setEnabled((qs_sophia_events() & POLLOUT) != 0);
	this->timer.start(qs_sophia_timeout());
}

void SophiaConnection::onFrame(const QImage& image) {
	if (image.size() != this->grant) {
		// Before the grant, or before the panel took its size, there is another to
		// come. A scaled picture would never fit.
		if (this->grant.isValid() && image.devicePixelRatio() != 1) {
			qWarning() << "The bar's picture is scaled and cannot be shown:" << image.size();
		}
		return;
	}
	this->picture = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	this->collect();
	qs_sophia_dirty();
	this->turn();
}

void SophiaConnection::granted(void* self, uint32_t width, uint32_t height) {
	auto* that = static_cast<SophiaConnection*>(self);
	that->grant = QSize(static_cast<int>(width), static_cast<int>(height));
	if (that->bar == nullptr) return;
	that->bar->setGrantedSize(that->grant);
	that->bar->resend();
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

void SophiaConnection::collect() {
	this->painted.clear();
	if (this->bar == nullptr || this->bar->backingWindow() == nullptr) return;

	// Sophia refuses a picture whose targets overlap, and Qt's items nest. The
	// item drawn on top keeps its whole rectangle; one beneath keeps what is
	// left of its own, as separate rectangles.
	const auto found = collectTargets(this->bar->backingWindow());
	QRegion covered;
	for (auto it = found.crbegin(); it != found.crend(); ++it) {
		const auto visible = QRegion(it->bounds) - covered;
		covered += it->bounds;
		auto part = 0;
		for (const auto& rect: visible) {
			this->painted.append({
			    .target = {
			        .id = this->idFor(it->item, part++),
			        .x = rect.x(),
			        .y = rect.y(),
			        .width = static_cast<uint32_t>(rect.width()),
			        .height = static_cast<uint32_t>(rect.height()),
			    },
			    .item = it->item,
			});
		}
	}
}

quint64 SophiaConnection::idFor(QQuickItem* item, qsizetype part) {
	if (!this->ids.contains(item)) {
		QObject::connect(item, &QObject::destroyed, this, [this](QObject* gone) {
			this->ids.remove(gone);
		});
	}
	auto& parts = this->ids[item];
	while (parts.size() <= part) parts.append(this->nextId++);
	return parts.at(part);
}

uint32_t SophiaConnection::targets(
    void* self,
    uint64_t generation,
    uint64_t shown,
    qs_sophia_target* out,
    uint32_t max
) {
	auto* that = static_cast<SophiaConnection*>(self);
	// One picture is on its way at a time, so only the shown one still counts.
	that->sent.removeIf([shown](auto entry) { return entry.key() != shown; });
	auto places = that->painted.first(qMin(that->painted.size(), static_cast<qsizetype>(max)));
	for (qsizetype i = 0; i < places.size(); i++) out[i] = places.at(i).target;
	that->sent.insert(generation, places);
	return static_cast<uint32_t>(places.size());
}

void SophiaConnection::click(void* self, uint64_t generation, uint64_t id) {
	auto* that = static_cast<SophiaConnection*>(self);
	if (that->bar == nullptr || that->bar->backingWindow() == nullptr) return;
	auto* window = that->bar->backingWindow();

	for (const auto& place: that->sent.value(generation)) {
		if (place.target.id != id) continue;
		// Sophia says which rectangle and never where in it, so its centre.
		const auto& t = place.target;
		const auto rect = QRect(t.x, t.y, static_cast<int>(t.width), static_cast<int>(t.height));
		// The scene may have moved on since that picture. Only the item that was
		// clicked may get the click.
		const auto now = collectTargets(window);
		for (auto it = now.crbegin(); it != now.crend(); ++it) {
			if (!it->bounds.contains(rect.center())) continue;
			if (it->item == place.item) activateAt(window, QPointF(rect.center()) + QPointF(0.5, 0.5));
			return;
		}
		return;
	}
}

} // namespace qs::sophia
