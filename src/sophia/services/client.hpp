#pragma once

#include <memory>

#include <qobject.h>
#include <qstring.h>
#include <qtimer.h>
#include <qtmetamacros.h>
#include <qtypes.h>

struct sophia_la_client;
struct sophia_service_action;
struct sophia_service_session;

namespace qs::sophia::services {

// Reads Sophia's host services on a connection of its own, beside the bar's.
// It works from the event loop: no threads, no child processes and no waiting.
class ServicesClient: public QObject {
	Q_OBJECT;

public:
	ServicesClient();
	~ServicesClient() override;
	Q_DISABLE_COPY_MOVE(ServicesClient);

	static ServicesClient* instance();

	// Sign in at the socket with the launch channel of a completed login, which
	// must outlive this. Session allows ten seconds from launch until the reader
	// has negotiated, so call this as soon as that login is done.
	void start(const QString& path, const sophia_la_client* login);
	void stop();

	// Null unless signed in. The session hides what is not current.
	[[nodiscard]] const sophia_service_session* session() const;

	// Sends one change of `volume` that the user made. `target` is that of the
	// object that was shown. While another is outstanding it waits, and only the
	// newest waits for each control. It is sent once at most, whatever comes of it.
	void act(quint64 target, const sophia_service_action& action);
	// False once Session has refused a change for want of a grant. Nothing tells
	// that earlier.
	[[nodiscard]] bool mayAct() const;

signals:
	// Something may have changed, or the connection ended.
	void updated();

private:
	struct Connection;

	void turn();
	// False when the connection is over.
	bool advance(quint64 now);

	std::unique_ptr<Connection> connection;
	QTimer timer;
};

} // namespace qs::sophia::services
