#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qquickitem.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace qs::sophia::services {

// What a target may follow in the bar's session, as in session.h.
class PointerFeed: public QObject {
	Q_OBJECT;

public:
	static PointerFeed* instance();
	void set(quint32 next);

	quint32 allowed = 0;

signals:
	void changed();
};

///! A part of the bar or its popup that can be dragged on and scrolled over.
/// Sophia tells where in the area a drag is, and nothing about the pointer
/// elsewhere. The area takes every press on it, so no item under or above it is
/// clicked there. Where @@available is false it does nothing, and a row of
/// MouseAreas can take its place.
class SophiaPointerArea: public QQuickItem {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(bool dragX MEMBER dragX NOTIFY availableChanged);
	Q_PROPERTY(bool dragY MEMBER dragY NOTIFY availableChanged);
	Q_PROPERTY(bool stepsVertical MEMBER stepsVertical NOTIFY availableChanged);
	Q_PROPERTY(bool stepsHorizontal MEMBER stepsHorizontal NOTIFY availableChanged);
	/// If Sophia allows all that is asked for above, and something is.
	Q_PROPERTY(bool available READ available NOTIFY availableChanged);
	Q_PROPERTY(bool pressed READ pressed NOTIFY pressedChanged);

public:
	explicit SophiaPointerArea(QQuickItem* parent = nullptr);

	[[nodiscard]] bool available() const;
	[[nodiscard]] bool pressed() const { return this->held; }
	[[nodiscard]] quint32 follows() const;
	void hold(bool held);

signals:
	void availableChanged();
	void pressedChanged();
	/// Where the drag is, from 0 to 1 of the width and the height. It is 0 on an
	/// axis that is not dragged.
	void moved(qreal x, qreal y);
	/// The drag is over. It was cancelled if Sophia ended it, as at a lock.
	void released(bool cancelled);
	/// The wheel turned by whole steps. Down and right are positive.
	void stepped(int vertical, int horizontal);

private:
	bool dragX = false;
	bool dragY = false;
	bool stepsVertical = false;
	bool stepsHorizontal = false;
	bool held = false;
};

} // namespace qs::sophia::services
