#pragma once

#include <qimage.h>
#include <qobject.h>
#include <qsize.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>
#include <qtypes.h>

#include "../window/proxywindow.hpp"
#include "launcher.h"
#include "painter.hpp"

namespace qs::sophia {

///! The window of Sophia's application launcher.
/// Sophia shows it while its launcher is open, in the middle of the screen. It
/// takes the implicit size at the opening, at most 1024 pixels a side and half
/// of the screen, and keeps it until the launcher closes. It is drawn right
/// after each edit, so what an edit changes must not wait for an animation.
class SophiaLauncherWindow: public ProxyWindowBase {
	Q_OBJECT;

public:
	explicit SophiaLauncherWindow(QObject* parent = nullptr);

	ProxiedWindow* createQQuickWindow() override;
	// As for a panel: the old window goes with the old object's render control.
	ProxiedWindow* retrieveWindow(QObject* /*oldInstance*/) override { return nullptr; }
	void trySetWidth(qint32 implicitWidth) override;
	void trySetHeight(qint32 implicitHeight) override;

	// Draw changes that no edit made. Off, the window takes its own size again.
	void setOpened(bool opened);
	// Draw it now, at the size that Sophia gave. Null if it has not taken that
	// size yet; `frame` follows when it has.
	QImage draw(QSize granted);
	// The rows as last drawn.
	[[nodiscard]] qs_launcher_rows rows() const;

signals:
	void frame(const QImage& image);

private:
	WindowPainter painter {this};
	QSize grantedSize;
};

} // namespace qs::sophia
