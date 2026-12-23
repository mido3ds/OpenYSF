// The side of multiplayer that others join. Whatever they send may be a lie.

#include "world.h"

#include <algorithm>
#include <utility>

constexpr double COOKIE_SECS = 30; // that a cookie is good for, at least
constexpr double PLAYERS_INTERVAL = 1, GROUND_INTERVAL = 0.5, LOADOUTS_INTERVAL = 1; // seconds
constexpr int MALFORMED_MAX = 20;
constexpr float SHOT_DISTANCE_MAX = 500; // metres, between a shot and where the server thinks that its aircraft is

///////////////////////////// players /////////////////////////////

static NetPlayer* _player(Network& net, uint8_t id) {
	for (auto& player : net.players) {
		if (player.id == id) {
			return &player;
		}
	}
	return nullptr;
}

// who flies an aircraft, null if the computer does
static NetPlayer* _player_of(Network& net, ObjectId aircraft) {
	for (auto& player : net.players) {
		if (player.aircraft == aircraft && aircraft != 0) {
			return &player;
		}
	}
	return nullptr;
}

template<typename T>
static void _tell_all(Network& net, NetMessage kind, const T& message, bool reliable = true, const NetPeer* except = nullptr) {
	for (auto& peer : net.server.peers) {
		if (&peer != except) {
			net_channel_send(peer.channel, kind, message, reliable);
		}
	}
}

static void _notice(World& world, mu::StrView text) {
	const NetChat chat { .text = net_text_clean(text, NET_CHAT_MAX) };
	net_chat_show(world, chat);
	_tell_all(world.network, NetMessage::CHAT, chat);
}

static NetAircraft _aircraft_message(Network& net, const World& world, const Aircraft& aircraft) {
	NetAircraft message {
		.id = aircraft.id,
		.name = aircraft.aircraft_template.short_name,
		.damage_taken = aircraft.damage.taken,
		.destroyed = aircraft.damage.destroyed,
		.state = net_state_of(world, aircraft),
	};
	if (const auto* player = _player_of(net, aircraft.id)) {
		message.player = player->id;
		for (const auto& peer : net.server.peers) {
			if (peer.player == player->id) {
				message.token = peer.token;
			}
		}
	}
	return message;
}

static NetGroundObj _ground_obj_message(const GroundObj& self) {
	return {
		.index = (uint32_t) self.scenery_index, .name = self.ground_obj_template.short_name, .tag = self.spawn.tag, .iff = self.spawn.iff,
		.position = self.translation, .orientation = glm::quat_cast(glm::mat3(local_euler_angles_matrix(self.angles, {}))),
	};
}

static void _damage_send(const World& world, NetPeer& peer, const GroundObj& self) {
	net_channel_send(peer.channel, NetMessage::DAMAGE, NetDamage {
		.target = net_ref_of(world, self.id), .taken = self.damage.taken, .destroyed = self.damage.destroyed,
		.cause = self.damage.cause, .position = self.translation,
	});
}

// all that somebody has to know who comes into this world
static void _welcome_send(World& world, NetPeer& peer) {
	auto& net = world.network;
	const auto* host = world.camera.aircraft;
	const int vehicle = vehicle_index(world);
	const bool is_one_team = (world.mission.is_running || world.mode.is_running) && (host || vehicle != -1);
	net_channel_send(peer.channel, NetMessage::WELCOME, NetWelcome {
		.player = peer.player,
		.time = world.sim.time,
		.scenery = world.scenery.scenery_template.name,
		.scenery_hash = world.scenery.ground_objs_hash,
		.is_realistic = world.is_realistic,
		.is_one_team = is_one_team,
		.iff = !is_one_team ? 0 : host ? host->iff : world.ground_objs[vehicle].spawn.iff,
	});
	peer.clearings_known = 0;
	net_channel_send(peer.channel, NetMessage::ENVIRONMENT, net_environment_of(world));
	for (const auto& known : net.server.known) {
		if (const int i = world_find_aircraft(world, known.id); i != -1) {
			net_channel_send(peer.channel, NetMessage::AIRCRAFT, _aircraft_message(net, world, world.aircrafts[i]));
			net_channel_send(peer.channel, NetMessage::LOADOUT, net_loadout_of(world.aircrafts[i], known.id));
		}
	}
	// a mission may take away what the scenery has, and bring something else
	mu::Vec<bool> is_there(world.scenery.num_ground_objs, false);
	for (const auto& known : net.server.known_ground) {
		const int i = world_find_ground_obj(world, known.id);
		if (known.index < GROUND_OBJ_NEW) {
			is_there[known.index] = i != -1;
		} else if (i != -1) {
			net_channel_send(peer.channel, NetMessage::GROUND_OBJ, _ground_obj_message(world.ground_objs[i]));
		}
		if (i != -1 && world.ground_objs[i].damage.taken > 0) {
			_damage_send(world, peer, world.ground_objs[i]);
		}
	}
	for (int index = 0; index < world.scenery.num_ground_objs; index++) {
		if (!is_there[index]) {
			net_channel_send(peer.channel, NetMessage::GROUND_OBJ_GONE, (uint32_t) index);
		}
	}
}

static void _puppet_remove(World& world, NetPeer& peer) {
	auto* player = _player(world.network, peer.player);
	if (player->aircraft != 0) {
		net_puppet_remove(world, player->aircraft);
		player->aircraft = 0;
	}
}

static void _peers_remove_gone(World& world) {
	auto& net = world.network;
	for (int i = 0; i < (int) net.server.peers.size(); i++) {
		auto& peer = net.server.peers[i];
		if (peer.leaves.empty()) {
			continue;
		}
		_puppet_remove(world, peer);
		net_bye_send(net, peer.address, peer.channel.session, peer.leaves);
		const auto text = mu::str_format("{} left: {}", _player(net, peer.player)->name, peer.leaves);
		std::erase_if(net.players, [&](const NetPlayer& player) { return player.id == peer.player; });
		net.server.peers.erase(net.server.peers.begin() + i);
		_notice(world, text);
		i--;
	}
}

// Ground objects that came or are gone, whatever made them. tell: the clients, else only remember them
static void _ground_objs_update(World& world, bool tell = true) {
	auto& net = world.network;
	auto& known = net.server.known_ground;
	const bool is_same = std::equal(known.begin(), known.end(), world.ground_objs.begin(), world.ground_objs.end(),
		[](const NetKnownGround& a, const GroundObj& b) { return a.id == b.id && !b.should_be_removed; });
	if (is_same) {
		return;
	}
	mu::Vec<NetKnownGround> now;
	for (auto& ground_obj : world.ground_objs) {
		if (ground_obj.should_be_removed) {
			continue;
		}
		const bool is_new = std::none_of(known.begin(), known.end(), [&](const NetKnownGround& other) { return other.id == ground_obj.id; });
		if (ground_obj.scenery_index == -1) {
			ground_obj.scenery_index = GROUND_OBJ_NEW + ground_obj.id;
		}
		if (is_new && tell) {
			_tell_all(net, NetMessage::GROUND_OBJ, _ground_obj_message(ground_obj));
		}
		now.push_back({.id = ground_obj.id, .index = ground_obj.scenery_index});
	}
	for (const auto& gone : known) {
		if (tell && std::none_of(now.begin(), now.end(), [&](const NetKnownGround& other) { return other.id == gone.id; })) {
			_tell_all(net, NetMessage::GROUND_OBJ_GONE, (uint32_t) gone.index);
		}
	}
	known = std::move(now);
}

// everybody has to load another scenery
static void _scenery_update(World& world) {
	auto& net = world.network;
	auto& self = net.server;
	if (self.scenery_loads == world.scenery.loads) {
		return;
	}
	self.scenery_loads = world.scenery.loads;
	self.known.clear(); // they are sent again
	self.known_ground.clear();
	_ground_objs_update(world, false); // it's a part of the welcome
	net.shots.clear();
	for (auto& peer : self.peers) {
		_puppet_remove(world, peer); // they come back when they are there
		_welcome_send(world, peer);
	}
}

///////////////////////////// join /////////////////////////////

// Only who gets the packets of an address can know it, so nobody can join in the name of another one.
static uint64_t _cookie(const Network& net, const NetAddress& address, uint64_t salt, uint64_t period) {
	mu::Vec<uint8_t> data(mu::memory::tmp());
	auto stream = net_stream_writer(data);
	auto ip = address.ip;
	auto port = address.port;
	net_sync(stream, ip);
	net_sync(stream, port);
	net_sync(stream, salt);
	net_sync(stream, period);
	return std::max<uint64_t>(net_hash(net.server.secret, data), 1); // 0 is none
}

static void _deny(Network& net, const NetAddress& to, uint64_t salt, mu::StrView reason) {
	net_packet_send(net, to, NetPacketKind::DENY, [&](NetStream& stream) {
		mu::Str text(reason);
		net_sync(stream, salt);
		net_sync(stream, text, NET_REASON_MAX);
	});
}

static mu::Str _name_free(const Network& net, const mu::Str& wanted) {
	auto name = wanted;
	for (int i = 2; std::any_of(net.players.begin(), net.players.end(), [&](const auto& player) { return player.name == name; }); i++) {
		const auto suffix = mu::str_format("({})", i);
		name = wanted.substr(0, NET_NAME_MAX - suffix.size()) + suffix;
	}
	return name;
}

static void _handle_join(World& world, const NetAddress& from, uint64_t salt, uint64_t cookie, const mu::Str& name) {
	auto& net = world.network;
	auto& self = net.server;
	const uint64_t period = net.time / COOKIE_SECS;
	if (cookie != _cookie(net, from, salt, period) && (period == 0 || cookie != _cookie(net, from, salt, period - 1))) {
		return;
	}
	if (world.scenery.should_be_loaded) {
		return; // he asks again, and gets that one
	}
	for (auto& peer : self.peers) {
		if (peer.address == from) {
			if (peer.salt != salt) {
				peer.leaves = "joined again";
			}
			return; // the answer to the first one is on its way
		}
	}
	const auto same = std::count_if(self.peers.begin(), self.peers.end(), [&](const NetPeer& peer) { return peer.address.ip == from.ip; });
	uint8_t id = 1;
	while (_player(net, id)) {
		id++;
	}
	if (self.is_locked) {
		_deny(net, from, salt, "it is locked");
		return;
	}
	if (id > NET_PLAYERS_MAX) {
		_deny(net, from, salt, "it is full");
		return;
	}
	if (net.options.same_address_max > 0 && same >= net.options.same_address_max) {
		_deny(net, from, salt, "too many players from your address");
		return;
	}

	_scenery_update(world); // this step may have loaded another one, the others have to know before he does
	net.players.push_back(NetPlayer { .id = id, .name = _name_free(net, net_text_clean(name, NET_NAME_MAX, "Pilot")) });
	auto& peer = self.peers.emplace_back(NetPeer { .address = from, .salt = salt, .player = id });
	peer.channel.session = cookie;
	peer.channel.last_heard = net.time;
	_welcome_send(world, peer);
	for (const auto& line : net.options.welcome) {
		net_channel_send(peer.channel, NetMessage::CHAT, NetChat { .text = line });
	}
	net.last_players = -INFINITY; // everybody wants to know now
	_notice(world, mu::str_format("{} joined", net.players.back().name));
}

///////////////////////////// messages /////////////////////////////

static void _fly(World& world, NetPeer& peer, const NetAircraft& message) {
	auto& net = world.network;
	const auto it = world.aircraft_templates.find(message.name);
	if (it == world.aircraft_templates.end()) {
		net_channel_send(peer.channel, NetMessage::CHAT, NetChat {
			.text = net_text_clean(mu::str_format("Nobody sees you, the server has no aircraft '{}'", message.name), NET_CHAT_MAX),
		});
		return;
	}
	auto state = message.state;
	state.time = world.sim.time;
	peer.token = message.token;
	auto* player = _player(net, peer.player);
	player->iff = state.iff;
	player->aircraft = net_puppet_add(world, it->second, 0, peer.player, state).net_id;
}

static void _handle_shot(World& world, NetPeer& peer, NetShot shot) {
	auto& net = world.network;
	const auto* puppet = net_puppet_find(net, _player(net, peer.player)->aircraft);
	const int index = puppet ? world_find_aircraft(world, puppet->aircraft) : -1;
	if (index == -1 || world.aircrafts[index].damage.destroyed) {
		return;
	}
	const auto& aircraft = world.aircrafts[index];
	const auto& spec = weapon_spec(shot.kind);

	// not faster than its guns can, and not from somewhere else
	if (shot.kind == WeaponKind::GUN) {
		float rate = aircraft.weapons.gun_interval > 0 ? aircraft.weapons.guns.size() / aircraft.weapons.gun_interval : 0;
		for (const auto& turret : aircraft.turrets) {
			rate += 1 / std::max(turret.weapon.interval, (float) SIM_DT);
		}
		rate *= 1.2f; // packets don't come evenly
		if (!net_budget_take(peer.rounds, net.time, rate, rate)) {
			return;
		}
	} else if (!net_budget_take(peer.shots, net.time, 10, 20)) {
		return;
	}
	const float speed_max = 1.5f * std::max({spec.speed, weapon_spec(WeaponKind::GUN).speed * (shot.kind == WeaponKind::GUN), 100.0f});
	if (glm::distance(shot.position, aircraft.translation) > SHOT_DISTANCE_MAX || glm::distance(shot.velocity, aircraft.velocity) > speed_max) {
		mu::log_debug("player {} can't have fired from there", peer.player);
		return;
	}

	shot.id = 0;
	shot.player = peer.player;
	shot.shooter = {NetRef::AIRCRAFT, aircraft.id};
	shot.time = clamp(shot.time, world.sim.time - 1, world.sim.time);
	shot.speed_max = spec.speed;
	shot.turn_rate = spec.turn_rate;
	shot.seeker_angle = spec.seeker_angle;
	const auto count = world.projectiles.size();
	net_shot_apply(world, shot);
	if (world.projectiles.size() > count) {
		shot.id = world.projectiles.back().id;
		_tell_all(net, NetMessage::SHOT, shot, shot.kind != WeaponKind::GUN, &peer);
	}
}

static void _handle_self_damage(World& world, NetPeer& peer, const NetDamage& message) {
	auto& net = world.network;
	const int index = world_find_aircraft(world, _player(net, peer.player)->aircraft);
	if (index == -1 || message.cause == DamageCause::WEAPON || !(message.taken > 0)
		|| !net_budget_take(peer.crashes, net.time, 60, 120)) { // everybody gets each of them
		return;
	}
	auto damage = message;
	damage.target = {NetRef::AIRCRAFT, world.aircrafts[index].id};
	damage.attacker = {};
	damage.taken += world.aircrafts[index].damage.taken;
	net_damage_apply(world, damage);
}

static void _handle_message(World& world, NetPeer& peer, NetMessage kind, NetStream& stream) {
	auto& net = world.network;
	switch (kind) {
	case NetMessage::FLY:
		net_read<NetAircraft>(stream, [&](const auto& message) {
			_puppet_remove(world, peer);
			peer.wants = message;
		});
		break;
	case NetMessage::LOADOUT:
		net_read<NetLoadout>(stream, [&](const auto& message) {
			if (const int i = world_find_aircraft(world, _player(net, peer.player)->aircraft); i != -1) {
				net_loadout_apply(world.aircrafts[i], message);
			}
		});
		break;
	case NetMessage::CLEARINGS:
		net_read<NetClearings>(stream, [&](const auto& message) { net_clearings_apply(world, message, peer.clearings_known, &peer.clearings); });
		break;
	case NetMessage::STOP_FLYING:
		peer.wants.reset();
		_puppet_remove(world, peer);
		break;
	case NetMessage::SELF_DAMAGE: net_read<NetDamage>(stream, [&](const auto& message) { _handle_self_damage(world, peer, message); }); break;
	case NetMessage::SHOT:        net_read<NetShot>(stream, [&](const auto& message) { _handle_shot(world, peer, message); }); break;
	case NetMessage::STATE:
		net_read<NetAircraftState>(stream, [&](auto& state) {
			auto* player = _player(net, peer.player);
			if (auto* puppet = net_puppet_find(net, player->aircraft)) {
				state.id = puppet->net_id;
				state.time = clamp(state.time, world.sim.time - 1, world.sim.time + 0.1);
				player->iff = state.iff;
				net_puppet_receive(world, *puppet, state);
			}
		});
		break;
	case NetMessage::CHAT:
		net_read<NetChat>(stream, [&](auto& chat) {
			if (net.options.chat && !chat.text.empty() && net_budget_take(peer.chats, net.time, 1, 5)) {
				chat.from = _player(net, peer.player)->name;
				net_chat_show(world, chat);
				_tell_all(net, NetMessage::CHAT, chat);
			}
		});
		break;
	default: // only for clients, or of a newer one
		break;
	}
}

void net_server_receive(World& world, const NetAddress& from, NetPacketKind kind, NetStream& packet) {
	auto& net = world.network;
	auto& self = net.server;
	const auto it = std::find_if(self.peers.begin(), self.peers.end(), [&](const NetPeer& peer) { return peer.address == from; });

	if (kind == NetPacketKind::DATA) {
		if (it != self.peers.end() && it->leaves.empty() && net_budget_take(it->packets, net.time, 200, 400)) {
			net_channel_receive(it->channel, net.time, packet, [&](NetMessage message, NetStream& stream) {
				_handle_message(world, *it, message, stream);
			});
		}
		return;
	}

	uint64_t number, cookie;
	if (kind == NetPacketKind::BYE) {
		net_sync(packet, number);
		if (!packet.failed && it != self.peers.end() && number == it->channel.session) {
			it->leaves = "goodbye";
		}
		return;
	}
	if (!net_budget_take(self.strangers, net.time, 100, 200)) {
		return;
	}
	if (kind == NetPacketKind::HELLO && packet.size >= NET_ADDRESS_PROOF_SIZE) {
		uint16_t version;
		net_sync(packet, version);
		net_sync(packet, number);
		if (packet.failed) {
			return;
		}
		if (version != NET_VERSION) {
			_deny(net, from, number, mu::str_tmpf("it needs version {} of the network protocol, yours is {}", NET_VERSION, version));
			return;
		}
		net_packet_send(net, from, NetPacketKind::CHALLENGE, [&](NetStream& stream) {
			cookie = _cookie(net, from, number, net.time / COOKIE_SECS);
			net_sync(stream, number);
			net_sync(stream, cookie);
		});
	} else if (kind == NetPacketKind::JOIN) {
		mu::Str name;
		net_sync(packet, number);
		net_sync(packet, cookie);
		net_sync(packet, name, NET_NAME_MAX);
		if (!packet.failed) {
			_handle_join(world, from, number, cookie, name);
		}
	}
}

///////////////////////////// frame /////////////////////////////

// aircraft that came or are gone, whatever made them
static void _aircraft_update(World& world) {
	auto& net = world.network;
	auto& known = net.server.known;
	if (auto* host = _player(net, net.player)) {
		const int i = player_index(world);
		const bool flies = i != -1 && !world.aircrafts[i].is_remote;
		host->aircraft = flies ? world.aircrafts[i].id : 0;
		host->iff = flies ? world.aircrafts[i].iff : host->iff;
	}
	std::erase_if(known, [&](NetKnown& gone) {
		auto id = gone.id;
		const int i = world_find_aircraft(world, id);
		if (i != -1 && !world.aircrafts[i].should_be_removed && world.aircrafts[i].aircraft_template.short_name == gone.name) {
			return false;
		}
		for (auto& peer : net.server.peers) {
			mu::Vec<uint8_t> content(mu::memory::tmp());
			auto stream = net_stream_writer(content);
			net_sync(stream, id);
			net_channel_push(peer.channel, NetMessage::AIRCRAFT_GONE, content, true);
		}
		return true;
	});
	for (const auto& aircraft : world.aircrafts) {
		const auto is_it = [&aircraft](const NetKnown& other) { return other.id == aircraft.id; };
		if (!aircraft.should_be_removed && std::none_of(known.begin(), known.end(), is_it)) {
			known.push_back({ .id = aircraft.id, .name = aircraft.aircraft_template.short_name });
			_tell_all(net, NetMessage::AIRCRAFT, _aircraft_message(net, world, aircraft));
		}
	}
}

static void _loadouts_update(World& world) {
	auto& net = world.network;
	for (auto& known : net.server.known) {
		const int i = world_find_aircraft(world, known.id);
		if (i == -1 || world.aircrafts[i].weapons.hardpoints.empty()) {
			continue;
		}
		mu::Vec<uint8_t> content;
		auto stream = net_stream_writer(content);
		auto loadout = net_loadout_of(world.aircrafts[i], known.id);
		net_sync(stream, loadout);
		if (content != known.loadout) {
			for (auto& peer : net.server.peers) {
				net_channel_push(peer.channel, NetMessage::LOADOUT, content, true);
			}
			known.loadout = std::move(content);
		}
	}
}

static void _damage_update(World& world) {
	auto& net = world.network;
	for (const auto& event : world.damage_events) {
		const int index = event.is_aircraft ? world_find_aircraft(world, event.target) : world_find_ground_obj(world, event.target);
		if (event.kind == DamageEventKind::WRECK_LANDED || index == -1) {
			continue;
		}
		const auto& damage = event.is_aircraft ? world.aircrafts[index].damage : world.ground_objs[index].damage;
		_tell_all(net, NetMessage::DAMAGE, NetDamage {
			.target = net_ref_of(world, event.target), .attacker = net_ref_of(world, event.attacker), .taken = damage.taken,
			.destroyed = damage.destroyed, .cause = event.cause, .position = event.position,
		});
		if (event.kind == DamageEventKind::DESTROYED && event.is_aircraft) {
			auto *victim = _player_of(net, event.target), *attacker = _player_of(net, event.attacker);
			if (victim) {
				victim->deaths++;
			}
			if (attacker && attacker != victim) {
				attacker->kills++;
			}
			net.last_players = -INFINITY;
		}
	}
}

static void _shots_update(World& world) {
	auto& net = world.network;
	for (const auto& event : world.weapon_events) {
		if (event.kind == WeaponEventKind::FIRED) {
			const int shooter = world_find_aircraft(world, event.shooter);
			if (shooter == -1 ? world_find_ground_obj(world, event.shooter) == -1 : world.aircrafts[shooter].is_remote) {
				continue; // _handle_shot() told them
			}
			auto shot = net_shot_of(world, event);
			shot.id = event.projectile;
			_tell_all(net, NetMessage::SHOT, shot, event.weapon != WeaponKind::GUN);
		} else if (event.weapon != WeaponKind::GUN) {
			NetShotEnd end { .id = event.projectile, .hit = event.hit, .position = event.position };
			std::erase_if(net.shots, [&](const NetShotKnown& shot) {
				if (shot.projectile != event.projectile) {
					return false;
				}
				end.token = shot.token;
				end.player = shot.player;
				return true;
			});
			_tell_all(net, NetMessage::SHOT_END, end);
		}
	}
	std::erase_if(net.shots, [&](const NetShotKnown& shot) { return world_find_projectile(world, shot.projectile) == -1; });
}

static void _environment_update(World& world) {
	auto& net = world.network;
	mu::Vec<uint8_t> content;
	auto stream = net_stream_writer(content);
	auto environment = net_environment_of(world);
	net_sync(stream, environment);
	if (content != net.server.environment) {
		for (auto& peer : net.server.peers) {
			net_channel_push(peer.channel, NetMessage::ENVIRONMENT, content, true);
		}
		net.server.environment = std::move(content);
	}
}

static void _states_send(World& world) {
	auto& net = world.network;
	for (const auto& aircraft : world.aircrafts) {
		if (aircraft.damage.destroyed || aircraft.should_be_removed) {
			continue; // everybody sees it fall by himself
		}
		auto* puppet = aircraft.is_remote ? net_puppet_find(net, aircraft.id) : nullptr;
		auto state = puppet ? puppet->state : net_state_of(world, aircraft);
		state.id = aircraft.id;
		for (auto& peer : net.server.peers) {
			if (puppet == nullptr || puppet->player != peer.player) {
				net_channel_send(peer.channel, NetMessage::STATE, state, false);
			}
		}
	}
}

static void _ground_send(World& world) {
	for (const auto& ground_obj : world.ground_objs) {
		const bool moves = !ground_obj.motion.path.empty() || ground_obj.speed != 0 || ground_obj.id == world.vehicle.id;
		if (moves && !ground_obj.damage.destroyed && ground_obj.scenery_index != -1) {
			const bool knows_path = ground_obj.scenery_index < GROUND_OBJ_NEW;
			_tell_all(world.network, NetMessage::GROUND_POSE, NetGroundPose {
				.index = (uint32_t) ground_obj.scenery_index, .position = ground_obj.translation, .front = ground_obj.angles.front,
				.speed = ground_obj.speed, .path_next = (uint16_t) (knows_path ? ground_obj.motion.path_next : 0),
			}, false);
		}
	}
}

void net_server_update(World& world) {
	auto& net = world.network;
	auto& self = net.server;
	const auto is_time = [&net](double& last, double interval) {
		if (net.time - last < interval - 0.001) {
			return false;
		}
		last = net.time;
		return true;
	};

	for (auto& peer : self.peers) {
		if (net.time - peer.channel.last_heard > NET_TIMEOUT) {
			peer.leaves = "no connection";
		} else if (peer.channel.overflowed) {
			peer.leaves = "too slow";
		} else if (peer.channel.malformed > MALFORMED_MAX) {
			peer.leaves = "sent nonsense";
		}
	}
	_peers_remove_gone(world);

	_scenery_update(world);
	for (auto& peer : self.peers) {
		if (peer.wants && net_budget_take(peer.flights, net.time, 0.5f, 5)) { // loading takes time
			_fly(world, peer, *std::exchange(peer.wants, std::nullopt));
		}
	}
	_aircraft_update(world);
	_ground_objs_update(world);
	for (auto& peer : self.peers) {
		net_clearings_send(world, peer.channel, peer.clearings_known);
	}
	_shots_update(world);
	_damage_update(world);
	_environment_update(world);

	if (is_time(net.last_state, NET_STATE_INTERVAL)) {
		_states_send(world);
	}
	if (is_time(net.last_ground, GROUND_INTERVAL)) {
		_ground_send(world);
	}
	if (is_time(net.last_loadouts, LOADOUTS_INTERVAL)) {
		_loadouts_update(world);
	}
	if (is_time(net.last_players, PLAYERS_INTERVAL)) {
		for (const auto& peer : self.peers) {
			_player(net, peer.player)->ping = std::max(peer.channel.round_trip, 0.0f) * 1000;
		}
		_tell_all(net, NetMessage::PLAYERS, net.players, false);
	}

	for (auto& peer : self.peers) {
		if (peer.channel.has_news || net.time - peer.channel.last_sent >= NET_STATE_INTERVAL - 0.001) {
			net_channel_flush(peer.channel, net.time, world.sim.time, [&](const auto& packet) {
				net_link_send(net.link, net.time, peer.address, packet.data(), packet.size());
			});
		}
	}
}

bool net_kick(World& world, uint8_t player, mu::StrView reason) {
	for (auto& peer : world.network.server.peers) {
		if (peer.player == player) {
			peer.leaves = net_text_clean(reason, NET_REASON_MAX, "goodbye");
			return true;
		}
	}
	return false;
}

void net_lock(World& world, bool is_locked) {
	world.network.server.is_locked = is_locked;
}

void net_server_leave(World& world, mu::StrView reason) {
	auto& net = world.network;
	for (auto& peer : net.server.peers) {
		_puppet_remove(world, peer);
		net_bye_send(net, peer.address, peer.channel.session, reason);
	}
	net.server.peers.clear();
	net.players.clear();
	net.player = 0;
	net_socket_close(net.link.socket);
	net.link.delayed.clear();
	net.chat.is_open = false;
	net.shots.clear();
	net.role = NetRole::NONE;
}
