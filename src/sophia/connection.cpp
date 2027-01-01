#include "connection.hpp"
#include <algorithm>
#include <array>
#include <csignal>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <qcoreapplication.h>
#include <qguiapplication.h>
#include <qimage.h>
#include <qlogging.h>
#include <qmath.h>
#include <qobject.h>
#include <qpoint.h>
#include <qqmlengine.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qregion.h>
#include <qscreen.h>
#include <qset.h>
#include <qsize.h>
#include <qsocketnotifier.h>
#include <qtenvironmentvariables.h>
#include <qtimer.h>
#include <qtypes.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../core/generation.hpp"
#include "../core/popupanchor.hpp"
#include "../window/panelinterface.hpp"
#include "../window/proxywindow.hpp"
#include "panel_window.hpp"
#include "popup_window.hpp"
#include "screen.hpp"
#include "services/client.hpp"
#include "services/pointer.hpp"
#include "services/workspaces.hpp"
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

constexpr auto BARS = std::array<uint32_t, 3> {QS_SOPHIA_BAR, QS_SOPHIA_BAR_2, QS_SOPHIA_BAR_3};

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

bool SophiaConnection::isLaunched() {
	// Session's launcher supplies this. Without it there is nothing to sign in to.
	return qEnvironmentVariableIsSet("SOPHIA_LAUNCH_AUTH_FD");
}

bool SophiaConnection::isLauncher() {
	// Session tells the bar how thick it is, and gives the launcher nothing.
	return isLaunched() && !qEnvironmentVariableIsSet("SOPHIA_SHELL_BAR_THICKNESS");
}

void SophiaConnection::prepare() {
	if (!isLaunched()) return;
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

	if (qs_sophia_each() == 0 || isLauncher()) return;
	// There is no screen, and so no panel, before Sophia says which outputs there are.
	SophiaScreen::hideOthers();
	QTimer::singleShot(0, self, [self] {
		if (self->start()) self->turn();
	});
}

void SophiaConnection::quit(int code) {
	this->failed = true;
	this->timer.stop();
	if (this->readable != nullptr) this->readable->setEnabled(false);
	if (this->writable != nullptr) this->writable->setEnabled(false);
	emit this->stopping();
	services::ServicesClient::instance()->stop();
	qs_sophia_stop();
	// Quickshell's own way out, as for its kill command.
	auto* generation = EngineGeneration::currentGeneration();
	if (code == 0 && generation != nullptr) generation->quit();
	else QCoreApplication::exit(code);
}

void SophiaConnection::offer(SophiaPanelWindow* panel) {
	if (this->failed || !isLaunched() || isLauncher()) return;
	if (panel != nullptr && !this->offered.contains(panel)) {
		this->offered.append(panel);
		QObject::connect(panel, &QObject::destroyed, this, [this] {
			this->offer(static_cast<SophiaPanelWindow*>(nullptr));
		});
	}
	this->chooseLater();
}

void SophiaConnection::chooseLater() {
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
	const auto each = qs_sophia_each() != 0;
	auto next = std::array<SophiaPanelWindow*, BARS.size()>();
	for (size_t i = 0; i < BARS.size(); i++) {
		const auto& s = this->surfaces.at(BARS.at(i));
		if (each ? s.screen == nullptr : i != 0) continue;
		auto fits = [&](SophiaPanelWindow* panel) {
			return qualifies(panel) && (!each || s.screen->shows(panel->backingWindow()));
		};
		if (fits(s.panel)) next.at(i) = s.panel;
		for (const auto& panel: this->offered) {
			if (next.at(i) == nullptr && fits(panel)) next.at(i) = panel;
		}
		for (const auto& panel: this->offered) {
			if (!panel->isVisibleDirect() || panel == next.at(i)) continue;
			if (each && !s.screen->shows(panel->backingWindow())) continue;
			// On a reload the new bar waits for the old engine's to go.
			if (!qualifies(panel) || qmlEngine(panel.data()) == qmlEngine(next.at(i))) {
				panel->warnNotShown();
			}
		}
	}

	// First those that leave, as a panel can go from one screen to another.
	auto changed = false;
	for (size_t i = 0; i < BARS.size(); i++) {
		auto& s = this->surfaces.at(BARS.at(i));
		if (next.at(i) != nullptr && next.at(i) == s.panel) continue;
		this->leave(BARS.at(i));
		if (next.at(i) != nullptr || !std::exchange(s.hasPanel, false)) continue;
		// The bar is hidden or gone: show nothing in its place, with no targets.
		s.picture = QImage();
		s.places.clear();
		qs_sophia_dirty(BARS.at(i));
		changed = true;
	}
	for (size_t i = 0; i < BARS.size(); i++) {
		const auto surface = BARS.at(i);
		auto& s = this->surfaces.at(surface);
		auto* panel = next.at(i);
		if (panel == nullptr || panel == s.panel) continue;
		s.panel = panel;
		s.hasPanel = true;
		changed = true;
		if (this->readable == nullptr && !this->start()) return;
		QObject::connect(panel, &SophiaPanelWindow::frame, this, [this, surface](const QImage& image) {
			this->onFrame(surface, image);
		});
		if (s.grant.isValid()) panel->setGrantedSize(this->grantedUnits(surface));
		panel->setShown(true);
	}
	if (!changed) return;
	// A popup may have been shown before its bar was chosen.
	this->offer(static_cast<SophiaPopupWindow*>(nullptr));
	this->turn();
}

void SophiaConnection::leave(uint32_t surface) {
	auto& panel = this->surfaces.at(surface).panel;
	if (panel != nullptr) {
		QObject::disconnect(panel, &SophiaPanelWindow::frame, this, nullptr);
		panel->setShown(false);
	}
	panel = nullptr;
}

qreal SophiaConnection::scaleOf(uint32_t surface) const {
	const auto bar = surface == QS_SOPHIA_POPOUT ? this->popupPlace.bar : surface;
	const auto* screen = this->surfaces.at(bar).screen;
	return screen == nullptr ? 1 : screen->pixelsPerUnit();
}

QSize SophiaConnection::grantedUnits(uint32_t surface) const {
	const auto size = QSizeF(this->surfaces.at(surface).grant) / this->scaleOf(surface);
	// An error of the division is not another unit.
	return {qCeil(size.width() - 0.001), qCeil(size.height() - 0.001)};
}

uint32_t SophiaConnection::barOf(const QObject* panel) const {
	for (const auto surface: BARS) {
		if (panel != nullptr && this->surfaces.at(surface).panel == panel) return surface;
	}
	return QS_SOPHIA_MOST_SURFACES;
}

void SophiaConnection::offer(SophiaPopupWindow* popup) {
	if (this->failed || !isLaunched() || isLauncher()) return;
	if (popup != nullptr && !popup->isVisibleDirect()) this->popups.removeAll(popup);
	else if (popup != nullptr && !this->popups.contains(popup)) this->popups.append(popup);
	if (this->arranging) return;
	// Later, when a popup that replaces another has been shown and laid out.
	this->arranging = true;
	QTimer::singleShot(0, this, &SophiaConnection::arrange);
}

// Where Wayland's rules would put it before keeping it on the output, which
// Sophia does itself.
struct qs_sophia_popout SophiaConnection::place(SophiaPopupWindow* popup) const {
	const auto size = QSize(popup->implicitWidth(), popup->implicitHeight());
	auto* anchor = popup->anchor();
	anchor->updateAnchor();
	const auto rect = anchor->windowRect();
	const auto edges = anchor->edges();
	const auto gravity = anchor->gravity();
	auto x = edges.testFlag(Edges::Left)  ? rect.x()
	       : edges.testFlag(Edges::Right) ? rect.x() + rect.width()
	                                      : rect.x() + rect.width() / 2;
	auto y = edges.testFlag(Edges::Top)    ? rect.y()
	       : edges.testFlag(Edges::Bottom) ? rect.y() + rect.height()
	                                       : rect.y() + rect.height() / 2;
	if (gravity.testFlag(Edges::Left)) x -= size.width();
	else if (!gravity.testFlag(Edges::Right)) x -= size.width() / 2;
	if (gravity.testFlag(Edges::Top)) y -= size.height();
	else if (!gravity.testFlag(Edges::Bottom)) y -= size.height() / 2;
	const auto bar = this->barOf(anchor->bindableProxyWindow().value());
	const auto gap = y - this->surfaces.at(bar).panel->height();
	auto pixels = [scale = this->scaleOf(bar)](int length) {
		return static_cast<uint32_t>(qRound(qMax(0, length) * scale));
	};

	return {
	    .id = 0,
	    .x = pixels(x),
	    .gap = pixels(gap),
	    .width = pixels(size.width()),
	    .height = pixels(size.height()),
	    .bar = bar,
	};
}

void SophiaConnection::arrange() {
	this->arranging = false;
	if (this->failed || this->readable == nullptr) return;

	this->popups.removeIf([](const auto& popup) { return popup == nullptr; });
	SophiaPopupWindow* next = nullptr;
	const auto noBar = std::ranges::all_of(this->surfaces, [](const auto& s) { return s.panel == nullptr; });
	const auto shown = this->popups;
	for (auto it = shown.crbegin(); it != shown.crend(); ++it) {
		// With no bar yet, or between two of them, a popup waits for the next.
		if (*it == nullptr || noBar) continue;
		auto* parent = (*it)->anchor()->bindableProxyWindow().value();
		if (this->barOf(parent) == QS_SOPHIA_MOST_SURFACES) {
			qWarning() << "Sophia shows a popup on the bar only, not" << it->data();
			(*it)->dismiss();
		} else if ((*it)->implicitWidth() <= 0 || (*it)->implicitHeight() <= 0) {
			// Its content is still to come, and its size with it.
			continue;
		} else if (next == nullptr) next = *it;
		else (*it)->dismiss();
	}

	struct qs_sophia_popout wanted = {};
	if (next != nullptr) wanted = this->place(next);
	// One that is gone leaves its id behind.
	if (next == nullptr ? this->popupId == 0
	                    : next == this->popup && wanted.x == this->popupPlace.x
	                          && wanted.gap == this->popupPlace.gap
	                          && wanted.width == this->popupPlace.width
	                          && wanted.height == this->popupPlace.height
	                          && wanted.bar == this->popupPlace.bar)
	{
		return;
	}

	if (next != this->popup) {
		if (this->popup != nullptr) {
			QObject::disconnect(this->popup, &SophiaPopupWindow::frame, this, nullptr);
		}
		if (next != nullptr) {
			QObject::connect(next, &SophiaPopupWindow::frame, this, [this](const QImage& image) {
				this->onFrame(QS_SOPHIA_POPOUT, image);
			});
		}
	}
	this->popup = next;
	this->popupPlace = wanted;
	this->surfaces[QS_SOPHIA_POPOUT] = {};

	if (next == nullptr) {
		this->popupId = 0;
		qs_sophia_popout(nullptr);
		this->turn();
		return;
	}

	this->popupId = this->nextPopupId++;
	wanted.id = this->popupId;
	qs_sophia_popout(&wanted);
	this->turn();
}

bool SophiaConnection::start() {
	const qs_sophia_host host = {
	    .self = this,
	    .outputs = &SophiaConnection::outputs,
	    .granted = &SophiaConnection::granted,
	    .closed = &SophiaConnection::closed,
	    .workspaces = &SophiaConnection::workspaces,
	    .paint = &SophiaConnection::paint,
	    .targets = &SophiaConnection::targets,
	    .click = &SophiaConnection::click,
	    .press = &SophiaConnection::press,
	    .drag = &SophiaConnection::drag,
	    .release = &SophiaConnection::release,
	    .steps = &SophiaConnection::steps,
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
		services::WorkspaceFeed::instance()->set({});
		this->quit(1);
		return;
	}

	services::PointerFeed::instance()->set(qs_sophia_pointer());
	this->writable->setEnabled((qs_sophia_events() & POLLOUT) != 0);
	this->timer.start(qs_sophia_timeout());
}

void SophiaConnection::onFrame(uint32_t surface, const QImage& image) {
	auto& s = this->surfaces.at(surface);
	// At a scale such as 1.5 whole units can come to a pixel more than the grant,
	// which paint() cuts off.
	if (!s.grant.isValid() || image.size() != this->grantedUnits(surface) * this->scaleOf(surface)) {
		// Before the grant, or before the window took its size, there is another to
		// come. One at another scale would never fit.
		if (s.grant.isValid() && image.devicePixelRatio() != this->scaleOf(surface)) {
			qWarning() << "A picture has another scale and cannot be shown:" << image.size();
		}
		return;
	}
	s.picture = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	this->collect(surface);
	qs_sophia_dirty(surface);
	this->turn();
}

void SophiaConnection::outputs(void* self, const qs_sophia_output* list, uint32_t count) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto gone = QList<SophiaScreen*>();
	for (const auto surface: BARS) {
		const auto* end = list + count; // NOLINT
		const auto* output = std::find_if(list, end, [surface](const auto& o) {
			return o.surface == surface;
		});
		auto& s = that->surfaces.at(surface);
		const auto binding = output == end ? 0 : output->binding;
		if (binding == s.binding) continue;
		if (s.screen != nullptr) gone.append(s.screen);
		that->leave(surface);
		s = {};
		s.binding = binding;
		if (binding == 0) continue;
		const auto size = QSize(static_cast<int>(output->width), static_cast<int>(output->height));
		s.screen = SophiaScreen::add(output->id, size, output->scale);
	}
	// A window without a screen of its own goes to the primary one, which is the first
	// that stays. The windows of one that goes are moved there too.
	for (const auto surface: BARS) {
		if (that->surfaces.at(surface).screen == nullptr) continue;
		that->surfaces.at(surface).screen->makePrimary();
		break;
	}
	for (auto* screen: gone) SophiaScreen::remove(screen);
	that->chooseLater();
	that->offer(static_cast<SophiaPopupWindow*>(nullptr));
}

void SophiaConnection::granted(void* self, uint32_t surface, uint32_t width, uint32_t height) {
	auto* that = static_cast<SophiaConnection*>(self);
	const auto grant = QSize(static_cast<int>(width), static_cast<int>(height));
	that->surfaces.at(surface).grant = grant;
	if (surface == QS_SOPHIA_POPOUT) {
		if (that->popup != nullptr) that->popup->setGrantedSize(that->grantedUnits(surface));
		return;
	}
	auto& panel = that->surfaces.at(surface).panel;
	if (panel == nullptr) return;
	panel->setGrantedSize(that->grantedUnits(surface));
	panel->resend();
}

void SophiaConnection::closed(void* self, uint64_t id) {
	auto* that = static_cast<SophiaConnection*>(self);
	if (id != that->popupId) return;
	// Forget it first: it may be shown again at once, and is then a new one.
	auto* popup = that->popup.data();
	that->popup = nullptr;
	that->popupId = 0;
	that->surfaces[QS_SOPHIA_POPOUT] = {};
	if (popup == nullptr) return;
	QObject::disconnect(popup, &SophiaPopupWindow::frame, that, nullptr);
	popup->dismiss();
}

void SophiaConnection::workspaces(void* self, const qs_sophia_workspace* list, uint32_t count) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto next = QList<services::SophiaWorkspace>();
	for (uint32_t i = 0; i < count; i++) {
		const auto& from = list[i]; // NOLINT
		auto to = services::SophiaWorkspace();
		to.name = QString::fromUtf8(from.name, from.name_bytes);
		to.active = (from.state & QS_SOPHIA_ACTIVE) != 0;
		to.occupied = (from.state & QS_SOPHIA_OCCUPIED) != 0;
		to.urgent = (from.state & QS_SOPHIA_URGENT) != 0;
		to.id = from.id;
		to.action = from.action;
		to.screen = qs_sophia_each() != 0 ? SophiaScreen::nameOf(from.output)
		                                  : QGuiApplication::primaryScreen()->name();
		next.append(to);
	}
	// The targets carry the ids, which can change where the picture does not.
	if (!services::WorkspaceFeed::instance()->set(next)) return;
	for (const auto& s: that->surfaces) {
		if (s.panel != nullptr) s.panel->resend();
	}
}

void SophiaConnection::paint(
    void* self,
    uint32_t surface,
    uint8_t* pixels,
    uint32_t width,
    uint32_t height
) {
	auto& s = static_cast<SophiaConnection*>(self)->surfaces.at(surface);
	const auto& picture = s.picture;
	const auto row = static_cast<size_t>(width) * 4;
	s.painted = s.places;

	// Premultiplied ARGB32 is BGRA in memory on a little-endian machine, which
	// is what Sophia takes. A picture of another size is cut or padded: the
	// window draws again at the granted size.
	std::memset(pixels, 0, row * height);
	if (picture.isNull()) return;

	const auto rows = qMin(static_cast<int>(height), picture.height());
	const auto bytes = qMin(row, static_cast<size_t>(picture.width()) * 4);
	for (auto y = 0; y < rows; y++) {
		std::memcpy(pixels + row * static_cast<size_t>(y), picture.constScanLine(y), bytes);
	}
}

QQuickWindow* SophiaConnection::window(uint32_t surface) const {
	if (surface == QS_SOPHIA_POPOUT) return this->popup ? this->popup->backingWindow() : nullptr;
	const auto& panel = this->surfaces.at(surface).panel;
	return panel ? panel->backingWindow() : nullptr;
}

void SophiaConnection::collect(uint32_t surface) {
	auto& places = this->surfaces.at(surface).places;
	places.clear();
	auto* window = this->window(surface);
	if (window == nullptr) return;

	// Sophia refuses a picture whose targets overlap, and Qt's items nest. The
	// item drawn on top keeps its whole rectangle; one beneath keeps what is
	// left of its own, as separate rectangles.
	auto found = collectTargets(window);
	const auto scale = this->scaleOf(surface);
	for (auto& target: found) {
		const auto& b = target.bounds;
		target.bounds =
		    QRectF(b.x() * scale, b.y() * scale, b.width() * scale, b.height() * scale).toAlignedRect()
		    & QRect({}, this->surfaces.at(surface).grant);
	}
	QRegion covered;
	QSet<std::pair<quint64, quint64>> workspaces;
	for (auto it = found.crbegin(); it != found.crend(); ++it) {
		const auto visible = QRegion(it->bounds) - covered;
		covered += it->bounds;
		if (it->action != 0) {
			// Sophia takes a workspace once in a picture.
			if (visible.isEmpty() || workspaces.contains({it->workspace, it->action})) continue;
			workspaces.insert({it->workspace, it->action});
			const auto rect = *visible.begin();
			places.append({
			    .target = {
			        .surface = surface,
			        .id = it->workspace,
			        .x = rect.x(),
			        .y = rect.y(),
			        .width = static_cast<uint32_t>(rect.width()),
			        .height = static_cast<uint32_t>(rect.height()),
			        .action = it->action,
			        .pointer = 0,
			    },
			    .item = it->item,
			});
			continue;
		}
		if (it->pointer != 0) {
			// Sophia tells the place in the rectangle, so it is one.
			if (visible.isEmpty()) continue;
			const auto rect = *visible.begin();
			places.append({
			    .target = {
			        .surface = surface,
			        .id = this->idFor(it->item, 0),
			        .x = rect.x(),
			        .y = rect.y(),
			        .width = static_cast<uint32_t>(rect.width()),
			        .height = static_cast<uint32_t>(rect.height()),
			        .action = 0,
			        .pointer = it->pointer,
			    },
			    .item = it->item,
			});
			continue;
		}
		auto part = 0;
		for (const auto& rect: visible) {
			places.append({
			    .target = {
			        .surface = surface,
			        .id = this->idFor(it->item, part++),
			        .x = rect.x(),
			        .y = rect.y(),
			        .width = static_cast<uint32_t>(rect.width()),
			        .height = static_cast<uint32_t>(rect.height()),
			        .action = 0,
			        .pointer = 0,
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
    uint32_t bar,
    uint64_t generation,
    uint64_t shown,
    int popout,
    qs_sophia_target* out,
    uint32_t max
) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto& sent = that->surfaces.at(bar).sent;
	// One picture is on its way at a time, so only the shown one still counts.
	sent.removeIf([shown](auto entry) { return entry.key() != shown; });
	// The popout's come first, so that the bar's cannot crowd them out.
	auto places = QList<Place>();
	if (popout != 0) places = that->surfaces[QS_SOPHIA_POPOUT].painted;
	places += that->surfaces.at(bar).painted;
	if (places.size() > max) {
		static auto warned = false; // NOLINT
		if (!std::exchange(warned, true)) {
			qWarning() << "Sophia takes" << max << "click targets at once. Some of" << places.size()
			           << "on the bar and its popup get no clicks.";
		}
		places.resize(max);
	}
	for (qsizetype i = 0; i < places.size(); i++) out[i] = places.at(i).target;
	sent.insert(generation, places);
	return static_cast<uint32_t>(places.size());
}

const QList<SophiaConnection::Place>* SophiaConnection::frame(quint64 generation) const {
	for (const auto& s: this->surfaces) {
		const auto it = s.sent.constFind(generation);
		if (it != s.sent.cend()) return &*it;
	}
	return nullptr;
}

void SophiaConnection::click(void* self, uint64_t generation, uint64_t id) {
	auto* that = static_cast<SophiaConnection*>(self);

	const auto* frame = that->frame(generation);
	if (frame == nullptr) return;
	// A copy, because the click can change anything.
	for (const auto& place: QList(*frame)) {
		if (place.target.id != id || place.target.action != 0) continue;
		auto* window = that->window(place.target.surface);
		if (window == nullptr) return;
		// Sophia says which rectangle and never where in it, so its centre.
		const auto& t = place.target;
		const auto rect = QRect(t.x, t.y, static_cast<int>(t.width), static_cast<int>(t.height));
		// The scene may have moved on since that picture. Only the item that was
		// clicked may get the click.
		const auto now = collectTargets(window);
		const auto at =
		    (QPointF(rect.center()) + QPointF(0.5, 0.5)) / that->scaleOf(place.target.surface);
		for (auto it = now.crbegin(); it != now.crend(); ++it) {
			if (!QRectF(it->bounds).contains(at)) continue;
			if (it->item == place.item) activateAt(window, at);
			return;
		}
		return;
	}
}

const SophiaConnection::Place*
SophiaConnection::pointerPlace(uint64_t generation, uint64_t id) const {
	const auto* sent = this->frame(generation);
	if (sent == nullptr) return nullptr;
	auto it = std::ranges::find_if(*sent, [id](const Place& place) {
		return place.target.id == id && place.target.pointer != 0;
	});
	return it == sent->cend() ? nullptr : &*it;
}

void SophiaConnection::press(void* self, uint64_t generation, uint64_t id) {
	auto* that = static_cast<SophiaConnection*>(self);
	const auto* place = that->pointerPlace(generation, id);
	that->held = place == nullptr ? Place() : *place;
	if (auto* area = qobject_cast<services::SophiaPointerArea*>(that->held.item)) area->hold(true);
}

void SophiaConnection::drag(void* self, double x, double y) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto* area = qobject_cast<services::SophiaPointerArea*>(that->held.item);
	if (area == nullptr || area->width() <= 0 || area->height() <= 0) return;

	// The rectangle can be a part of the area.
	const auto& t = that->held.target;
	const auto at =
	    area->mapFromScene(QPointF(t.x + x * t.width, t.y + y * t.height) / that->scaleOf(t.surface));
	emit area->moved(
	    (t.pointer & QS_SOPHIA_DRAG_X) == 0 ? 0 : qBound(0.0, at.x() / area->width(), 1.0),
	    (t.pointer & QS_SOPHIA_DRAG_Y) == 0 ? 0 : qBound(0.0, at.y() / area->height(), 1.0)
	);
}

void SophiaConnection::release(void* self, int cancelled) {
	auto* that = static_cast<SophiaConnection*>(self);
	auto* area = qobject_cast<services::SophiaPointerArea*>(that->held.item);
	that->held = {};
	if (area == nullptr) return;
	area->hold(false);
	emit area->released(cancelled != 0);
}

void SophiaConnection::steps(
    void* self,
    uint64_t generation,
    uint64_t id,
    int vertical,
    int horizontal
) {
	const auto* place = static_cast<SophiaConnection*>(self)->pointerPlace(generation, id);
	if (place == nullptr) return;
	auto* area = qobject_cast<services::SophiaPointerArea*>(place->item);
	if (area != nullptr) emit area->stepped(vertical, horizontal);
}

} // namespace qs::sophia
