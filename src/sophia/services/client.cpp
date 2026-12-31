#include "client.hpp"
#include <array>
#include <limits>
#include <memory>
#include <utility>

#include <poll.h>
#include <qbytearray.h>
#include <qdeadlinetimer.h>
#include <qdebug.h>
#include <qfile.h>
#include <qlist.h>
#include <qlogging.h>
#include <qobject.h>
#include <qsocketnotifier.h>
#include <qstring.h>
#include <qtimer.h>
#include <qtypes.h>
#include <unistd.h>

#include "sdk.hpp"

namespace qs::sophia::services {

namespace {

// The session needs room for three requests and five files.
constexpr quint32 MSIZE = 4096;
constexpr quint16 REQUESTS = 3;
constexpr quint16 FIDS = 5;
constexpr size_t BUDGET = 65536;
constexpr quint64 NEGOTIATE_MS = 10000;

quint64 nowMs() { return static_cast<quint64>(QDeadlineTimer::current().deadline()); }

// Watches one descriptor, for output only while there is some.
struct Watch {
	Watch(int fd, ServicesClient* client, void (ServicesClient::*turn)())
	    : readable(new QSocketNotifier(fd, QSocketNotifier::Read, client))
	    , writable(new QSocketNotifier(fd, QSocketNotifier::Write, client)) {
		QObject::connect(this->readable, &QSocketNotifier::activated, client, turn);
		QObject::connect(this->writable, &QSocketNotifier::activated, client, turn);
	}

	// Usually reached from one of the notifiers' own signals.
	~Watch() {
		for (auto* notifier: {this->readable, this->writable}) {
			notifier->setEnabled(false);
			notifier->deleteLater();
		}
	}

	Q_DISABLE_COPY_MOVE(Watch);

	QSocketNotifier* readable;
	QSocketNotifier* writable;
};

} // namespace

struct ServicesClient::Connection {
	Connection() = default;
	~Connection() {
		if (this->reading) sophia_service_close(&this->session);
		// The login borrows the launch channel only until it is done.
		if (!this->reading && this->fd >= 0) sophia_la_cancel(&this->login);
		this->roleWatch.reset();
		this->relayWatch.reset();
		if (this->fd >= 0) {
			sophia_9p_close(&this->wire);
			close(this->fd);
		}
		sophia_desktop_connection_close(&this->socket);
	}

	Q_DISABLE_COPY_MOVE(Connection);

	QByteArray path;
	const sophia_la_client* completed = nullptr;
	quint64 deadline = 0;

	sophia_desktop_connection socket {.fd = -1, .result = 0, .system_error = 0, .owns_fd = 0};
	int connecting = SOPHIA_DESKTOP_CONNECT_RETRY;
	int fd = -1;
	sophia_9p_client wire {};
	sophia_la_client login {};
	sophia_service_session session {};
	bool reading = false;

	struct Wanted {
		quint64 target;
		sophia_service_action action;
	};
	QList<Wanted> wanted;
	// What could be changed when the last one was sent.
	quint32 changeable = 0;

	void act(quint64 now);
	std::array<quint8, static_cast<size_t>(MSIZE) * (2 * REQUESTS + 1)> storage {};

	std::unique_ptr<Watch> roleWatch;
	std::unique_ptr<Watch> relayWatch;
};

namespace {

// The target of the current `volume` object and all that it lets a reader
// change. Both are 0 when there is none, as during a lock.
std::pair<quint64, quint32> current(const sophia_service_session* session) {
	uint64_t generation = 0;
	uint64_t target = 0;
	sophia_service_volume_facts facts {};
	if (sophia_service_volume(session, &generation, &target, &facts) == 0
	    || facts.state != SOPHIA_SERVICE_AVAILABLE)
	{
		return {0, 0};
	}
	return {target, facts.output.can_change << 16 | facts.input.can_change};
}

} // namespace

void ServicesClient::Connection::act(quint64 now) {
	const auto [target, changeable] = current(&this->session);
	// One made on devices that are gone, or before a lock, is not for these.
	this->wanted.removeIf([target](const auto& next) { return next.target != target; });
	while (!this->wanted.isEmpty()) {
		const auto& next = this->wanted.first();
		// Not taken: the last one is outstanding or the connection is reading.
		if (sophia_service_act(&this->session, next.target, &next.action, now) == SOPHIA_SERVICE_BUSY) {
			return;
		}
		this->changeable = changeable;
		this->wanted.removeFirst();
	}
}

ServicesClient::ServicesClient() {
	this->timer.setSingleShot(true);
	QObject::connect(&this->timer, &QTimer::timeout, this, &ServicesClient::turn);
}

ServicesClient::~ServicesClient() = default;

ServicesClient* ServicesClient::instance() {
	static auto* instance = new ServicesClient(); // NOLINT: lives as long as the process
	return instance;
}

const sophia_service_session* ServicesClient::session() const {
	return this->connection && this->connection->reading ? &this->connection->session : nullptr;
}

void ServicesClient::act(quint64 target, const sophia_service_action& action) {
	if (this->session() == nullptr) return;
	auto& wanted = this->connection->wanted;
	wanted.removeIf([&action](const auto& other) {
		return other.action.direction == action.direction && other.action.change == action.change;
	});
	wanted.append({.target = target, .action = action});
	// Later, because this comes from a click in QML and a turn can change it.
	this->timer.start(0);
}

bool ServicesClient::mayAct() const {
	const auto* session = this->session();
	// The same answer means that the device does not take the change. Session
	// checks that against what it last published, so then other bits follow.
	return sophia_service_action_status(session, nullptr) != SOPHIA_SERVICE_ACTION_NOT_ALLOWED
	    || current(session).second != this->connection->changeable;
}

void ServicesClient::start(const QString& path, const sophia_la_client* login) {
	if (this->connection || login == nullptr) return;
	this->connection = std::make_unique<Connection>();
	this->connection->path = QFile::encodeName(path);
	this->connection->completed = login;
	this->connection->deadline = nowMs() + NEGOTIATE_MS;
	this->turn();
}

void ServicesClient::stop() {
	if (!this->connection) return;
	this->timer.stop();
	this->connection.reset();
	emit this->updated();
}

void ServicesClient::turn() {
	if (!this->connection) return;
	const auto now = nowMs();

	if (!this->advance(now)) {
		// Neither the contract nor the SDK repeats a lost connection, and the bar
		// has its own, so it carries on without these values.
		const auto& c = *this->connection;
		qWarning().nospace() << "Sophia's host services are not available: "
		                     << (c.reading  ? "the connection ended"
		                         : c.fd < 0 ? "no connection"
		                                    : "sign-in failed")
		                     << " (connect " << c.connecting << ", login " << c.login.terminal << "/"
		                     << sophia_la_remote_error(&c.login) << ", session " << c.session.error << "/"
		                     << c.session.wire_error << "/" << c.session.remote_error << ").";
		this->stop();
		return;
	}

	auto& c = *this->connection;
	auto wake = std::numeric_limits<quint64>::max();

	if (c.fd < 0) {
		wake = now + SOPHIA_DESKTOP_CONNECT_RETRY_MS;
	} else {
		c.roleWatch->writable->setEnabled(sophia_9p_wants_write(&c.wire) != 0);
		if (c.reading) {
			uint64_t at = 0;
			if (sophia_service_next_wake(&c.session, &at) != 0) wake = at;
		} else {
			c.relayWatch->writable->setEnabled(sophia_9p_wants_write(c.login.relay) != 0);
			wake = sophia_la_next_wake(&c.login);
		}
	}

	if (wake == std::numeric_limits<quint64>::max()) this->timer.stop();
	else this->timer.start(wake > now ? static_cast<int>(qMin<quint64>(wake - now, 60000)) : 0);

	if (c.reading) emit this->updated();
}

bool ServicesClient::advance(quint64 now) {
	auto& c = *this->connection;

	if (c.fd < 0) {
		if (now >= c.deadline) return false;

		if (c.connecting == SOPHIA_DESKTOP_CONNECT_RETRY) {
			c.connecting = sophia_desktop_connection_begin(&c.socket, c.path.constData());
		}
		if (c.connecting == SOPHIA_DESKTOP_CONNECTING) {
			auto ready = pollfd {
			    .fd = c.socket.fd,
			    .events = sophia_desktop_connection_events(&c.socket),
			    .revents = 0,
			};
			(void) poll(&ready, 1, 0);
			c.connecting = sophia_desktop_connection_finish(&c.socket, ready.revents);
		}
		if (c.connecting < 0) return false;
		if (c.connecting != SOPHIA_DESKTOP_CONNECTED) return true;

		c.fd = sophia_desktop_connection_take(&c.socket);
		if (c.fd < 0
		    || sophia_9p_init(&c.wire, c.fd, MSIZE, REQUESTS, FIDS, c.storage.data(), c.storage.size())
		           != 0
		    || sophia_la_next_endpoint(&c.login, c.completed, &c.wire, "service", "reader", now) != 0)
		{
			return false;
		}
		c.roleWatch = std::make_unique<Watch>(c.fd, this, &ServicesClient::turn);
		c.relayWatch = std::make_unique<Watch>(c.login.relay->fd, this, &ServicesClient::turn);
	}

	if (!c.reading) {
		if (sophia_la_service(&c.login, now, BUDGET) != 0) return false;
		if (sophia_la_ready(&c.login) == 0) return true;

		// The launch channel is quiet from here on.
		c.relayWatch.reset();
		if (sophia_service_init(
		        &c.session,
		        &c.wire,
		        sophia_la_root(&c.login),
		        SOPHIA_SERVICE_READER,
		        0,
		        now,
		        c.deadline
		    )
		    != 0)
		{
			return false;
		}
		c.reading = true;
	}

	if (sophia_service_dispatch(&c.session, now, BUDGET) != 0) return false;
	if (!this->mayAct()) c.wanted.clear();
	c.act(now);
	return true;
}

} // namespace qs::sophia::services
