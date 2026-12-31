#include "painter.hpp"

#include <qimage.h>
#include <qobject.h>
#include <qquickrendercontrol.h>
#include <qquickwindow.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>
#include <qtimer.h>

#include "../window/proxywindow.hpp"

namespace qs::sophia {

WindowPainter::WindowPainter(ProxyWindowBase* window): window(window) {
	// clang-format off
	QObject::connect(&this->control, &QQuickRenderControl::renderRequested, this, &WindowPainter::schedule);
	QObject::connect(&this->control, &QQuickRenderControl::sceneChanged, this, &WindowPainter::schedule);
	QObject::connect(window, &ProxyWindowBase::backerVisibilityChanged, this, &WindowPainter::schedule);
	// clang-format on
}

void WindowPainter::resend() {
	this->lastFrame = QImage();
	this->schedule();
}

void WindowPainter::setEnabled(bool enabled) {
	this->enabled = enabled;
	if (enabled) this->resend();
	else this->lastFrame = QImage();
}

void WindowPainter::schedule() {
	if (this->pending || !this->enabled) return;
	this->pending = true;
	QTimer::singleShot(0, this, &WindowPainter::render);
}

void WindowPainter::render() {
	this->pending = false;
	if (!this->enabled || !this->window->isVisibleDirect()) return;

	auto image = this->window->backingWindow()->grabWindow();
	// Qt asks for a render more often than the picture changes.
	if (image.isNull() || image == this->lastFrame) return;
	this->lastFrame = image;

	// For looking at a panel before any connection exists: the newest picture of
	// each panel, as PNG files in the named directory.
	static const auto dumpDir = qEnvironmentVariable("QS_SOPHIA_DUMP_DIR");
	if (!dumpDir.isEmpty()) {
		auto id = QString::number(reinterpret_cast<quintptr>(this->window), 16); // NOLINT
		image.save(QString("%1/panel-%2.png").arg(dumpDir, id));
	}

	emit this->frame(image);
}

} // namespace qs::sophia
