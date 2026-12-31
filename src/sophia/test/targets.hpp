#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaTargets: public QObject {
	Q_OBJECT;

private slots:
	void collectsClickableItems();
	void respectsClipping();
	void activationClicks();
};
