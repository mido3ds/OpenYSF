#include "world.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <utility>

///////////////////////////// random numbers and budgets /////////////////////////////

uint64_t net_random() {
	static std::random_device device; // of the system, nobody can guess the next one
	return (uint64_t) device() << 32 | device();
}

// SipHash-2-4, https://www.aumasson.jp/siphash/siphash.pdf
uint64_t net_hash(const uint64_t key[2], const mu::Vec<uint8_t>& data) {
	uint64_t v0 = key[0] ^ 0x736f6d6570736575, v1 = key[1] ^ 0x646f72616e646f6d;
	uint64_t v2 = key[0] ^ 0x6c7967656e657261, v3 = key[1] ^ 0x7465646279746573;
	const auto rotate = [](uint64_t x, int bits) { return x << bits | x >> (64 - bits); };
	const auto rounds = [&](int count) {
		for (int i = 0; i < count; i++) {
			v0 += v1; v1 = rotate(v1, 13); v1 ^= v0; v0 = rotate(v0, 32);
			v2 += v3; v3 = rotate(v3, 16); v3 ^= v2;
			v0 += v3; v3 = rotate(v3, 21); v3 ^= v0;
			v2 += v1; v1 = rotate(v1, 17); v1 ^= v2; v2 = rotate(v2, 32);
		}
	};
	uint64_t word = 0;
	for (size_t i = 0; i < data.size(); i++) {
		word |= (uint64_t) data[i] << (8 * (i % 8));
		if (i % 8 == 7) {
			v3 ^= word;
			rounds(2);
			v0 ^= word;
			word = 0;
		}
	}
	word |= (uint64_t) data.size() << 56;
	v3 ^= word;
	rounds(2);
	v0 ^= word;
	v2 ^= 0xff;
	rounds(4);
	return v0 ^ v1 ^ v2 ^ v3;
}

bool net_budget_take(NetBudget& self, double now, float rate, float burst) {
	self.used = std::max(self.used - (float) (now - self.time) * rate, 0.0f);
	self.time = now;
	if (self.used + 1 > burst) {
		return false;
	}
	self.used++;
	return true;
}

///////////////////////////// options /////////////////////////////

NetOptions net_options_from_cfg(mu::StrView file_path) {
	NetOptions self;
	std::error_code err;
	if (!std::filesystem::exists(file_path, err)) {
		return self; // the others are about flying
	}
	const auto cfg = datmap_from_dat_file(file_path);
	const auto get_str = [&cfg](const char* key) { // "in quotes"
		auto str = datmap_get_str(cfg, key);
		std::erase(str, '"');
		return str;
	};
	// PORTNUMBER 7915
	float port = 0;
	if (datmap_get_floats(cfg, "PORTNUMBER", {&port}) && port >= 1 && port <= 65535) {
		self.port = port;
	}
	// DEFAULTUSR "USERNAME"
	if (const auto name = net_text_clean(text_to_ascii(get_str("DEFAULTUSR")), NET_NAME_MAX); !name.empty() && name != "USERNAME") {
		self.name = name;
	}
	// DEFAULTHST ""
	self.host = get_str("DEFAULTHST");
	// DISABLCHAT FALSE
	self.chat = !datmap_get_bool(cfg, "DISABLCHAT", false);
	// MLTCONNLMT 0
	float limit = 0;
	datmap_get_floats(cfg, "MLTCONNLMT", {&limit});
	self.same_address_max = clamp(limit, 0.0f, (float) NET_PLAYERS_MAX);
	// SHWUSRNAME 4000
	datmap_get_floats(cfg, "SHWUSRNAME", {&self.name_distance});
	// DEFIFFSRVR 1
	// DEFIFFCLNT 0
	const auto get_iff = [&cfg](const char* key, int& out) {
		if (float iff; datmap_get_floats(cfg, key, {&iff}) && iff >= 0 && iff <= 3) {
			out = iff;
		}
	};
	get_iff("DEFIFFSRVR", self.iff_host);
	get_iff("DEFIFFCLNT", self.iff_join);
	// WELCOMEMSG TRUE
	const auto message_path = std::filesystem::path(file_path).replace_filename("netwelcomemsg.txt");
	if (std::ifstream file(message_path); file && datmap_get_bool(cfg, "WELCOMEMSG", false)) {
		constexpr size_t LINES_MAX = 10;
		for (std::string line; self.welcome.size() < LINES_MAX && std::getline(file, line);) {
			if (auto text = net_text_clean(text_to_ascii(line), NET_CHAT_MAX); !text.empty()) {
				self.welcome.push_back(std::move(text));
			}
		}
	}
	return self;
}

///////////////////////////// packets without a channel /////////////////////////////

void net_packet_send(Network& self, const NetAddress& to, NetPacketKind kind, const std::function<void(NetStream&)>& write, size_t size_min) {
	mu::Vec<uint8_t> packet(mu::memory::tmp());
	auto stream = net_stream_writer(packet);
	uint32_t magic = NET_MAGIC;
	auto kind_number = (uint8_t) kind;
	net_sync(stream, magic);
	net_sync(stream, kind_number);
	write(stream);
	packet.resize(std::max(packet.size(), size_min));
	net_link_send(self.link, self.time, to, packet.data(), packet.size());
}

// the last packets that they get
void net_bye_send(Network& self, const NetAddress& to, uint64_t session, mu::StrView reason) {
	constexpr int TIMES = 3; // nobody confirms it
	const float latency = std::exchange(self.link.latency, 0.0f), jitter = std::exchange(self.link.jitter, 0.0f); // the socket is closed after that
	for (int i = 0; i < TIMES; i++) {
		net_packet_send(self, to, NetPacketKind::BYE, [&](NetStream& stream) {
			mu::Str text(reason);
			net_sync(stream, session);
			net_sync(stream, text, NET_REASON_MAX);
		});
	}
	self.link.latency = latency;
	self.link.jitter = jitter;
}

///////////////////////////// begin and end /////////////////////////////

// forget everything but what the user chose
static void _reset(Network& self, NetRole role, const NetOptions& options) {
	net_socket_close(self.link.socket);
	const auto socketless = NetLink { .loss = self.link.loss, .latency = self.link.latency, .jitter = self.link.jitter };
	const double time = self.time;
	auto log = std::move(self.chat.log);
	self = Network {};
	self.role = role;
	self.options = options;
	self.options.name = net_text_clean(text_to_ascii(options.name), NET_NAME_MAX, "Pilot");
	self.link = socketless;
	self.time = time;
	self.chat.log = std::move(log);
}

mu::Str net_host(World& world, const NetOptions& options) {
	auto& self = world.network;
	net_leave(world);
	replay_stop(world); // the others don't wait
#ifdef __EMSCRIPTEN__
	return "a browser can't host a game"; // nobody could reach it
#endif

	NetAddress address { .port = options.port };
	if (!net_ip_parse(options.bind, address.ip)) {
		return mu::str_format("'{}' isn't an address of this computer like 127.0.0.1 or 0.0.0.0", options.bind);
	}
	NetSocket socket;
	if (auto error = net_socket_open(socket, address); !error.empty()) {
		return error;
	}

	_reset(self, NetRole::SERVER, options);
	self.link.socket = socket;
	self.options.port = net_socket_port(socket);
	self.server.secret[0] = net_random();
	self.server.secret[1] = net_random();
	self.server.scenery_loads = world.scenery.loads;
	if (!options.dedicated) {
		self.player = 1;
		self.players.push_back(NetPlayer { .id = 1, .name = self.options.name });
	}
	const bool has_team = world.mission.is_running || world.mode.is_running; // the enemies of that one are there
	if (const int i = player_index(world); i != -1 && options.iff_host != -1 && !has_team) {
		world.aircrafts[i].iff = options.iff_host;
	}
	world.sim.paused = false;
	mu::log_info("server at {}{}", net_address_str({address.ip, self.options.port}),
		address.ip == NET_IP_LOOPBACK ? ", only this computer can join, --bind 0.0.0.0 lets others in" : "");
	return {};
}

mu::Str net_join(World& world, const NetOptions& options) {
	auto& self = world.network;
	net_leave(world);
	replay_stop(world);

	mu::Str host;
	uint16_t port = options.port;
	if (!net_host_parse(options.host, host, port) || port == 0) {
		return mu::str_format("'{}' isn't the address of a server", options.host);
	}
	_reset(self, NetRole::JOINING, options);
	self.client.lookup = net_lookup_start(host);
	self.client.address.port = port;
	self.client.salt = net_random();
	self.client.began = self.time;
	self.client.last_try = -INFINITY;
	mu::log_info("join {}:{}", host, port);
	return {};
}

void net_leave(World& world) {
	auto& self = world.network;
	if (net_is_server(self)) {
		net_server_leave(world, "the server was closed");
	} else if (self.role != NetRole::NONE) {
		net_client_leave(world, "");
	}
}

const NetPlayer* net_player_find(const World& world, uint8_t id) {
	for (const auto& player : world.network.players) {
		if (player.id == id) {
			return &player;
		}
	}
	return nullptr;
}

///////////////////////////// chat /////////////////////////////

void net_chat_show(World& world, const NetChat& chat) {
	constexpr size_t LOG_MAX = 100;
	const auto line = chat.from.empty() ? chat.text : mu::str_format("{}: {}", chat.from, chat.text);
	auto& log = world.network.chat.log;
	if (log.size() >= LOG_MAX) {
		log.erase(log.begin());
	}
	log.push_back(line);
	message_show(world, line);
	mu::log_info("{}", line);
}

void net_message_show(World& world, mu::StrView text, double seconds) {
	message_show(world, text, seconds);
	if (net_is_server(world.network)) {
		for (auto& peer : world.network.server.peers) {
			net_channel_send(peer.channel, NetMessage::CHAT, NetChat { .text = net_text_clean(text, NET_CHAT_MAX) });
		}
	}
}

void net_chat_open(World& world) {
	auto& self = world.network;
	if (net_is_server(self) || net_is_client(self)) {
		self.chat.is_open = true;
		self.chat.line.clear();
		SDL_StartTextInput(world.sdl_window);
	}
}

bool net_chat_event(World& world, const SDL_Event& event) {
	auto& self = world.network.chat;
	if (!self.is_open) {
		return false;
	}
	if (event.type == SDL_EVENT_TEXT_INPUT) {
		for (const char c : text_to_ascii(event.text.text)) {
			if (c >= 0x20 && c < 0x7F && self.line.size() < NET_CHAT_MAX) {
				self.line += c;
			}
		}
		return true;
	}
	if (event.type != SDL_EVENT_KEY_DOWN) {
		return false; // who lets a key go doesn't hold it anymore
	}
	switch (event.key.key) {
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		if (!self.line.empty()) {
			self.last_line = self.line;
			net_chat_send(world, self.line);
		}
		self.is_open = false;
		break;
	case SDLK_ESCAPE:
		self.is_open = false;
		break;
	case SDLK_BACKSPACE:
		if (!self.line.empty()) {
			self.line.pop_back();
		}
		break;
	case SDLK_UP:
		self.line = self.last_line; // the manual says that it comes back
		break;
	}
	return true;
}

///////////////////////////// frame /////////////////////////////

namespace sys {

	void network_receive(World& world) {
		DEF_SYSTEM

		auto& self = world.network;
		constexpr int PACKETS_MAX = 4096; // the rest waits, or gets lost
		uint8_t data[NET_PACKET_MAX + 1];
		NetAddress from;
		for (int i = 0; i < PACKETS_MAX && self.link.socket.handle != -1; i++) {
			const size_t size = net_socket_receive(self.link.socket, from, data, sizeof(data));
			if (size == 0) {
				break;
			}
			auto packet = net_stream_reader(data, size);
			uint32_t magic;
			uint8_t kind;
			net_sync(packet, magic);
			net_sync(packet, kind);
			if (packet.failed || magic != NET_MAGIC || size > NET_PACKET_MAX) {
				continue;
			}
			(net_is_server(self) ? net_server_receive : net_client_receive)(world, from, (NetPacketKind) kind, packet);
		}
	}

	void network_update(World& world) {
		DEF_SYSTEM

		auto& self = world.network;
		self.time += world.loop_timer.delta_time;
		if (self.role == NetRole::NONE) {
			return;
		}
		if (world.sim.paused) {
			network_receive(world); // no step does it
			world.sim.paused = self.role == NetRole::JOINING; // the others don't wait
		}

		(net_is_server(self) ? net_server_update : net_client_update)(world);
		net_link_update(self.link, self.time);
	}

	// names of the players at their aircraft, and while the user writes a line that and the list of all players
	void network_prepare_render(World& world) {
		DEF_SYSTEM

		const auto& self = world.network;
		const auto add = [&world](mu::StrView text, glm::vec2 p, float scale) {
			canvas_add(world.canvas, canvas::hud::Text {
				.text = mu::Str(text, mu::memory::tmp()),
				.p = p,
				.scale = scale,
				.color = {1, 1, 0, 1},
			});
		};
		for (const auto& puppet : self.puppets) {
			const auto* player = net_player_find(world, puppet.player);
			const int i = world_find_aircraft(world, puppet.aircraft);
			if (player == nullptr || i == -1) {
				continue;
			}
			const auto& aircraft = world.aircrafts[i];
			const auto way = aircraft_pose_shown(world, aircraft).translation
				+ glm::vec3{0, -aircraft.collision_model.radius, 0} - world.camera.position;
			const auto place = world.mats.projection_rotation * glm::vec4(way, 1);
			if (glm::length(way) > self.options.name_distance || place.w <= 0) {
				continue;
			}
			const auto p = glm::vec2(place) / place.w * 0.5f + 0.5f;
			if (p.x > 0 && p.x < 1 && p.y > 0 && p.y < 1) {
				add(player->name, p, 0.3f);
			}
		}
		if (self.role == NetRole::JOINING) {
			add("Joining the server", {0.38f, 0.85f}, 0.4f);
		}
		if (self.chat.is_open) {
			constexpr size_t WIDTH = 50; // letters, the end of a longer line is what he writes at
			const auto& line = self.chat.line;
			add(mu::str_tmpf("Say: {}_", line.substr(line.size() - std::min(line.size(), WIDTH))), {0.1f, 0.84f}, 0.4f);

			float y = 0.80f; // everybody who can read it
			for (const auto& player : self.players) {
				add(mu::str_tmpf("{} {}: {} kills, {} deaths, {} ms", player.id, player.name, player.kills, player.deaths, player.ping), {0.1f, y}, 0.3f);
				y -= 0.03f;
			}
		}
	}

} // namespace sys
