#pragma once

#include <qlist.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>

namespace qs::sophia {

// One clickable item of a window. Sophia reports that a target was activated
// and never where, so each target is a whole item.
struct Target {
	QQuickItem* item = nullptr;
	// In window coordinates, clipped to the window.
	QRect bounds;
};

// Visible, enabled items that accept a mouse button, in drawing order: a later
// entry is drawn above an earlier one. Stops at `max`.
// shortcut: ignores clipping by ancestors and items covered by others;
// upgrade when a real shell shows a wrong target.
[[nodiscard]] QList<Target> collectTargets(QQuickWindow* window, qsizetype max);

// Deliver a left click at the centre of the item, as an activation.
void activate(QQuickWindow* window, QQuickItem* item);
// The same at a point of the window.
void activateAt(QQuickWindow* window, QPointF pos);

} // namespace qs::sophia
