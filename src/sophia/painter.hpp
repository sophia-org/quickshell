#pragma once

#include <qimage.h>
#include <qobject.h>
#include <qquickrendercontrol.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>

#include "../window/proxywindow.hpp"

namespace qs::sophia {

// Draws a window that is never shown natively into an image whenever its scene
// changes. The window must be made with `control`.
class WindowPainter: public QObject {
	Q_OBJECT;

public:
	explicit WindowPainter(ProxyWindowBase* window);

	// Off for a window that is shown nowhere: a picture costs memory.
	void setEnabled(bool enabled);
	void schedule();
	// Hand on the whole picture again, even if it has not changed.
	void resend();

	QQuickRenderControl control;

signals:
	// A picture of the whole window that differs from the last one sent.
	void frame(const QImage& image);

private:
	void render();

	ProxyWindowBase* window;
	bool enabled = true;
	bool pending = false;
	QImage lastFrame;
};

} // namespace qs::sophia
