#include "pointer.hpp"

#include <qobject.h>
#include <qquickitem.h>
#include <qtypes.h>

#include "../session.h"

namespace qs::sophia::services {

PointerFeed* PointerFeed::instance() {
	static auto* instance = new PointerFeed(); // NOLINT: lives as long as the process
	return instance;
}

void PointerFeed::set(quint32 next) {
	if (next == this->allowed) return;
	this->allowed = next;
	emit this->changed();
}

SophiaPointerArea::SophiaPointerArea(QQuickItem* parent): QQuickItem(parent) {
	QObject::connect(
	    PointerFeed::instance(),
	    &PointerFeed::changed,
	    this,
	    &SophiaPointerArea::availableChanged
	);
}

quint32 SophiaPointerArea::follows() const {
	return (this->dragX ? QS_SOPHIA_DRAG_X : 0U) | (this->dragY ? QS_SOPHIA_DRAG_Y : 0U)
	     | (this->stepsVertical ? QS_SOPHIA_STEPS_VERTICAL : 0U)
	     | (this->stepsHorizontal ? QS_SOPHIA_STEPS_HORIZONTAL : 0U);
}

bool SophiaPointerArea::available() const {
	const auto wanted = this->follows();
	return wanted != 0 && (wanted & ~PointerFeed::instance()->allowed) == 0;
}

void SophiaPointerArea::hold(bool held) {
	if (held == this->held) return;
	this->held = held;
	emit this->pressedChanged();
}

} // namespace qs::sophia::services
