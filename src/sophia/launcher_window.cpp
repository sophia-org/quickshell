#include "launcher_window.hpp"
#include <algorithm>
#include <tuple>

#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qpoint.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qsize.h>
#include <qtypes.h>

#include "../window/proxywindow.hpp"
#include "launcher.h"
#include "launcher_connection.hpp"
#include "painter.hpp"
#include "services/launcher.hpp"

namespace qs::sophia {

namespace {

struct Found {
	QRect bounds;
	int slot = 0;
	bool selected = false;
};

void collect(QQuickItem* item, QRect clip, QList<Found>& out) {
	if (!item->isVisible()) return;

	if (const auto* row = qobject_cast<const services::SophiaLauncherRow*>(item)) {
		const auto rect = item->mapRectToScene(item->boundingRect());
		// Rows that touch must not overlap, so each edge is rounded by itself.
		const auto bounds = QRect(
		                        QPoint(qRound(rect.left()), qRound(rect.top())),
		                        QPoint(qRound(rect.right()) - 1, qRound(rect.bottom()) - 1)
		                    )
		                  & clip;
		if (!bounds.isEmpty()) out.append({bounds, row->slot, row->selected});
	}

	if (item->clip()) clip &= item->mapRectToScene(item->clipRect()).toAlignedRect();
	if (clip.isEmpty()) return;
	for (auto* child: item->childItems()) collect(child, clip, out);
}

} // namespace

SophiaLauncherWindow::SophiaLauncherWindow(QObject* parent): ProxyWindowBase(parent) {
	this->painter.setEnabled(false);
	QObject::connect(&this->painter, &WindowPainter::frame, this, &SophiaLauncherWindow::frame);
	QObject::connect(this, &ProxyWindowBase::backerVisibilityChanged, this, [this] {
		LauncherConnection::instance()->offer(this);
	});
}

ProxiedWindow* SophiaLauncherWindow::createQQuickWindow() {
	return new ProxiedWindow(this, &this->painter.control);
}

void SophiaLauncherWindow::trySetWidth(qint32 implicitWidth) {
	if (!this->grantedSize.isValid()) this->ProxyWindowBase::trySetWidth(implicitWidth);
}

void SophiaLauncherWindow::trySetHeight(qint32 implicitHeight) {
	if (!this->grantedSize.isValid()) this->ProxyWindowBase::trySetHeight(implicitHeight);
}

void SophiaLauncherWindow::setOpened(bool opened) {
	this->painter.setEnabled(opened);
	this->grantedSize = QSize();
	if (opened || this->window == nullptr) return;
	this->trySetWidth(this->implicitWidth());
	this->trySetHeight(this->implicitHeight());
}

QImage SophiaLauncherWindow::draw(QSize granted) {
	if (!this->isVisibleDirect()) return {};
	this->grantedSize = granted;
	if (this->window->size() != granted) this->window->resize(granted);
	auto image = this->window->grabWindow();
	return image.size() == granted ? image : QImage();
}

qs_launcher_rows SophiaLauncherWindow::rows() const {
	auto found = QList<Found>();
	if (this->window != nullptr) {
		collect(this->window->contentItem(), QRect(QPoint(0, 0), this->window->size()), found);
	}
	std::ranges::stable_sort(found, {}, [](const Found& row) {
		return std::tuple(row.bounds.y(), row.bounds.x());
	});

	// Sophia refuses the whole picture for one row that breaks its rules.
	const auto& applications = services::LauncherFeed::instance()->applications;
	auto out = qs_launcher_rows();
	auto taken = QList<Found>();
	for (const auto& row: found) {
		if (taken.size() == QS_LAUNCHER_ROWS) break;
		const auto available = std::ranges::any_of(applications, [&](const auto& application) {
			return application.slot == row.slot && application.available;
		});
		const auto clashes = std::ranges::any_of(taken, [&](const Found& other) {
			return other.slot == row.slot || other.bounds.intersects(row.bounds);
		});
		if (!available || clashes) continue;
		taken.append(row);
		if (row.selected && out.selected == 0) out.selected = static_cast<uint16_t>(row.slot);
	}
	if (out.selected == 0) return out;

	for (const auto& row: taken) {
		out.row[out.count++] = { // NOLINT: at most QS_LAUNCHER_ROWS were taken
		    .slot = static_cast<uint16_t>(row.slot),
		    .x = row.bounds.x(),
		    .y = row.bounds.y(),
		    .width = static_cast<uint32_t>(row.bounds.width()),
		    .height = static_cast<uint32_t>(row.bounds.height()),
		};
	}
	return out;
}

} // namespace qs::sophia
