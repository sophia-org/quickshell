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

namespace qs::sophia {

namespace {

void collect(QQuickItem* item, const QRect& windowRect, qsizetype max, QList<Target>& out) {
	if (!item->isVisible() || !item->isEnabled()) return;

	// MouseArea has an `enabled` of its own that does not disable the item.
	auto enabled = item->property("enabled").toBool();

	if (enabled && item->acceptedMouseButtons() != Qt::NoButton && out.size() < max) {
		auto bounds = item->mapRectToScene(item->boundingRect()).toAlignedRect() & windowRect;
		if (!bounds.isEmpty()) out.append({.item = item, .bounds = bounds});
	}

	auto children = item->childItems();
	std::ranges::stable_sort(children, {}, &QQuickItem::z);
	for (auto* child: children) collect(child, windowRect, max, out);
}

void sendButton(QQuickWindow* window, QEvent::Type type, QPointF pos, Qt::MouseButtons held) {
	auto event =
	    QMouseEvent(type, pos, window->mapToGlobal(pos), Qt::LeftButton, held, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &event);
}

} // namespace

QList<Target> collectTargets(QQuickWindow* window, qsizetype max) {
	auto out = QList<Target>();
	collect(window->contentItem(), QRect(QPoint(0, 0), window->size()), max, out);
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
