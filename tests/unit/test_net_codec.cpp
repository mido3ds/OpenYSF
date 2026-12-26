#include <cstring>
#include <limits>
#include <random>

#include "src/net_channel.h"
#include "src/net_socket.h"
#include "src/memory.h"
#include "tests/test.h"

template<typename T>
static mu::Vec<uint8_t> _write(T message) {
	mu::Vec<uint8_t> bytes;
	auto stream = net_stream_writer(bytes);
	net_sync(stream, message);
	mu_test(!stream.failed);
	return bytes;
}

template<typename T>
static T _read(const mu::Vec<uint8_t>& bytes, bool& failed) {
	T message {};
	auto stream = net_stream_reader(bytes.data(), bytes.size());
	net_sync(stream, message);
	failed = stream.failed;
	if (stream.pos > stream.size) {
		mu::panic("read behind the end");
	}
	return message;
}

static NetAircraftState _state() {
	NetAircraftState state {
		.id = 7, .time = 123.5, .position = {1000.25f, -300, 5}, .velocity = {10, -20, 200}, .acceleration = {1, 2, 3},
		.angular_velocity = {0.1f, 0, -0.5f}, .orientation = glm::angleAxis(1.0f, glm::vec3{0, 1, 0}),
		.engine_speed = 0.8f, .iff = 2, .smoke_on = true, .broken = (uint8_t) AircraftPart::GEAR, .weapon = WeaponKind::AIM9,
	};
	state.controls.gear.command = 1;
	state.controls.elevator = -0.5f;
	state.turrets = {{3, -0.5f}, {-3, 1}};
	return state;
}

TEST_SUITE(test_net_codec_round_trip) {
	bool failed;
	const auto state = _read<NetAircraftState>(_write(_state()), failed);
	mu_test(!failed);
	mu_test(state.id == 7 && state.time == 123.5 && state.position == glm::vec3(1000.25f, -300, 5));
	mu_test(glm::distance(state.velocity, {10, -20, 200}) < 0.01f);
	mu_test(glm::distance(state.angular_velocity, {0.1f, 0, -0.5f}) < 0.01f);
	mu_test(std::abs(glm::dot(state.orientation, _state().orientation)) > 0.9999f);
	mu_test(state.controls.gear.command == 1 && std::abs(state.controls.elevator + 0.5f) < 0.01f);
	mu_test(state.iff == 2 && state.smoke_on && !state.on_ground && state.broken == (uint8_t) AircraftPart::GEAR && state.weapon == WeaponKind::AIM9);
	mu_test(state.turrets.size() == 2 && glm::distance(state.turrets[1], {-3, 1}) < 0.001f);

	const auto aircraft = _read<NetAircraft>(_write(NetAircraft { .id = 3, .player = 2, .token = 9, .name = "F-1", .damage_taken = 4, .state = _state() }), failed);
	mu_test(!failed && aircraft.id == 3 && aircraft.player == 2 && aircraft.token == 9 && aircraft.name == "F-1" && aircraft.damage_taken == 4);

	const auto shot = _read<NetShot>(_write(NetShot {
		.id = 1, .token = 2, .player = 3, .shooter = {NetRef::AIRCRAFT, 4}, .target = {NetRef::GROUND_OBJECT, 5}, .kind = WeaponKind::AGM65,
		.time = 6, .position = {7, 8, 9}, .velocity = {1, 2, 300}, .speed_max = 400, .turn_rate = 1, .seeker_angle = 0.5f,
	}), failed);
	mu_test(!failed && shot.shooter.id == 4 && shot.target.kind == NetRef::GROUND_OBJECT && shot.kind == WeaponKind::AGM65);

	const auto players = _read<mu::Vec<NetPlayer>>(_write(mu::Vec<NetPlayer> {
		{ .id = 1, .name = "one", .iff = 1, .aircraft = 5, .ping = 30, .kills = 2, .deaths = 1 }, { .id = 2, .name = "two" },
	}), failed);
	mu_test(!failed && players.size() == 2 && players[0].kills == 2 && players[1].name == "two");

	const auto environment = _read<NetEnvironment>(_write(NetEnvironment {
		.wind = {1, 0, 2}, .hour = 21, .visibility = 5000, .turbulence = 0.5f, .clouds = {CloudLayer {}}, .overstress = true,
	}), failed);
	mu_test(!failed && environment.hour == 21 && environment.clouds.size() == 1 && environment.overstress && !environment.mid_air_collision);

	const auto welcome = _read<NetWelcome>(_write(NetWelcome { .player = 2, .scenery = "FIELD", .is_realistic = true, .iff = 1 }), failed);
	mu_test(!failed && welcome.player == 2 && welcome.scenery == "FIELD" && welcome.is_realistic && !welcome.is_one_team && welcome.iff == 1);

	auto bytes = _write(NetEnvironment { .hour = 12 }); // after the wind
	const float before_midnight = -12;
	memcpy(bytes.data() + 3 * sizeof(float), &before_midnight, sizeof(float));
	_read<NetEnvironment>(bytes, failed);
	mu_test(failed);
}

TEST_SUITE(test_net_codec_refuses_nonsense) {
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	for (const float bad : {nan, inf, -inf, 1e30f}) {
		mu::Vec<uint8_t> bytes(4);
		memcpy(bytes.data(), &bad, 4);
		auto stream = net_stream_reader(bytes.data(), bytes.size());
		float value = 5;
		net_sync(stream, value, 1000);
		mu_test(stream.failed && value == 0);
	}
	for (const double bad : {(double) nan, (double) inf, 1e300, -1e10}) { // a clock that no step can move
		mu::Vec<uint8_t> bytes(8);
		memcpy(bytes.data(), &bad, 8);
		auto stream = net_stream_reader(bytes.data(), bytes.size());
		double time = 5;
		net_sync(stream, time);
		mu_test(stream.failed && time == 0);
	}

	// each message that ends too early
	const auto check = [](const mu::Vec<uint8_t>& bytes, auto message) {
		bool all_failed = true;
		for (size_t size = 0; size < bytes.size(); size++) {
			auto stream = net_stream_reader(bytes.data(), size);
			net_sync(stream, message);
			all_failed = all_failed && stream.failed && stream.pos <= size;
		}
		mu_test(all_failed);
	};
	check(_write(_state()), NetAircraftState {});
	check(_write(NetChat { .from = "a", .text = "hello" }), NetChat {});
	check(_write(NetWelcome { .player = 1, .scenery = "FIELD" }), NetWelcome {});
	check(_write(mu::Vec<NetPlayer> { { .id = 1, .name = "one" } }), mu::Vec<NetPlayer> {});

	mu_test(net_text_clean("  \x01hi\x1b[31m \n", 16) == "hi[31m");
	mu_test(net_text_clean("\xff\xfe\x01", 16, "Pilot") == "Pilot");
	mu_test(net_text_clean(mu::Str(1000, 'x'), 16).size() == 16);
}

static bool _is_sane(const NetAircraftState& state) {
	const auto finite = [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
	return finite(state.position) && finite(state.velocity) && finite(state.acceleration) && finite(state.angular_velocity)
		&& state.turrets.size() <= NET_TURRETS_MAX && std::isfinite(state.time) && std::abs(glm::length(state.orientation) - 1) < 0.01f && state.weapon <= WeaponKind::NONE && state.broken <= AIRCRAFT_PARTS_ALL;
}

TEST_SUITE(test_net_codec_fuzz) {
	std::mt19937 random(test_fuzz_seed());
	const auto valid = std::vector<mu::Vec<uint8_t>> {
		_write(_state()), _write(NetAircraft { .id = 1, .name = "PLANE", .state = _state() }),
		_write(NetEnvironment { .visibility = 1000, .clouds = {CloudLayer {}, CloudLayer {}} }),
		_write(NetLoadout { .id = 1, .items = {{WeaponKind::AIM9, 2}} }), _write(mu::Vec<NetPlayer> { { .id = 1, .name = "one" } }),
	};
	int bad = 0;
	const auto check = [&bad](bool ok) { bad += !ok; };
	for (int i = 0; i < 30000 * test_fuzz_factor(); i++) {
		// noise, or a real message with some bytes changed
		mu::Vec<uint8_t> bytes = i % 3 ? valid[random() % valid.size()] : mu::Vec<uint8_t>(random() % 300);
		for (auto& byte : bytes) {
			if (i % 3 == 0 || random() % 20 == 0) {
				byte = random();
			}
		}
		bytes.resize(random() % 4 ? bytes.size() : random() % (bytes.size() + 1));
		bytes.shrink_to_fit(); // so that a sanitizer sees the first byte too much

		bool failed;
		const auto state = _read<NetAircraftState>(bytes, failed);
		check(failed || _is_sane(state));
		const auto aircraft = _read<NetAircraft>(bytes, failed);
		check(failed || (_is_sane(aircraft.state) && aircraft.name.size() <= NET_FILE_NAME_MAX));
		check(_read<NetLoadout>(bytes, failed).items.size() <= NET_HARDPOINTS_MAX);
		check(_read<mu::Vec<NetPlayer>>(bytes, failed).size() <= NET_PLAYERS_MAX);
		check(_read<NetEnvironment>(bytes, failed).clouds.size() <= NET_CLOUDS_MAX);
		check(_read<NetChat>(bytes, failed).text.size() <= NET_CHAT_MAX);
		_read<NetShot>(bytes, failed);
		_read<NetShotEnd>(bytes, failed);
		_read<NetDamage>(bytes, failed);
		_read<NetWelcome>(bytes, failed);
		_read<NetGroundPose>(bytes, failed);
		check(_read<NetClearings>(bytes, failed).size() <= NET_CLEARINGS_MAX);
		memory_reset_tmp();
	}
	mu_test(bad == 0);
}

// two channels with a bad network between them
struct Pipe {
	NetChannel a, b;
	std::mt19937 random {1};
	double now = 0;
	struct Packet { double time; bool to_b; mu::Vec<uint8_t> bytes; };
	mu::Vec<Packet> packets;
	float loss = 0, latency = 0, jitter = 0;
	mu::Vec<mu::Str> got; // by b
	size_t longest = 0;
	int others = 0;

	void send(NetChannel& from) {
		net_channel_flush(from, now, now, [&](const auto& packet) {
			longest = std::max(longest, packet.size());
			const auto part = [&] { return (random() % 1000) / 1000.0f; };
			if (part() >= loss) {
				packets.push_back({now + latency + part() * jitter, &from == &a, mu::Vec<uint8_t>(packet.begin(), packet.end())});
			}
		});
	}

	void advance() {
		now += 0.05;
		send(a);
		send(b);
		std::stable_sort(packets.begin(), packets.end(), [](const auto& x, const auto& y) { return x.time < y.time; });
		while (!packets.empty() && packets[0].time <= now) {
			auto packet = packets[0];
			packets.erase(packets.begin());
			auto stream = net_stream_reader(packet.bytes.data() + 5, packet.bytes.size() - 5); // after magic and kind
			net_channel_receive(packet.to_b ? b : a, now, stream, [&](NetMessage kind, NetStream& content) {
				others += kind != NetMessage::CHAT;
				NetChat chat {};
				net_sync(content, chat);
				got.push_back(chat.text);
			});
		}
		memory_reset_tmp();
	}
};

TEST_SUITE(test_net_channel_survives_a_bad_network) {
	Pipe pipe { .loss = 0.3f, .latency = 0.1f, .jitter = 0.1f };
	pipe.a.session = pipe.b.session = 42;
	for (int i = 0; i < 400; i++) {
		if (i < 200) {
			net_channel_send(pipe.a, NetMessage::CHAT, NetChat { .text = mu::str_format("line {} {}", i, mu::Str(80, 'x')) });
		}
		pipe.advance();
	}
	mu_test(pipe.got.size() == 200); // each once and in its order
	int wrong = 0;
	for (int i = 0; i < 200; i++) {
		wrong += !pipe.got[i].starts_with(mu::str_format("line {} ", i));
	}
	mu_test(wrong == 0 && pipe.others == 0 && pipe.longest <= NET_PACKET_MAX);
	mu_test(pipe.a.unconfirmed.empty() && !pipe.a.overflowed);
	mu_test(pipe.a.malformed == 0 && pipe.b.malformed == 0);
	mu_test(pipe.a.round_trip > 0.15f && pipe.a.round_trip < 0.45f);
}

TEST_SUITE(test_net_channel_gives_up_without_an_answer) {
	Pipe pipe { .loss = 1 };
	for (int i = 0; i < 10000 && !pipe.a.overflowed; i++) {
		net_channel_send(pipe.a, NetMessage::CHAT, NetChat { .text = "hello" });
		net_channel_send(pipe.a, NetMessage::CHAT, NetChat { .text = "hello" }, false);
	}
	mu_test(pipe.a.overflowed);
	mu_test(pipe.a.unconfirmed.size() <= NET_UNCONFIRMED_MAX && pipe.a.unreliable.size() <= NET_UNRELIABLE_MAX);
}

TEST_SUITE(test_net_channel_ignores_strangers_and_garbage) {
	NetChannel a { .session = 1 }, b { .session = 2 };
	mu::Vec<uint8_t> packet;
	net_channel_send(a, NetMessage::CHAT, NetChat { .text = "hello" });
	net_channel_flush(a, 1, 1, [&](const auto& bytes) { packet.assign(bytes.begin(), bytes.end()); });
	const auto receive = [&](mu::Vec<uint8_t> bytes) {
		int messages = 0;
		auto stream = net_stream_reader(bytes.data() + 5, bytes.size() - 5);
		net_channel_receive(b, 1, stream, [&](NetMessage, NetStream& content) {
			messages++;
			NetAircraft aircraft {};
			net_sync(content, aircraft);
		});
		return messages;
	};
	mu_test(receive(packet) == 0); // another session
	b.session = 1;
	mu_test(receive(packet) == 1);
	mu_test(receive(packet) == 0); // again

	std::mt19937 random(test_fuzz_seed());
	int bad = 0;
	for (int i = 0; i < 20000; i++) {
		auto bytes = packet;
		bytes.resize(5 + random() % 200);
		for (size_t k = 13; k < bytes.size(); k++) { // after the session
			if (k > packet.size() || random() % 4 == 0) {
				bytes[k] = random();
			}
		}
		b.last_packet_in = 0;
		receive(bytes);
		bad += !b.unconfirmed.empty() || !std::isfinite(b.round_trip);
		memory_reset_tmp();
	}
	mu_test(bad == 0);
}

TEST_SUITE(test_net_addresses) {
	uint32_t ip;
	mu_test(net_ip_parse("127.0.0.1", ip) && ip == NET_IP_LOOPBACK);
	mu_test(net_ip_parse("0.0.0.0", ip) && ip == NET_IP_ANY);
	for (const auto bad : {"", "1.2.3", "1.2.3.4.5", "256.0.0.1", "a.b.c.d", "1.2.3.4x"}) {
		mu_test(!net_ip_parse(bad, ip));
	}
	mu::Str host;
	uint16_t port = 7;
	mu_test(net_host_parse("example.org", host, port) && host == "example.org" && port == 7);
	mu_test(net_host_parse("localhost:123", host, port) && host == "localhost" && port == 123);
	for (const auto bad : {"", ":5", "host:", "host:0x5", "host:99999"}) {
		mu_test(!net_host_parse(bad, host, port));
	}
}

#ifdef __EMSCRIPTEN__
TEST_SUITE(test_net_browser) {
	NetSocket socket;
	mu_test(net_socket_open(socket, {NET_IP_LOOPBACK, 0}) == "this page has no server to play at" && socket.handle == -1); // here is no page.js
	bool found = false;
	uint32_t ip;
	mu_test(net_lookup_done(*net_lookup_start("page"), found, ip) && found); // nobody looks for names
}
#endif

TEST_SUITE(test_net_sockets) {
	TEST_NEEDS_SOCKETS();
	NetSocket a, b, c;
	mu_test(net_socket_open(a, {NET_IP_LOOPBACK, 0}).empty());
	mu_test(net_socket_open(b, {NET_IP_LOOPBACK, 0}).empty());
	mu_test(!net_socket_open(c, {NET_IP_LOOPBACK, net_socket_port(a)}).empty()); // somebody has that port
	uint8_t data[16];
	NetAddress from;
	mu_test(net_socket_receive(b, from, data, sizeof(data)) == 0); // doesn't wait
	net_socket_send(a, {NET_IP_LOOPBACK, net_socket_port(b)}, (const uint8_t*) "hello", 5);
	size_t size = 0;
	for (int i = 0; i < 1000 && size == 0; i++) {
		size = net_socket_receive(b, from, data, sizeof(data));
	}
	mu_test(size == 5 && memcmp(data, "hello", 5) == 0);
	mu_test(from == (NetAddress {NET_IP_LOOPBACK, net_socket_port(a)}));
	net_socket_close(a);
	net_socket_close(b);
	mu_test(a.handle == -1);
}
