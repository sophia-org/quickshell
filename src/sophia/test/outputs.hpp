#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaOutputs: public QObject {
	Q_OBJECT;

private slots:
	static void twoBarsOneConnection();
};
