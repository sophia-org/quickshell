#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaLauncher: public QObject {
	Q_OBJECT;

private slots:
	static void initTestCase();
	void cleanup();
	void opensAtItsOwnSize();
	void editsAreInTheNextPicture();
	void edits_data();
	void edits();
	void stepsReachTheShell();
	void rowsAreWhatSophiaTakes();
	void rowsThatTouchDoNotOverlap();
	void noSelectionMeansNoRows();
	void laterChangeIsSentOnce();
	void sizeIsFixedWhileOpen();
	void closedWindowIsNotDrawn();
	void reloadKeepsTheLauncher();
	void barIsNotTaken();
};
