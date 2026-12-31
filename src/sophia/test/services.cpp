#include "services.hpp"
#include <array>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <fcntl.h>
#include <qbytearray.h>
#include <qendian.h>
#include <qqmlcomponent.h>
#include <qqmlengine.h>
#include <qregularexpression.h>
#include <qsignalspy.h>
#include <qtemporarydir.h>
#include <qtest.h>
#include <qtestcase.h>
#include <qtimer.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "../services/client.hpp"
#include "../services/qml.hpp"
#include "../services/sdk.hpp"

// NOLINTNEXTLINE: the name that Qt generates
extern void qml_register_types_Quickshell_Services_Sophia();

using namespace qs::sophia::services;

namespace {

template <typename T>
T get(const QByteArray& from, qsizetype at) {
	return qFromLittleEndian<T>(from.constData() + at);
}

template <typename T>
void put(QByteArray& to, T value) {
	auto bytes = std::array<char, sizeof(T)>();
	qToLittleEndian(value, bytes.data());
	to.append(bytes.data(), bytes.size());
}

template <typename T>
void set(QByteArray& in, qsizetype at, T value) {
	qToLittleEndian(value, in.data() + at);
}

// Session's side of both logins and of the services connection: enough 9P for
// what the SDK sends, in the manner of the SDK's own scripted peers.
class FakeSession {
public:
	struct Pipe {
		int fd = -1;
		QByteArray input;
		QByteArray nonce;
		quint32 afid = UINT32_MAX;
		QByteArray audience;
		std::map<quint32, QByteArray> names;
		std::map<quint32, QByteArray> pinned;
	};

	FakeSession() {
		auto path = this->path().toLocal8Bit();
		auto address = sockaddr_un {};
		address.sun_family = AF_UNIX;
		std::strncpy(address.sun_path, path.constData(), sizeof(address.sun_path) - 1);
		this->listener = socket(AF_UNIX, SOCK_STREAM, 0);
		bind(this->listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)); // NOLINT
		listen(this->listener, 1);
		fcntl(this->listener, F_SETFL, O_NONBLOCK);
		auto relay = std::array<int, 2>();
		socketpair(AF_UNIX, SOCK_STREAM, 0, relay.data());
		for (auto fd: relay) fcntl(fd, F_SETFL, O_NONBLOCK);
		this->clientRelay = relay[0];
		this->relay.fd = relay[1];
		QObject::connect(&this->timer, &QTimer::timeout, &this->timer, [this] { this->serve(); });
		this->timer.start(1);
	}

	~FakeSession() {
		for (auto fd: {this->listener, this->clientRelay, this->relay.fd, this->role.fd}) {
			if (fd >= 0) close(fd);
		}
	}

	Q_DISABLE_COPY_MOVE(FakeSession);

	[[nodiscard]] QString path() const { return this->directory.filePath("services"); }

	void serve() {
		if (this->role.fd < 0) {
			this->role.fd = accept(this->listener, nullptr, nullptr);
			if (this->role.fd >= 0) fcntl(this->role.fd, F_SETFL, O_NONBLOCK);
		}
		this->serve(this->role);
		this->serve(this->relay);
	}

	void hangUp() {
		close(this->role.fd);
		this->role = Pipe();
	}

	// One new version of a service, announced as Session does.
	template <typename Facts, size_t N, typename Encode>
	void publish(quint16 service, quint16 kind, const Facts& facts, Encode encode) {
		auto bytes = std::array<unsigned char, N>();
		auto generation = ++this->generations[service];
		// A provider's snapshot has the same body as the object readers get.
		if (encode(7, 1, generation, &facts, bytes.data()) != 0) qFatal("the facts are not valid");
		auto object = QByteArray(reinterpret_cast<const char*>(bytes.data()), N); // NOLINT
		set<quint16>(object, 6, kind);
		set<quint64>(object, 16, 0);
		if (service == SOPHIA_SERVICE_VOLUME) set<quint64>(object, 56, this->target);
		this->objects[service] = object;
		// Session announces nothing before it has negotiated.
		if (this->sequence == 0) this->early.push_back(service);
		else this->announce(service);
	}

	void publish(const sophia_service_facts& f) {
		this->publish<sophia_service_facts, SOPHIA_SERVICE_SNAPSHOT_BYTES>(
		    SOPHIA_SERVICE_SYSTEM,
		    2,
		    f,
		    sophia_service_encode_snapshot
		);
	}
	void publish(const sophia_service_battery_facts& f) {
		this->publish<sophia_service_battery_facts, SOPHIA_SERVICE_BATTERY_SNAPSHOT_BYTES>(
		    SOPHIA_SERVICE_BATTERY,
		    3,
		    f,
		    sophia_service_encode_battery_snapshot
		);
	}
	void publish(const sophia_service_volume_facts& f) {
		this->publish<sophia_service_volume_facts, SOPHIA_SERVICE_VOLUME_SNAPSHOT_BYTES>(
		    SOPHIA_SERVICE_VOLUME,
		    4,
		    f,
		    sophia_service_encode_volume_snapshot
		);
	}
	void publish(const sophia_service_network_facts& f) {
		this->publish<sophia_service_network_facts, SOPHIA_SERVICE_NETWORK_SNAPSHOT_BYTES>(
		    SOPHIA_SERVICE_NETWORK,
		    5,
		    f,
		    sophia_service_encode_network_snapshot
		);
	}

	int clientRelay = -1;
	quint32 loginStatus = 0;
	bool locked = false;
	quint64 opens = 0;
	std::vector<QByteArray> audiences;

	// The `volume` actions taken or refused, and what to refuse the next with.
	struct Action {
		quint64 submission;
		quint64 target;
		quint16 change;
		quint16 direction;
		quint32 device;
		quint16 value;
	};
	std::vector<Action> actions;
	quint32 refusal = 0;
	quint64 target = 1;

	void finish(quint16 result) {
		this->event(SOPHIA_SERVICE_ACTION_RESULT, {this->actions.back().submission, result});
	}

private:
	static void send(Pipe& pipe, quint8 type, quint16 tag, const QByteArray& body) {
		auto out = QByteArray();
		put<quint32>(out, body.size() + 7);
		put<quint8>(out, type);
		put<quint16>(out, tag);
		out += body;
		if (write(pipe.fd, out.constData(), out.size()) != out.size()) qWarning("short write");
	}

	static void fail(Pipe& pipe, quint16 tag, quint32 error) {
		auto body = QByteArray();
		put(body, error);
		send(pipe, 7, tag, body);
	}

	static void count(Pipe& pipe, quint8 type, quint16 tag, const QByteArray& data) {
		auto body = QByteArray();
		put<quint32>(body, data.size());
		send(pipe, type, tag, body + data);
	}

	static QByteArray record(quint16 kind, quint64 sequence, std::initializer_list<quint64> words) {
		auto out = QByteArray();
		put<quint32>(out, 32 + 8 * words.size());
		put<quint16>(out, 1);
		put(out, kind);
		put<quint64>(out, 7);
		put<quint64>(out, 0);
		put(out, sequence);
		for (auto word: words) put(out, word);
		return out;
	}

	void act(Pipe& pipe, quint16 tag, const QByteArray& body) {
		const auto& s = this->staged;
		const auto submission = get<quint64>(s, 16);
		this->actions.push_back({
		    .submission = submission,
		    .target = get<quint64>(s, 32),
		    .change = get<quint16>(s, 40),
		    .direction = get<quint16>(s, 42),
		    .device = get<quint32>(s, 44),
		    .value = get<quint16>(s, 48),
		});
		if (this->refusal != 0) {
			fail(pipe, tag, this->refusal);
			return;
		}
		send(pipe, 119, tag, body);
		this->event(SOPHIA_SERVICE_SUBMITTED, {submission, SOPHIA_SERVICE_VOLUME_ACTION});
	}

	void announce(quint16 service) {
		auto generation = this->generations[service];
		// Objects are numbered from 2, in the order of their services.
		const quint64 object = service + 1;
		this->event(SOPHIA_SERVICE_OBJECT_PUBLISHED, {object, generation, object * 100 + generation});
	}

	void event(quint16 kind, std::initializer_list<quint64> words) {
		this->journal += record(kind, ++this->sequence, words);
		this->wake();
	}

	void wake() {
		if (!this->waiting) return;
		auto [tag, offset, size] = *this->waiting;
		if (offset >= this->journal.size()) return;
		this->waiting.reset();
		count(this->role, 117, tag, this->journal.mid(offset, size));
	}

	QByteArray* object(const QByteArray& name) {
		static const std::map<QByteArray, quint16> ids = {
		    {"system", 1},
		    {"battery", 2},
		    {"volume", 3},
		    {"network", 4},
		};
		auto id = ids.find(name);
		if (id == ids.end()) return nullptr;
		auto it = this->objects.find(id->second);
		return it == this->objects.end() ? nullptr : &it->second;
	}

	void serve(Pipe& pipe) {
		if (pipe.fd < 0) return;
		auto chunk = std::array<char, 4096>();
		ssize_t n = 0;
		while ((n = read(pipe.fd, chunk.data(), chunk.size())) > 0) pipe.input.append(chunk.data(), n);
		while (pipe.input.size() >= 7 && pipe.input.size() >= get<quint32>(pipe.input, 0)) {
			auto frame = pipe.input.left(get<quint32>(pipe.input, 0));
			pipe.input.remove(0, frame.size());
			this->answer(pipe, frame.at(4), get<quint16>(frame, 5), frame.mid(7));
		}
	}

	void answer(Pipe& pipe, quint8 type, quint16 tag, const QByteArray& b) {
		const auto isRelay = &pipe == &this->relay;
		const auto fid = b.size() >= 4 ? get<quint32>(b, 0) : 0;
		const auto name = pipe.names.contains(fid) ? pipe.names[fid] : QByteArray();
		const auto offset = b.size() >= 16 ? static_cast<qsizetype>(get<quint64>(b, 4)) : 0;
		const auto size = b.size() >= 16 ? static_cast<qsizetype>(get<quint32>(b, 12)) : 0;

		switch (type) {
		case 100: send(pipe, 101, tag, b); return;
		case 102: { // Tauth
			pipe.afid = fid;
			pipe.audience = b.mid(4);
			pipe.nonce.clear();
			put<quint32>(pipe.nonce, 1);
			put<quint32>(pipe.nonce, 1);
			pipe.nonce += QByteArray(32, static_cast<char>('a' + this->audiences.size()));
			this->nonce = pipe.nonce;
			send(pipe, 103, tag, QByteArray(1, 8) + QByteArray(12, 0));
			return;
		}
		case 104: // Tattach
			if (!isRelay) {
				if (get<quint32>(b, 4) != pipe.afid) qFatal("attached without its login");
				this->audiences.push_back(b.mid(8, 2 + get<quint16>(b, 8)).mid(2) + "/"
				    + b.mid(8 + 2 + get<quint16>(b, 8) + 2, get<quint16>(b, 8 + 2 + get<quint16>(b, 8))));
			}
			send(pipe, 105, tag, QByteArray(1, '\x80') + QByteArray(12, 0));
			return;
		case 110: { // Twalk
			pipe.names[get<quint32>(b, 4)] = b.mid(12);
			auto body = QByteArray();
			put<quint16>(body, 1);
			send(pipe, 111, tag, body + QByteArray(13, 0));
			return;
		}
		case 12: // Tlopen
			if (auto* bytes = this->object(name)) {
				this->opens++;
				if (this->locked) {
					fail(pipe, tag, SOPHIA_9P_EAGAIN);
					return;
				}
				pipe.pinned[fid] = *bytes;
			}
			if (name == "transaction") this->staged.clear();
			send(pipe, 13, tag, QByteArray(17, 0));
			return;
		case 116: // Tread
			if (fid == pipe.afid || name == "rpc") {
				if (size == 40) {
					count(pipe, 117, tag, pipe.nonce);
				} else {
					auto status = QByteArray();
					put<quint32>(status, 1);
					put(status, this->loginStatus);
					count(pipe, 117, tag, status);
				}
			} else if (name == "events") {
				this->waiting = {tag, offset, size};
				this->wake();
			} else if (name == "api") {
				count(
				    pipe,
				    117,
				    tag,
				    QByteArray("sophia-service-files version=1 role=reader epoch=7 fd_transfer=none\n")
				        .mid(offset, size)
				);
			} else if (name == "limits") {
				count(
				    pipe,
				    117,
				    tag,
				    record(
				        1,
				        0,
				        {quint64(64) << 32 | 1,
				         quint64(1024) << 32 | 4096,
				         quint64(2000) << 32 | 12000,
				         quint64(3000) << 32 | 1000}
				    )
				        .mid(offset, size)
				);
			} else {
				count(pipe, 117, tag, pipe.pinned[fid].mid(offset, size));
			}
			return;
		case 118: { // Twrite
			auto data = b.mid(16);
			auto body = QByteArray();
			put<quint32>(body, data.size());
			if (name == "rpc" && data != this->nonce) qFatal("the relay got another login's challenge");
			if (name == "transaction") this->staged += data;
			const auto kind = this->staged.size() >= 32 ? get<quint16>(this->staged, 6) : 0;
			if (name == "submit" && kind == SOPHIA_SERVICE_VOLUME_ACTION) {
				this->act(pipe, tag, body);
				return;
			}
			send(pipe, 119, tag, body);
			if (name == "submit") {
				if (kind != SOPHIA_SERVICE_NEGOTIATE) qFatal("an unexpected candidate");
				this->event(SOPHIA_SERVICE_SUBMITTED, {get<quint64>(this->staged, 16), SOPHIA_SERVICE_NEGOTIATE});
				this->event(
				    SOPHIA_SERVICE_NEGOTIATED,
				    {static_cast<quint64>(SOPHIA_SERVICE_READER) << 16 | SOPHIA_SERVICE_REVISION}
				);
				for (auto service: this->early) this->announce(service);
			}
			return;
		}
		case 120: // Tclunk
			pipe.names.erase(fid);
			send(pipe, 121, tag, QByteArray());
			return;
		default: qFatal("unexpected request %d", type);
		}
	}

	QTemporaryDir directory {"/tmp/qs-services-XXXXXX"};
	QTimer timer;
	int listener = -1;
	Pipe role;
	Pipe relay;
	QByteArray nonce;
	QByteArray staged;
	QByteArray journal;
	quint64 sequence = 0;
	std::vector<quint16> early;
	struct Read {
		quint16 tag;
		qsizetype offset;
		qsizetype size;
	};
	std::optional<Read> waiting;
	std::map<quint16, QByteArray> objects;
	std::map<quint16, quint64> generations;
};

// The bar's own login, completed first on the same launch channel.
struct BarLogin {
	explicit BarLogin(FakeSession& peer) {
		auto address = sockaddr_un {};
		address.sun_family = AF_UNIX;
		std::strncpy(
		    address.sun_path,
		    peer.path().toLocal8Bit().constData(),
		    sizeof(address.sun_path) - 1
		);
		this->fd = socket(AF_UNIX, SOCK_STREAM, 0);
		// NOLINTNEXTLINE
		if (connect(this->fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) qFatal("connect");
		fcntl(this->fd, F_SETFL, O_NONBLOCK);
		sophia_9p_init(&this->role, this->fd, 4096, 4, 8, this->roleBytes.data(), this->roleBytes.size());
		sophia_9p_init(
		    &this->relay,
		    peer.clientRelay,
		    4096,
		    4,
		    8,
		    this->relayBytes.data(),
		    this->relayBytes.size()
		);
		sophia_la_init(&this->login, &this->role, &this->relay, "shell", "bar", 1);
		for (auto i = 0; i < 1000 && sophia_la_ready(&this->login) == 0; i++) {
			if (sophia_la_service(&this->login, 1, 65536) != 0) qFatal("the bar's login failed");
			peer.serve();
		}
		if (sophia_la_ready(&this->login) == 0) qFatal("the bar's login did not finish");
	}
	~BarLogin() { close(this->fd); }
	Q_DISABLE_COPY_MOVE(BarLogin);

	int fd;
	sophia_9p_client role {};
	sophia_9p_client relay {};
	sophia_la_client login {};
	std::array<quint8, static_cast<size_t>(9 * 4096)> roleBytes {};
	std::array<quint8, static_cast<size_t>(9 * 4096)> relayBytes {};
};

const auto ENDED = QRegularExpression("^Sophia's host services are not available"); // NOLINT
std::unique_ptr<FakeSession> PEER; // NOLINT
std::unique_ptr<BarLogin> BAR;     // NOLINT

void start() { ServicesClient::instance()->start(PEER->path(), &BAR->login); }

sophia_service_facts busy(quint16 permille) {
	auto f = sophia_service_facts {};
	f.state = SOPHIA_SERVICE_AVAILABLE;
	f.present = SOPHIA_SERVICE_CPU_BUSY | SOPHIA_SERVICE_MEMORY;
	f.cpu_busy_permille = permille;
	f.memory_total_bytes = quint64(64) << 30;
	f.memory_used_bytes = quint64(5) << 30;
	return f;
}

} // namespace

void TestSophiaServices::initTestCase() { // NOLINT
	qml_register_types_Quickshell_Services_Sophia();
}

void TestSophiaServices::init() { // NOLINT
	PEER = std::make_unique<FakeSession>();
	BAR = std::make_unique<BarLogin>(*PEER);
	PEER->hangUp(); // The fake keeps one connection. The bar's is not used again.
}

void TestSophiaServices::cleanup() { // NOLINT
	ServicesClient::instance()->stop();
	BAR.reset();
	PEER.reset();
}

void TestSophiaServices::readsEachService() { // NOLINT
	auto system = SophiaSystem();
	auto battery = SophiaBattery();
	auto volume = SophiaVolume();
	auto network = SophiaNetwork();
	QVERIFY(!system.available() && !battery.available() && !volume.available() && !network.available());

	start();
	PEER->publish(busy(375));
	QTRY_VERIFY(system.available());
	QCOMPARE(PEER->audiences.size(), 2);
	QCOMPARE(PEER->audiences[0], "shell/bar");
	QCOMPARE(PEER->audiences[1], "service/reader");
	QCOMPARE(system.cpuBusy(), 0.375);
	QCOMPARE(system.memoryTotal(), 64.0 * (1 << 30));
	QCOMPARE(system.memoryUsed(), 5.0 * (1 << 30));
	// Not measured is not zero.
	QCOMPARE(system.logicalCpus(), -1);
	QCOMPARE(system.swapTotal(), -1.0);
	// The others have no provider or no grant.
	QVERIFY(!battery.available() && !volume.available() && !network.available());

	auto b = sophia_service_battery_facts {};
	b.state = SOPHIA_SERVICE_AVAILABLE;
	b.present = SOPHIA_SERVICE_CHARGE | SOPHIA_SERVICE_FLOW | SOPHIA_SERVICE_EXTERNAL_POWER;
	b.charge_permille = 805;
	b.flow = SOPHIA_SERVICE_DISCHARGING;
	PEER->publish(b);
	QTRY_VERIFY(battery.available());
	QCOMPARE(battery.charge(), 0.805);
	QCOMPARE(battery.flow(), SophiaBattery::Discharging);
	QCOMPARE(battery.externalPower(), 0);
	QCOMPARE(battery.timeLeft(), -1.0);

	auto v = sophia_service_volume_facts {};
	v.state = SOPHIA_SERVICE_AVAILABLE;
	v.output.present = SOPHIA_SERVICE_LEVEL | SOPHIA_SERVICE_MUTED | SOPHIA_SERVICE_DEFAULT;
	v.output.level_permille = 420;
	v.output.muted = 1;
	v.output.default_device = 5;
	v.output.device_count = 2;
	v.output.devices[0].id = 3;
	std::strcpy(v.output.devices[0].name, "Speakers"); // NOLINT
	v.output.devices[1].id = 5;
	std::strcpy(v.output.devices[1].name, "Kopfhörer"); // NOLINT
	PEER->publish(v);
	QTRY_VERIFY(volume.available());
	QCOMPARE(volume.outputLevel(), 0.42);
	QCOMPARE(volume.outputMuted(), 1);
	QCOMPARE(volume.outputName(), QStringLiteral("Kopfhörer"));
	QCOMPARE(volume.inputLevel(), -1.0);
	QCOMPARE(volume.inputMuted(), -1);
	QCOMPARE(volume.inputName(), QString());

	auto n = sophia_service_network_facts {};
	n.state = SOPHIA_SERVICE_AVAILABLE;
	n.connection = SOPHIA_SERVICE_WIFI;
	n.present = SOPHIA_SERVICE_RECEIVED;
	n.received_bytes_per_second = 2048;
	PEER->publish(n);
	QTRY_VERIFY(network.available());
	QCOMPARE(network.connection(), SophiaNetwork::Wifi);
	QCOMPARE(network.received(), 2048.0);
	QCOMPARE(network.sent(), -1.0);

	// One made later, as after a reload, starts with the current values.
	QCOMPARE(SophiaNetwork().received(), 2048.0);
}

void TestSophiaServices::signalsOnlyChanges() { // NOLINT
	auto system = SophiaSystem();
	auto network = SophiaNetwork();
	auto changes = QSignalSpy(&system, &SophiaSystem::changed);
	auto others = QSignalSpy(&network, &SophiaNetwork::changed);
	start();
	PEER->publish(busy(100));
	QTRY_COMPARE(changes.count(), 1);

	PEER->publish(busy(100)); // A newer version that says the same.
	QTRY_COMPARE(PEER->opens, 2);
	QTest::qWait(50);
	QCOMPARE(changes.count(), 1);

	PEER->publish(busy(200));
	QTRY_COMPARE(changes.count(), 2);
	QCOMPARE(system.cpuBusy(), 0.2);
	QCOMPARE(others.count(), 0);
}

void TestSophiaServices::hidesWhatIsNotCurrent() { // NOLINT
	auto system = SophiaSystem();
	start();
	PEER->publish(busy(100));
	QTRY_VERIFY(system.available());

	auto waiting = sophia_service_facts {};
	waiting.state = SOPHIA_SERVICE_WAITING;
	PEER->publish(waiting);
	QTRY_VERIFY(!system.available());
	QCOMPARE(system.cpuBusy(), -1.0);

	PEER->publish(busy(300));
	QTRY_COMPARE(system.cpuBusy(), 0.3);

	PEER->locked = true;
	PEER->publish(busy(400));
	QTRY_VERIFY(!system.available());
	PEER->locked = false;
	PEER->publish(busy(500));
	QTRY_COMPARE(system.cpuBusy(), 0.5);
}

void TestSophiaServices::isQuietWhenNothingHappens() { // NOLINT
	auto system = SophiaSystem();
	start();
	PEER->publish(busy(100));
	QTRY_VERIFY(system.available());
	QTest::qWait(100);
	// A descriptor left watched for output would turn the event loop for ever.
	auto turns = QSignalSpy(ServicesClient::instance(), &ServicesClient::updated);
	QTest::qWait(300);
	QCOMPARE(turns.count(), 0);
}

void TestSophiaServices::survivesTheEndOfTheConnection() { // NOLINT
	auto system = SophiaSystem();
	start();
	PEER->publish(busy(100));
	QTRY_VERIFY(system.available());
	QTest::ignoreMessage(QtWarningMsg, ENDED);
	PEER->hangUp();
	QTRY_VERIFY(!system.available());
	QCOMPARE(ServicesClient::instance()->session(), nullptr);
	QTest::qWait(50);
}

void TestSophiaServices::survivesARefusedLogin() { // NOLINT
	auto system = SophiaSystem();
	auto ended = QSignalSpy(ServicesClient::instance(), &ServicesClient::updated);
	PEER->loginStatus = SOPHIA_9P_EACCES;
	QTest::ignoreMessage(QtWarningMsg, ENDED);
	start();
	QTRY_COMPARE(ended.count(), 1);
	QVERIFY(!system.available());
	QCOMPARE(PEER->audiences.size(), 1);
}

void TestSophiaServices::survivesAMissingSocket() { // NOLINT
	QTest::ignoreMessage(QtWarningMsg, ENDED);
	ServicesClient::instance()->start("/nonexistent/services", &BAR->login);
	QCOMPARE(ServicesClient::instance()->session(), nullptr);
}

void TestSophiaServices::bindsInQml() { // NOLINT
	auto engine = QQmlEngine();
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQml\n"
	    "import Quickshell.Services.Sophia\n"
	    "QtObject {\n"
	    "  property string text: !SophiaNetwork.available ? 'hidden'\n"
	    "    : SophiaNetwork.connection === SophiaNetwork.Wired ? 'wired ' + SophiaNetwork.received : '?'\n"
	    "}\n",
	    QUrl()
	);
	auto object = std::unique_ptr<QObject>(component.create());
	QVERIFY2(object != nullptr, qPrintable(component.errorString()));
	QCOMPARE(object->property("text").toString(), "hidden");

	start();
	auto n = sophia_service_network_facts {};
	n.state = SOPHIA_SERVICE_AVAILABLE;
	n.connection = SOPHIA_SERVICE_WIRED;
	n.present = SOPHIA_SERVICE_RECEIVED;
	n.received_bytes_per_second = 512;
	PEER->publish(n);
	QTRY_COMPARE(object->property("text").toString(), "wired 512");
}

namespace {

constexpr quint32 EINVAL_9P = 22;
constexpr quint16 ALL = SOPHIA_SERVICE_LEVEL | SOPHIA_SERVICE_MUTED | SOPHIA_SERVICE_DEFAULT;

// Speakers and headphones, and one microphone.
sophia_service_volume_facts sound(quint16 permille, quint32 output = 5) {
	auto v = sophia_service_volume_facts {};
	v.state = SOPHIA_SERVICE_AVAILABLE;
	v.output.present = v.output.can_change = ALL;
	v.output.level_permille = permille;
	v.output.default_device = output;
	v.output.device_count = 2;
	v.output.devices[0].id = 3;
	std::strcpy(v.output.devices[0].name, "Speakers"); // NOLINT
	v.output.devices[1].id = 5;
	std::strcpy(v.output.devices[1].name, "Headphones"); // NOLINT
	v.input.present = v.input.can_change = ALL;
	v.input.level_permille = 300;
	v.input.default_device = 9;
	v.input.device_count = 1;
	v.input.devices[0].id = 9;
	std::strcpy(v.input.devices[0].name, "Microphone"); // NOLINT
	return v;
}

// Time for whatever might wrongly be sent.
void settle() { QTest::qWait(60); }

QList<quint32> last() {
	const auto& a = PEER->actions.back();
	return {static_cast<quint32>(a.target), a.change, a.direction, a.device, a.value};
}

constexpr quint32 LEVEL = SOPHIA_SERVICE_SET_LEVEL;
constexpr quint32 MUTE = SOPHIA_SERVICE_SET_MUTE;
constexpr quint32 CHOOSE = SOPHIA_SERVICE_SET_DEFAULT;
constexpr quint32 OUT = SOPHIA_SERVICE_OUTPUT;
constexpr quint32 IN = SOPHIA_SERVICE_INPUT;

} // namespace

void TestSophiaServices::sendsWhatWasShown() { // NOLINT
	auto volume = SophiaVolume();
	volume.setOutputLevel(0.5); // Nothing is shown yet.
	start();
	PEER->target = 40;
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());
	QVERIFY(volume.outputCanMute() && volume.outputCanChoose() && volume.inputCanSetLevel());
	QCOMPARE(volume.outputDevices().size(), 2);
	QCOMPARE(volume.outputDevices()[0].toMap()["name"].toString(), "Speakers");
	settle();
	QCOMPARE(PEER->actions.size(), 0);

	const auto expect = [&](size_t count, const QList<quint32>& action) {
		QTRY_COMPARE(PEER->actions.size(), count);
		QCOMPARE(last(), action);
		PEER->finish(SOPHIA_SERVICE_DONE);
		settle();
	};
	auto changes = QSignalSpy(&volume, &SophiaVolume::changed);
	volume.setOutputLevel(0.55);
	expect(1, {40, LEVEL, OUT, 5, 550});
	volume.setInputLevel(7);
	expect(2, {40, LEVEL, IN, 9, 1000});
	volume.setOutputMuted(true);
	expect(3, {40, MUTE, OUT, 5, 1});
	volume.setInputMuted(false);
	expect(4, {40, MUTE, IN, 9, 0});
	volume.setOutputDevice(3);
	expect(5, {40, CHOOSE, OUT, 3, 0});

	// Done, and still only the next object says what is so.
	QCOMPARE(changes.count(), 0);
	QCOMPARE(volume.outputLevel(), 0.42);
	QCOMPARE(volume.outputMuted(), 0);
	PEER->publish(sound(549));
	QTRY_COMPARE(volume.outputLevel(), 0.549);

	// Not a device of that direction, not a number, and a device without a control.
	volume.setOutputDevice(9);
	volume.setOutputLevel(qQNaN());
	auto fixed = sound(549);
	fixed.output.can_change = SOPHIA_SERVICE_MUTED;
	PEER->publish(fixed);
	QTRY_VERIFY(!volume.outputCanSetLevel() && volume.outputCanMute());
	volume.setOutputLevel(0.1);
	settle();
	QCOMPARE(PEER->actions.size(), 5);
}

void TestSophiaServices::sendsOneAtATimeAndTheNewest() { // NOLINT
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());

	volume.setOutputLevel(0.1);
	QTRY_COMPARE(PEER->actions.size(), 1);
	for (auto i = 2; i < 10; i++) volume.setOutputLevel(i / 10.0);
	// Another control does not push the level out, nor the level it.
	volume.setOutputMuted(true);
	volume.setOutputLevel(0.95);
	PEER->publish(sound(100));
	QTRY_COMPARE(volume.outputLevel(), 0.1);
	settle();
	QCOMPARE(PEER->actions.size(), 1);

	PEER->finish(SOPHIA_SERVICE_DONE);
	QTRY_COMPARE(PEER->actions.size(), 2);
	QCOMPARE(last(), (QList<quint32> {1, MUTE, OUT, 5, 1}));
	settle();
	QCOMPARE(PEER->actions.size(), 2);
	PEER->finish(SOPHIA_SERVICE_DONE);
	QTRY_COMPARE(PEER->actions.size(), 3);
	QCOMPARE(last(), (QList<quint32> {1, LEVEL, OUT, 5, 950}));
	PEER->finish(SOPHIA_SERVICE_DONE);
	settle();
	QCOMPARE(PEER->actions.size(), 3);
}

void TestSophiaServices::neverRepeats_data() { // NOLINT
	QTest::addColumn<quint32>("refusal");
	QTest::addColumn<int>("result");
	QTest::newRow("refused") << 0U << static_cast<int>(SOPHIA_SERVICE_NOT_DONE);
	QTest::newRow("failed") << 0U << static_cast<int>(SOPHIA_SERVICE_FAILED);
	QTest::newRow("unknown") << 0U << static_cast<int>(SOPHIA_SERVICE_NOT_KNOWN);
	QTest::newRow("EAGAIN") << static_cast<quint32>(SOPHIA_9P_EAGAIN) << 0;
	QTest::newRow("ESTALE") << static_cast<quint32>(SOPHIA_9P_ESTALE) << 0;
}

void TestSophiaServices::neverRepeats() { // NOLINT
	QFETCH(quint32, refusal);
	QFETCH(int, result);
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());

	PEER->refusal = refusal;
	volume.setOutputLevel(0.8);
	QTRY_COMPARE(PEER->actions.size(), 1);
	if (refusal == 0) PEER->finish(result);
	settle();
	PEER->publish(sound(421));
	QTRY_COMPARE(volume.outputLevel(), 0.421);
	settle();
	QCOMPARE(PEER->actions.size(), 1);

	// The user may act again.
	PEER->refusal = 0;
	QVERIFY(volume.outputCanSetLevel());
	volume.setOutputLevel(0.7);
	QTRY_COMPARE(PEER->actions.size(), 2);
	QCOMPARE(last()[4], 700);
}

void TestSophiaServices::withoutAGrantNothingCanChange() { // NOLINT
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());

	PEER->refusal = SOPHIA_9P_EACCES;
	volume.setOutputLevel(0.8);
	volume.setOutputMuted(true);
	QTRY_VERIFY(!volume.outputCanSetLevel());
	QVERIFY(!volume.outputCanMute() && !volume.outputCanChoose() && !volume.inputCanSetLevel());
	QVERIFY(!volume.inputCanMute() && !volume.inputCanChoose());
	QVERIFY(volume.available());
	QCOMPARE(volume.outputLevel(), 0.42);
	PEER->publish(sound(430));
	QTRY_COMPARE(volume.outputLevel(), 0.43);
	volume.setOutputLevel(0.9);
	settle();
	QVERIFY(!volume.outputCanSetLevel());
	QCOMPARE(PEER->actions.size(), 1);

	// The same refusal for a control that the device has just lost is no such sign.
	PEER->refusal = 0;
	auto fixed = sound(430);
	fixed.output.can_change = SOPHIA_SERVICE_MUTED;
	PEER->publish(fixed);
	QTRY_VERIFY(volume.outputCanMute());
	QVERIFY(!volume.outputCanSetLevel());
	PEER->refusal = EINVAL_9P;
	volume.setOutputMuted(true);
	QTRY_VERIFY(!volume.outputCanMute());
	PEER->publish(sound(430));
	QTRY_VERIFY(volume.outputCanSetLevel());
}

void TestSophiaServices::aLockDropsWhatWaits() { // NOLINT
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());
	volume.setOutputLevel(0.1);
	QTRY_COMPARE(PEER->actions.size(), 1);
	volume.setOutputLevel(0.9);

	PEER->locked = true;
	PEER->publish(sound(421));
	QTRY_VERIFY(!volume.available());
	QVERIFY(!volume.outputCanSetLevel());
	volume.setOutputLevel(0.8);
	PEER->finish(SOPHIA_SERVICE_NOT_DONE);
	settle();
	PEER->locked = false;
	PEER->publish(sound(422));
	QTRY_VERIFY(volume.outputCanSetLevel());
	settle();
	QCOMPARE(PEER->actions.size(), 1);
}

void TestSophiaServices::goneDevicesGetNothing() { // NOLINT
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());
	volume.setOutputLevel(0.1);
	QTRY_COMPARE(PEER->actions.size(), 1);
	volume.setOutputLevel(0.9); // For the headphones, which now go.

	PEER->target = 2;
	PEER->publish(sound(600, 3));
	QTRY_COMPARE(volume.outputName(), "Speakers");
	PEER->finish(SOPHIA_SERVICE_NOT_DONE);
	settle();
	QCOMPARE(PEER->actions.size(), 1);
	volume.setOutputLevel(0.2);
	QTRY_COMPARE(PEER->actions.size(), 2);
	QCOMPARE(last(), (QList<quint32> {2, LEVEL, OUT, 3, 200}));
}

void TestSophiaServices::anotherProviderStartsAnew() { // NOLINT
	auto volume = SophiaVolume();
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());
	const auto target = volume.target();
	volume.setOutputLevel(0.1);
	QTRY_COMPARE(PEER->actions.size(), 1);
	volume.setOutputLevel(0.9);

	auto waiting = sophia_service_volume_facts {};
	waiting.state = SOPHIA_SERVICE_WAITING;
	PEER->publish(waiting);
	QTRY_VERIFY(!volume.available());
	PEER->finish(SOPHIA_SERVICE_NOT_KNOWN);
	settle();
	PEER->target = 2;
	PEER->publish(sound(420));
	QTRY_VERIFY(volume.outputCanSetLevel());
	QVERIFY(volume.target() != target);
	settle();
	QCOMPARE(PEER->actions.size(), 1);

	// With the connection gone there is nobody to ask.
	QTest::ignoreMessage(QtWarningMsg, ENDED);
	volume.setOutputLevel(0.3);
	PEER->hangUp();
	QTRY_VERIFY(!volume.outputCanSetLevel());
	volume.setOutputLevel(0.4);
	settle();
}

void TestSophiaServices::actsFromQml() { // NOLINT
	auto engine = QQmlEngine();
	auto component = QQmlComponent(&engine);
	component.setData(
	    "import QtQml\n"
	    "import Quickshell.Services.Sophia\n"
	    "QtObject {\n"
	    "  property bool can: SophiaVolume.outputCanSetLevel && SophiaVolume.outputDevices.length === 2\n"
	    "  function choose() { SophiaVolume.setOutputDevice(SophiaVolume.outputDevices[0].id) }\n"
	    "}\n",
	    QUrl()
	);
	auto object = std::unique_ptr<QObject>(component.create());
	QVERIFY2(object != nullptr, qPrintable(component.errorString()));
	start();
	PEER->publish(sound(420));
	QTRY_VERIFY(object->property("can").toBool());
	QMetaObject::invokeMethod(object.get(), "choose");
	QTRY_COMPARE(PEER->actions.size(), 1);
	QCOMPARE(last(), (QList<quint32> {1, CHOOSE, OUT, 3, 0}));
}

QTEST_MAIN(TestSophiaServices);
