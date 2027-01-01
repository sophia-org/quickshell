#pragma once

#include <qimage.h>
#include <qpa/qplatformscreen.h>
#include <qrect.h>
#include <qsize.h>
#include <qstring.h>
#include <qtypes.h>

class QWindow;

namespace qs::sophia {

// An output of Sophia's as a Qt screen, so that a shell finds it in
// Quickshell.screens. Qt's offscreen platform has no such screens of its own.
class SophiaScreen: public QPlatformScreen {
public:
	// Keep the platform's own screens out of Quickshell.screens. Qt must have one
	// at all times, so they stay.
	static void hideOthers();
	// The size is in pixels, of which a unit in Qt has `scale`.
	static SophiaScreen* add(quint64 output, QSize size, qreal scale);
	// Deletes it. Its windows go to the primary screen.
	static void remove(SophiaScreen* screen);
	void makePrimary();
	[[nodiscard]] qreal pixelsPerUnit() const { return this->scale; }
	[[nodiscard]] bool shows(const QWindow* window) const;

	// Sophia tells a client no connector and no position.
	static QString nameOf(quint64 output);

	[[nodiscard]] QRect geometry() const override { return {{}, this->size}; }
	// Qt draws everything on a screen larger by what its DPI is over the base. The
	// offscreen platform has no other way to scale a window.
	[[nodiscard]] QDpi logicalDpi() const override {
		const auto base = this->logicalBaseDpi();
		return {base.first * this->scale, base.second * this->scale};
	}
	[[nodiscard]] int depth() const override { return 32; }
	[[nodiscard]] QImage::Format format() const override {
		return QImage::Format_ARGB32_Premultiplied;
	}
	[[nodiscard]] QString name() const override { return nameOf(this->output); }

private:
	SophiaScreen(quint64 output, QSize size, qreal scale): output(output), size(size), scale(scale) {}

	quint64 output;
	QSize size;
	qreal scale;
};

} // namespace qs::sophia
