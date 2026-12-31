#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaPanel: public QObject {
	Q_OBJECT;

private slots:
	void spansTheOutput();
	void framesFollowChanges();
	void hiddenPanelIsSilent();
};
