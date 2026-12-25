// The side of multiplayer that joined a server.

#include "world.h"

#include <algorithm>

constexpr double TRY_INTERVAL = 0.5; // seconds between two packets as long as nobody answers
constexpr size_t PUPPETS_MAX = 512;
constexpr int MALFORMED_MAX = 20;

// aircraft that this computer flies, or -1
static int _own_index(const World& world) {
	const int i = player_index(world);
	return i == -1 || world.aircrafts[i].is_remote ? -1 : i;
}

///////////////////////////// begin and end /////////////////////////////

static void _hello_send(Network& net) {
	auto& self = net.client;
	self.last_try = net.time;
	if (self.cookie == 0) {
		net_packet_send(net, self.address, NetPacketKind::HELLO, [&](NetStream& stream) {
			uint16_t version = NET_VERSION;
			net_sync(stream, version);
			net_sync(stream, self.salt);
		}, NET_ADDRESS_PROOF_SIZE);
	} else {
		net_packet_send(net, self.address, NetPacketKind::JOIN, [&](NetStream& stream) {
			net_sync(stream, self.salt);
			net_sync(stream, self.cookie);
			net_sync(stream, net.options.name, NET_NAME_MAX);
		});
	}
}

void net_client_leave(World& world, mu::StrView reason) {
	auto& net = world.network;
	const bool was_client = net_is_client(net);
	if (net.client.cookie != 0) {
		net_bye_send(net, net.client.address, net.client.cookie, "");
	}
	if (was_client) {
		while (!net.puppets.empty()) {
			net_puppet_remove(world, net.puppets.back().net_id);
		}
		net_environment_apply(world, net.client.environment);
		world.settings.traffic = net.client.traffic;
	}
	net_socket_close(net.link.socket);
	net.role = NetRole::NONE;
	net.shots.clear();
	net.players.clear();
	net.player = 0;
	net.chat.is_open = false;
	net.error = reason;
	net.link.delayed.clear();
	if (!reason.empty()) {
		mu::log_warning("left the server: {}", reason);
		message_show(world, mu::str_tmpf("Left the server: {}", reason));
	}
}

// the world becomes the one of the server
static void _handle_welcome(World& world, const NetWelcome& welcome) {
	auto& net = world.network;
	const auto it = world.scenery_templates.find(welcome.scenery);
	if (it == world.scenery_templates.end()) {
		net.client.leaves = mu::str_format("you don't have its scenery '{}'", welcome.scenery);
		return;
	}
	if (!net_is_client(net)) { // the server may load another one later
		net.client.environment = net_environment_of(world);
		net.client.traffic = world.settings.traffic;
	}
	net.role = NetRole::CLIENT;
	net.player = welcome.player;
	net.puppets.clear();
	net.shots.clear();
	net.client.announced = 0;
	net.client.net_id = 0;
	net.client.clearings_known = 0;

	const auto* player = world.camera.aircraft;
	for (auto& aircraft : world.aircrafts) {
		aircraft.should_be_removed = &aircraft != player || aircraft.is_remote;
	}
	world.projectiles.clear();
	world.settings.traffic = false; // the server has it
	world.is_realistic = welcome.is_realistic; // his own setting is for the flights without this server
	world.scenery.scenery_template = it->second;
	world.scenery.should_be_loaded = true;

	// the same clouds at the same place, and things that wait for a time don't wait for one of the old clock
	world.sim.time = welcome.time;
	world.instruments.messages.clear();
	net.client.clock_offset = 0;
	net.client.clock_is_known = true;
	sim_load(world);

	if (world.scenery.ground_objs_hash != welcome.scenery_hash) {
		net.client.leaves = mu::str_format("its scenery '{}' isn't the same as yours", welcome.scenery);
		return;
	}
	if (const int i = _own_index(world); i != -1) {
		if (const auto& starts = world.scenery.start_infos; !starts.empty()) {
			// players that begin at the same place would crash, so they stand side by side if there aren't enough
			constexpr float SPACE = 50; // metres
			const int number = std::max<int>(welcome.player, 1) - 1, count = starts.size();
			auto start = starts[number % count];
			start.position += glm::vec3(transformation_matrix({}, start.attitude) * glm::vec4(SPACE * (number / count), 0, 0, 0));
			for (const auto& other : starts) {
				start = !net.options.start.empty() && other.name == net.options.start ? other : start;
			}
			aircraft_set_start(world.aircrafts[i], start);
		}
		if (welcome.is_one_team || net.options.iff_join != -1) {
			world.aircrafts[i].iff = welcome.is_one_team ? welcome.iff : net.options.iff_join;
		}
		aircraft_respawn(world, i); // no damage, and nothing that remembers the old clock
	}
}

///////////////////////////// messages /////////////////////////////

static void _handle_aircraft(World& world, const NetAircraft& message) {
	auto& net = world.network;
	if (message.player == net.player && net.player != 0) {
		if (message.token == net.client.announced) {
			net.client.net_id = message.id;
		}
		return;
	}
	if (message.id == 0 || net_puppet_find(net, message.id) || net.puppets.size() >= PUPPETS_MAX) {
		return;
	}
	const AircraftTemplate* aircraft_template;
	if (const auto it = world.aircraft_templates.find(message.name); it != world.aircraft_templates.end()) {
		aircraft_template = &it->second;
	} else {
		mu::log_warning("you don't have the aircraft '{}', another one is shown", message.name);
		aircraft_template = templates_default(world.aircraft_templates, "YS-11");
		if (aircraft_template == nullptr) {
			return;
		}
	}
	net_puppet_add(world, *aircraft_template, message.id, message.player, message.state);
	if (message.damage_taken > 0) {
		net_damage_apply(world, NetDamage {
			.target = {NetRef::AIRCRAFT, message.id}, .taken = message.damage_taken, .destroyed = message.destroyed,
			.cause = DamageCause::WEAPON, .position = message.state.position,
		});
	}
}

static void _handle_shot_end(World& world, const NetShotEnd& end) {
	auto& net = world.network;
	const auto known = std::find_if(net.shots.begin(), net.shots.end(), [&](const auto& shot) { return shot.id == end.id; });
	const bool is_own = end.player == net.player && net.player != 0;
	const auto id = is_own ? end.token : known == net.shots.end() ? 0 : known->projectile;
	if (!is_own && known != net.shots.end()) {
		net.shots.erase(known);
	}
	if (const int i = world_find_projectile(world, id); i != -1) { // else it hit the same here already
		const auto& projectile = world.projectiles[i];
		world.weapon_events.push_back(WeaponEvent {
			.kind = WeaponEventKind::EXPLODED,
			.weapon = projectile.kind,
			.hit = end.hit,
			.time = world.sim.time,
			.projectile = projectile.id,
			.shooter = projectile.shooter,
			.position = end.position,
			.velocity = projectile.velocity,
		});
		world.projectiles.erase(world.projectiles.begin() + i);
	}
}

static void _handle_ground_obj(World& world, const NetGroundObj& message) {
	constexpr int GROUND_OBJS_MAX = 5000;
	const auto it = world.ground_obj_templates.find(message.name);
	if (it == world.ground_obj_templates.end()) {
		mu::log_error("the server has a '{}', which isn't here", message.name);
		return;
	}
	if (message.index < (uint32_t) GROUND_OBJ_NEW || (int) message.index < 0 || world.ground_objs.size() >= GROUND_OBJS_MAX
		|| net_ref_find(world, {NetRef::GROUND_OBJECT, message.index}) != 0) {
		return;
	}
	auto& self = world.ground_objs.emplace_back(ground_obj_new(it->second, glm::translate(message.position) * glm::mat4_cast(message.orientation)));
	self.scenery_index = message.index;
	self.spawn.name = message.name;
	self.spawn.tag = message.tag;
	self.spawn.iff = message.iff;
	ground_obj_load(self); // its damage comes next
}

static void _handle_ground_pose(World& world, const NetGroundPose& pose) {
	constexpr float JUMP = 50, JUMP_WITHOUT_PATH = 1; // metres
	const int i = world_find_ground_obj(world, net_ref_find(world, {NetRef::GROUND_OBJECT, pose.index}));
	const float length = glm::length(pose.front);
	if (i == -1 || length < 0.5f || pose.path_next > world.ground_objs[i].motion.path.size()) {
		return;
	}
	auto& self = world.ground_objs[i];
	self.motion.path_next = pose.path_next;
	self.speed = pose.speed;
	// both go the same way, so there is little to correct, and what stands on a deck doesn't like jumps
	// shortcut: without a path the front follows only when it's a metre away, send its turn rate when that looks odd
	const auto error = pose.position - self.translation;
	if (glm::length(error) > (self.motion.path.empty() ? JUMP_WITHOUT_PATH : JUMP)) {
		const auto front = pose.front / length;
		self.translation = pose.position;
		self.angles = { .up = normalize_or_zero(self.angles.up - glm::dot(self.angles.up, front) * front), .front = front };
	} else {
		self.translation += error * 0.05f;
	}
}

static void _handle_message(World& world, NetMessage kind, NetStream& stream) {
	auto& net = world.network;
	if (!net_is_client(net) && kind != NetMessage::WELCOME) {
		return;
	}
	switch (kind) {
	case NetMessage::WELCOME:     net_read<NetWelcome>(stream, [&](const auto& message) { _handle_welcome(world, message); }); break;
	case NetMessage::ENVIRONMENT: net_read<NetEnvironment>(stream, [&](const auto& message) { net_environment_apply(world, message); }); break;
	case NetMessage::AIRCRAFT:    net_read<NetAircraft>(stream, [&](const auto& message) { _handle_aircraft(world, message); }); break;
	case NetMessage::SHOT:        net_read<NetShot>(stream, [&](const auto& message) { net_shot_apply(world, message); }); break;
	case NetMessage::SHOT_END:    net_read<NetShotEnd>(stream, [&](const auto& message) { _handle_shot_end(world, message); }); break;
	case NetMessage::DAMAGE:      net_read<NetDamage>(stream, [&](const auto& message) { net_damage_apply(world, message); }); break;
	case NetMessage::PLAYERS:     net_read<mu::Vec<NetPlayer>>(stream, [&](const auto& message) { net.players = message; }); break;
	case NetMessage::CHAT:        net_read<NetChat>(stream, [&](const auto& message) { net_chat_show(world, message); }); break;
	case NetMessage::GROUND_POSE: net_read<NetGroundPose>(stream, [&](const auto& message) { _handle_ground_pose(world, message); }); break;
	case NetMessage::GROUND_OBJ:  net_read<NetGroundObj>(stream, [&](const auto& message) { _handle_ground_obj(world, message); }); break;
	case NetMessage::CLEARINGS:
		net_read<NetClearings>(stream, [&](const auto& message) { net_clearings_apply(world, message, net.client.clearings_known, nullptr); });
		break;
	case NetMessage::GROUND_OBJ_GONE:
		net_read<uint32_t>(stream, [&](const auto& index) {
			if (const int i = world_find_ground_obj(world, net_ref_find(world, {NetRef::GROUND_OBJECT, index})); i != -1) {
				world.ground_objs[i].should_be_removed = true;
			}
		});
		break;
	case NetMessage::LOADOUT:
		net_read<NetLoadout>(stream, [&](const auto& message) {
			const auto* puppet = net_puppet_find(net, message.id);
			if (const int i = puppet ? world_find_aircraft(world, puppet->aircraft) : -1; i != -1) {
				net_loadout_apply(world.aircrafts[i], message);
			}
		});
		break;
	case NetMessage::AIRCRAFT_GONE: {
		uint32_t id;
		net_sync(stream, id);
		net_puppet_remove(world, id);
		break;
	}
	case NetMessage::STATE:
		net_read<NetAircraftState>(stream, [&](const auto& state) {
			if (auto* puppet = net_puppet_find(net, state.id)) {
				net_puppet_receive(world, *puppet, state);
			}
		});
		break;
	default: // of a newer server
		break;
	}
}

static void _clock_update(World& world) {
	constexpr double JUMP = 0.5; // seconds
	auto& self = world.network.client;
	if (!net_is_client(world.network)) {
		return;
	}
	const double error = self.channel.peer_sim_time + std::max(self.channel.round_trip, 0.0f) / 2 - net_time(world);
	if (std::abs(error) > JUMP || !self.clock_is_known) {
		self.clock_offset += error;
		self.clock_is_known = true;
	} else {
		self.clock_offset += error * 0.05; // slowly, because all other aircraft move by it
	}
}

void net_client_receive(World& world, const NetAddress& from, NetPacketKind kind, NetStream& packet) {
	auto& net = world.network;
	auto& self = net.client;
	if (self.address.ip == 0 || !(from == self.address) || !self.leaves.empty()) {
		return;
	}
	if (kind == NetPacketKind::DATA) {
		if (self.cookie != 0 && net_channel_receive(self.channel, net.time, packet,
			[&world](NetMessage message, NetStream& stream) { _handle_message(world, message, stream); })) {
			_clock_update(world);
		}
		return;
	}

	uint64_t number, cookie = 0;
	mu::Str reason;
	net_sync(packet, number);
	if (kind == NetPacketKind::CHALLENGE) {
		net_sync(packet, cookie);
		if (!packet.failed && number == self.salt && self.cookie == 0 && cookie != 0) {
			self.cookie = self.channel.session = cookie;
			self.channel.last_heard = net.time;
			_hello_send(net);
		}
	} else if (kind == NetPacketKind::DENY || kind == NetPacketKind::BYE) {
		net_sync(packet, reason, NET_REASON_MAX);
		const bool is_ours = kind == NetPacketKind::DENY ? number == self.salt && !net_is_client(net) : self.cookie != 0 && number == self.cookie;
		if (!packet.failed && is_ours) {
			self.leaves = reason.empty() ? "it ended the game" : reason;
			if (kind == NetPacketKind::BYE) {
				self.cookie = 0; // it knows
			}
		}
	}
}

///////////////////////////// frame /////////////////////////////

static void _join_update(World& world) {
	auto& net = world.network;
	auto& self = net.client;
	if (net.time - self.began > NET_JOIN_TIMEOUT) {
		self.leaves = "no answer";
		return;
	}
	if (self.address.ip == 0) {
		bool found;
		uint32_t ip;
		if (!net_lookup_done(*self.lookup, found, ip)) {
			return;
		}
		if (!found || ip == 0) {
			self.leaves = "nobody knows its name";
			return;
		}
		self.address.ip = ip;
		// firewalls ask the user about programs that others could reach
		self.leaves = net_socket_open(net.link.socket, {ip >> 24 == 127 ? NET_IP_LOOPBACK : NET_IP_ANY, 0});
		if (!self.leaves.empty()) {
			return;
		}
	}
	if (net.time - self.last_try >= TRY_INTERVAL && self.channel.last_packet_in == 0) {
		_hello_send(net);
	}
}

// what happened here in this frame that the server has to know
static void _report(World& world) {
	auto& net = world.network;
	auto& self = net.client;
	const int own = _own_index(world);
	const auto id = own == -1 ? 0 : world.aircrafts[own].id;
	const auto name = own == -1 ? mu::Str() : world.aircrafts[own].aircraft_template.short_name;
	if (id != self.announced || name != self.announced_name) { // another one, or again after a crash
		self.announced = id;
		self.announced_name = name;
		self.net_id = 0;
		self.loadout.clear();
		if (own == -1) {
			net_channel_push(self.channel, NetMessage::STOP_FLYING, {}, true);
		} else {
			net_channel_send(self.channel, NetMessage::FLY, NetAircraft {
				.token = id,
				.name = name,
				.state = net_state_of(world, world.aircrafts[own]),
			});
		}
	}

	if (own != -1 && self.net_id != 0 && net.time - net.last_loadouts >= 1) {
		net.last_loadouts = net.time;
		mu::Vec<uint8_t> loadout;
		auto stream = net_stream_writer(loadout);
		auto message = net_loadout_of(world.aircrafts[own], 0);
		net_sync(stream, message);
		if (!message.items.empty() && loadout != self.loadout) {
			net_channel_push(self.channel, NetMessage::LOADOUT, loadout, true);
			self.loadout = std::move(loadout);
		}
	}

	net_clearings_send(world, self.channel, self.clearings_known);

	NetDamage crash {}; // all of this frame, one that slides over the ground has a hit in each step
	for (const auto& event : world.damage_events) {
		if (event.target == id && id != 0 && !event.from_network && event.cause != DamageCause::WEAPON && event.kind != DamageEventKind::WRECK_LANDED) {
			crash.taken += event.damage;
			crash.destroyed = crash.destroyed || event.kind == DamageEventKind::DESTROYED;
			crash.cause = event.cause;
			crash.position = event.position;
		}
	}
	if (crash.taken > 0) {
		net_channel_send(self.channel, NetMessage::SELF_DAMAGE, crash);
	}

	for (const auto& event : world.weapon_events) {
		if (event.kind == WeaponEventKind::FIRED && id != 0 && event.shooter == id) {
			net_channel_send(self.channel, NetMessage::SHOT, net_shot_of(world, event), event.weapon != WeaponKind::GUN);
		}
	}
}

void net_client_update(World& world) {
	auto& net = world.network;
	auto& self = net.client;
	if (net.role == NetRole::JOINING) {
		_join_update(world);
	} else {
		_report(world);
		if (net.time - net.last_state >= NET_STATE_INTERVAL - 0.001) {
			net.last_state = net.time;
			if (const int own = _own_index(world); own != -1) {
				net_channel_send(self.channel, NetMessage::STATE, net_state_of(world, world.aircrafts[own]), false);
			}
		}
		if (net.time - self.channel.last_heard > NET_TIMEOUT) {
			self.leaves = "it doesn't answer anymore";
		}
	}
	if (self.channel.overflowed || self.channel.malformed > MALFORMED_MAX) {
		self.leaves = "it sends nonsense";
	}
	if (!self.leaves.empty()) {
		net_client_leave(world, mu::Str(self.leaves));
		return;
	}
	if (self.channel.last_packet_in != 0 && (self.channel.has_news || net.time - self.channel.last_sent >= NET_STATE_INTERVAL - 0.001)) {
		net_channel_flush(self.channel, net.time, net_time(world), [&](const auto& packet) {
			net_link_send(net.link, net.time, self.address, packet.data(), packet.size());
		});
	}
}

void net_chat_send(World& world, mu::StrView text) {
	auto& net = world.network;
	const NetChat chat { .from = net_is_server(net) ? net.options.name : mu::Str(), .text = net_text_clean(text_to_ascii(text), NET_CHAT_MAX) };
	if (chat.text.empty()) {
		return;
	}
	if (net_is_client(net)) {
		net_channel_send(net.client.channel, NetMessage::CHAT, chat);
	} else if (net_is_server(net)) {
		net_chat_show(world, chat);
		for (auto& peer : net.server.peers) {
			net_channel_send(peer.channel, NetMessage::CHAT, chat);
		}
	}
}
