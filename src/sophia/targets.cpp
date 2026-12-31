#include "targets.hpp"
#include <algorithm>

#include <qcoreapplication.h>
#include <qevent.h>
#include <qlist.h>
#include <qnamespace.h>
#include <qpoint.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>

#include "services/pointer.hpp"
#include "services/workspaces.hpp"

namespace qs::sophia {

namespace {

void collect(QQuickItem* item, QRect clip, QList<Target>& out) {
	if (!item->isVisible() || !item->isEnabled()) return;

	// MouseArea has an `enabled` of its own that does not disable the item.
	auto enabled = item->property("enabled").toBool();

	const auto* area = qobject_cast<const services::SophiaWorkspaceArea*>(item);
	if (area != nullptr && area->workspace.id != 0 && area->workspace.action != 0) {
		auto bounds = item->mapRectToScene(item->boundingRect()).toAlignedRect() & clip;
		if (!bounds.isEmpty()) {
			out.append({
			    .item = item,
			    .bounds = bounds,
			    .workspace = area->workspace.id,
			    .action = area->workspace.action,
			});
		}
	} else if (const auto* pointer = qobject_cast<const services::SophiaPointerArea*>(item)) {
		auto bounds = item->mapRectToScene(item->boundingRect()).toAlignedRect() & clip;
		if (!bounds.isEmpty() && pointer->available()) {
			out.append({.item = item, .bounds = bounds, .pointer = pointer->follows()});
		}
	} else if (enabled && item->acceptedMouseButtons() != Qt::NoButton) {
		auto bounds = item->mapRectToScene(item->boundingRect()).toAlignedRect() & clip;
		if (!bounds.isEmpty()) out.append({.item = item, .bounds = bounds});
	}

	if (item->clip()) clip &= item->mapRectToScene(item->clipRect()).toAlignedRect();
	if (clip.isEmpty()) return;

	auto children = item->childItems();
	std::ranges::stable_sort(children, {}, &QQuickItem::z);
	for (auto* child: children) collect(child, clip, out);
}

void sendButton(QQuickWindow* window, QEvent::Type type, QPointF pos, Qt::MouseButtons held) {
	auto event =
	    QMouseEvent(type, pos, window->mapToGlobal(pos), Qt::LeftButton, held, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &event);
}

} // namespace

QList<Target> collectTargets(QQuickWindow* window) {
	auto out = QList<Target>();
	collect(window->contentItem(), QRect(QPoint(0, 0), window->size()), out);
	std::ranges::stable_partition(out, [](const auto& target) {
		return target.action == 0 && target.pointer == 0;
	});
	return out;
}

void activate(QQuickWindow* window, QQuickItem* item) {
	activateAt(window, item->mapToScene(item->boundingRect().center()));
}

void activateAt(QQuickWindow* window, QPointF pos) {
	sendButton(window, QEvent::MouseButtonPress, pos, Qt::LeftButton);
	sendButton(window, QEvent::MouseButtonRelease, pos, Qt::NoButton);
}

} // namespace qs::sophia
