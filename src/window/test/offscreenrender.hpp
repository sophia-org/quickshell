#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestOffscreenRender: public QObject {
	Q_OBJECT;

private slots:
	void rendersPanel();
	void repaintsAfterChange();
};
