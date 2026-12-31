#pragma once

#include <qlist.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qtypes.h>

namespace qs::sophia {

// One clickable item of a window. Sophia reports that a target was activated
// and never where, so each target is a whole item.
struct Target {
	QQuickItem* item = nullptr;
	// In window coordinates, clipped to the window and to clipping ancestors.
	QRect bounds;
	// For a SophiaWorkspaceArea, what Sophia knows the workspace by.
	quint64 workspace = 0;
	quint64 action = 0;
	// For a SophiaPointerArea, what it follows, as in session.h.
	quint32 pointer = 0;
};

// Visible, enabled items that accept a mouse button, in drawing order: a later
// entry is drawn above an earlier one. Entries may cover each other. The areas
// for workspaces and the pointer come last: shells lay press handlers over whole widgets.
[[nodiscard]] QList<Target> collectTargets(QQuickWindow* window);

// Deliver a left click at the centre of the item, as an activation.
void activate(QQuickWindow* window, QQuickItem* item);
// The same at a point of the window.
void activateAt(QQuickWindow* window, QPointF pos);

} // namespace qs::sophia
