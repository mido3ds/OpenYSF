#include <bit>
#include <random>

#include "src/memory.h"
#include "src/realism.h"
#include "tests/airfield.h"
#include "tests/test.h"

// A server and clients in one process, each with its own World, on the loopback of this computer.
struct Party {
	World server {}, a {}, b {};
	mu::Vec<World*> all;

	static void init_world(World& world) {
		airfield_world_init(world);
		world.scenery_templates["TEST_AIRFIELD"] = world.scenery.scenery_template;
	}

	Party(int clients = 2) {
		init_world(server);
		NetOptions options { .name = "Host", .port = 0 };
		mu_test(net_host(server, options).empty());
		all = {&server};
		if (clients > 0) { init_world(a); join(a, "Anna"); }
		if (clients > 1) { init_world(b); join(b, "Bob"); }
	}
	~Party() {
		for (auto* world : all) {
			net_leave(*world);
		}
	}

	void join(World& world, const char* name) {
		NetOptions options { .name = name, .host = "127.0.0.1", .port = server.network.options.port };
		mu_test(net_join(world, options).empty());
		all.push_back(&world);
		wait([&] { return net_is_client(world.network) && world.network.client.net_id != 0; });
	}

	void frame() {
		for (auto* world : all) {
			world->loop_timer.delta_time = SIM_DT;
			sim_advance(*world, SIM_DT);
			sys::network_update(*world);
		}
		memory_reset_tmp();
	}
	void run(double secs) {
		for (int i = 0; i < secs / SIM_DT; i++) {
			frame();
		}
	}
	// packets need real time, even here
	void wait(const std::function<bool()>& done, double secs = 15) {
		for (int i = 0; i < secs / SIM_DT && !done(); i++) {
			frame();
			time_delay_millis(1);
		}
		mu_test(done());
	}
};

static Aircraft& _own(World& world) { return *world.camera.aircraft; }

// the aircraft of a player, as it is in another world
static Aircraft& _seen(World& world, const char* name) {
	for (const auto& player : world.network.players) {
		if (player.name == name) {
			const auto* puppet = net_puppet_find(world.network, player.aircraft);
			mu_test(puppet != nullptr);
			return world.aircrafts[world_find_aircraft(world, puppet->aircraft)];
		}
	}
	mu_test(!"there is no such player");
	return world.aircrafts[0];
}

static void _fly(World& world, glm::vec3 position, float heading, float speed) {
	airfield_put_in_air(_own(world), position, heading, speed);
}

static bool _has_line(const World& world, mu::StrView text) {
	for (const auto& line : world.network.chat.log) {
		if (line.find(text) != mu::Str::npos) {
			return true;
		}
	}
	return false;
}

TEST_SUITE(test_network_is_off_by_default) {
	World world {};
	airfield_world_init(world);
	for (int i = 0; i < 10; i++) {
		sim_advance(world, SIM_DT);
		sys::network_update(world);
	}
	mu_test(world.network.role == NetRole::NONE);
	mu_test(world.network.link.socket.handle == -1);
	mu_test(NetOptions {}.bind == "127.0.0.1");
	mu_test(!net_host(world, NetOptions { .bind = "somewhere" }).empty());
	mu_test(world.network.role == NetRole::NONE);
}

TEST_SUITE(test_network_players_see_each_other_fly) {
	TEST_NEEDS_SOCKETS();
	Party party;
	_fly(party.server, {0, -1000, 0}, 0, 100);
	_fly(party.a, {500, -1000, 0}, 0, 100);
	_fly(party.b, {-500, -1000, 0}, 0, 100);
	party.wait([&] { return party.a.network.players.size() == 3 && party.b.network.players.size() == 3; });
	Turret turret {.min = {-3, -0.5f}, .max = {3, 1}};
	_seen(party.b, "Anna").turrets = _seen(party.server, "Anna").turrets = {turret};
	turret.command = turret.actual = {-2.5f, 0.75f};
	_own(party.a).turrets = {turret};
	party.run(3);
	for (auto* world : {&party.server, &party.b}) { // where her gunner aims, B gets it from the server
		mu_test(glm::distance(_seen(*world, "Anna").turrets[0].actual, turret.actual) < 0.01f);
	}

	for (auto* world : party.all) {
		mu_test(world->aircrafts.size() == 3);
		for (const auto* name : {"Host", "Anna", "Bob"}) {
			auto& flown = _own(name[0] == 'H' ? party.server : name[0] == 'A' ? party.a : party.b);
			if (&flown == &_own(*world)) {
				continue;
			}
			const auto& seen = _seen(*world, name);
			mu_test(seen.is_remote && !seen.damage.destroyed);
			// 100 m/s, and the clocks of all three differ by a part of a frame
			mu_test(glm::distance(seen.translation, flown.translation) < 10);
			mu_test(glm::distance(seen.velocity, flown.velocity) < 5);
			mu_test(std::abs(glm::dot(seen.orientation, flown.orientation)) > 0.99f);
		}
	}

	// no steps bigger than what it flies in one
	auto& seen = _seen(party.b, "Anna");
	auto last = seen.translation;
	float longest = 0, shortest = 1000;
	for (int i = 0; i < 120; i++) {
		party.frame();
		const float way = glm::distance(seen.translation, last);
		longest = std::max(longest, way);
		shortest = std::min(shortest, way);
		last = seen.translation;
	}
	mu_test(longest < 3 && shortest > 0.8f); // 1.67 m

	// devices
	_own(party.a).controls.gear.command = 1;
	party.run(8);
	mu_test(_seen(party.b, "Anna").controls.gear.actual > 0.9f);
}

TEST_SUITE(test_network_survives_loss_and_latency) {
	TEST_NEEDS_SOCKETS();
	Party party;
	for (auto* world : party.all) {
		world->network.link.loss = 0.15f;
		world->network.link.latency = 0.08f;
		world->network.link.jitter = 0.04f;
	}
	_fly(party.server, {0, -1000, 0}, 0, 100);
	_fly(party.a, {500, -1000, 0}, 0, 100);
	_fly(party.b, {-500, -1000, 0}, 0, 100);
	party.run(4);
	_own(party.a).controls.aileron = 0.3f; // a turn, that nobody can guess
	for (int i = 0; i < 120; i++) {
		_own(party.a).controls.aileron = i < 30 ? 0.3f : 0;
		party.frame();
	}
	mu_test(glm::distance(_seen(party.b, "Anna").translation, _own(party.a).translation) < 25);
	for (int i = 0; i < 10; i++) {
		net_chat_send(party.a, mu::str_format("line {}", i));
		party.run(1);
	}
	party.run(2);
	mu_test(_has_line(party.b, "Anna: line 0") && _has_line(party.b, "Anna: line 9") && _has_line(party.server, "Anna: line 9"));
	mu_test(net_is_client(party.a.network) && net_is_client(party.b.network) && party.server.network.server.peers.size() == 2);
}

TEST_SUITE(test_network_chat) {
	TEST_NEEDS_SOCKETS();
	Party party;
	net_chat_send(party.a, "hello all");
	net_chat_send(party.server, "  hi\x01 Anna ");
	net_chat_send(party.b, " \n ");
	party.run(1);
	for (auto* world : party.all) {
		mu_test(_has_line(*world, "Anna: hello all") && _has_line(*world, "Host: hi Anna"));
		mu_test(!_has_line(*world, "Bob: "));
	}
	// nobody can flood the others
	for (int i = 0; i < 50; i++) {
		net_chat_send(party.a, mu::str_format("spam {}", i));
	}
	party.run(1);
	mu_test(_has_line(party.b, "spam 0") && !_has_line(party.b, "spam 20"));
}

TEST_SUITE(test_network_letters_with_accents) {
	TEST_NEEDS_SOCKETS();
	Party party {1};
	Party::init_world(party.b);
	party.join(party.b, "Bj\u00F6rn");
	net_chat_send(party.b, "caf\u00E9 M\u00FCnchen");
	party.run(1);
	for (auto* world : party.all) {
		mu_test(_has_line(*world, "Bjorn: cafe Munchen"));
	}
}

// what a mission or a game mode of the server says, everybody reads
TEST_SUITE(test_network_outcome_reaches_all) {
	TEST_NEEDS_SOCKETS();
	Party party;
	const auto reads = [](const World& world, mu::StrView text) {
		for (const auto& message : world.instruments.messages) {
			if (message.text.find(text) != mu::Str::npos) {
				return true;
			}
		}
		return false;
	};
	party.server.flight_result.kills.aircraft = 2;
	party.server.flight_result.score = flight_score(party.server.flight_result);
	flight_finish(party.server, FlightOutcome::SUCCESS, "THE BASE IS SAFE");
	mu_test(party.server.flight_result.outcome == FlightOutcome::SUCCESS && party.server.flight_result.score == 700);
	party.run(1);
	for (const auto* world : party.all) {
		mu_test(reads(*world, "WELL DONE: THE BASE IS SAFE") && reads(*world, "SCORE 700   AIRCRAFT 2"));
	}

	// the clocks of all go on
	mu_test(!replay_start(party.server) && !replay_start(party.a));
}

// the server says where it was hit, who flies it finds out what broke, and all others see that
TEST_SUITE_REALISTIC(test_network_breaks_parts) {
	TEST_NEEDS_SOCKETS();
	Party party(1);
	_fly(party.a, {500, -1000, 0}, 0, 100);
	party.run(1);
	auto& hit = _seen(party.server, "Anna");
	const auto tail = glm::vec3(aircraft_transformation(hit) * glm::vec4(0, 0, hit.initial_aabb.min.z, 1));
	aircraft_damage(party.server, &hit - party.server.aircrafts.data(), 0.3f * hit.damage.strength, DamageCause::WEAPON, tail);
	party.run(0.5);
	const auto& own = _own(party.a);
	mu_test(own.is_realistic && damage_broke(own.damage, AircraftPart::ELEVATOR) && std::popcount(own.damage.broken) == 1);
	mu_test(aircraft_aoa_max(own) < own.maneuver.pitch_input_max);
	mu_test(_seen(party.server, "Anna").damage.broken == own.damage.broken);
	Party::init_world(party.b);
	party.join(party.b, "Bob"); // too late to see the hit
	party.run(0.5);
	mu_test(_seen(party.b, "Anna").damage.broken == _own(party.a).damage.broken); // not `own`, Bob's aircraft has moved it
	const auto holes = [](const World& world, const Aircraft& self) { return aircraft_paint(world, self).holes_count; };
	mu_test(holes(party.a, _own(party.a)) == 2 && holes(party.b, _seen(party.b, "Anna")) == 2 && holes(party.server, _seen(party.server, "Anna")) == 2);

	// a wreck has all of them, and the next aircraft none
	aircraft_damage(party.server, &_seen(party.server, "Anna") - party.server.aircrafts.data(), 1000, DamageCause::WEAPON, tail);
	party.run(0.5);
	mu_test(holes(party.a, _own(party.a)) == 7 && holes(party.b, _seen(party.b, "Anna")) == 7);
	party.a.events.respawn = true;
	party.run(1);
	mu_test(holes(party.a, _own(party.a)) == 0 && holes(party.b, _seen(party.b, "Anna")) == 0 && holes(party.server, _seen(party.server, "Anna")) == 0);
}

TEST_SUITE(test_network_server_decides_damage) {
	TEST_NEEDS_SOCKETS();
	Party party;
	_fly(party.a, {500, -1000, 0}, 0, 100);
	_fly(party.b, {-500, -1000, 0}, 0, 100);
	party.run(1);
	const auto find = [](World& world, const Aircraft& self) { return (int) (&self - world.aircrafts.data()); };

	// a client can't hit others or itself with weapons
	aircraft_damage(party.b, find(party.b, _seen(party.b, "Anna")), 100, DamageCause::WEAPON, {});
	aircraft_damage(party.b, find(party.b, _own(party.b)), 100, DamageCause::WEAPON, {});
	ground_obj_damage(party.b, 0, 1000, DamageCause::WEAPON, {});
	party.run(1);
	mu_test(_own(party.a).damage.taken == 0 && _own(party.b).damage.taken == 0 && party.b.ground_objs[0].damage.taken == 0);

	// the server can, and all see it
	const auto bob = party.server.network.server.peers[1].player;
	const auto attacker = net_player_find(party.server, bob)->aircraft;
	aircraft_damage(party.server, find(party.server, _seen(party.server, "Anna")), 4, DamageCause::WEAPON, {}, attacker);
	ground_obj_damage(party.server, 0, 1, DamageCause::WEAPON, {}, attacker);
	party.run(0.5);
	mu_test(_own(party.a).damage.taken == 4 && _seen(party.b, "Anna").damage.taken == 4);
	mu_test(party.b.ground_objs[0].damage.taken == 1 && party.a.ground_objs[0].damage.taken == 1);
	mu_test(party.a.ground_objs[0].damage.destroyed == party.server.ground_objs[0].damage.destroyed);

	aircraft_damage(party.server, find(party.server, _seen(party.server, "Anna")), 100, DamageCause::WEAPON, {}, attacker);
	party.run(1.5);
	mu_test(_own(party.a).damage.destroyed && _seen(party.b, "Anna").damage.destroyed);
	for (auto* world : party.all) {
		mu_test(net_player_find(*world, bob)->kills == 1 && net_player_find(*world, bob)->deaths == 0);
		mu_test(net_player_find(*world, party.a.network.player)->deaths == 1);
	}

	// again, whole
	party.a.events.respawn = true;
	party.run(2);
	mu_test(!_own(party.a).damage.destroyed && !_seen(party.b, "Anna").damage.destroyed && !_seen(party.server, "Anna").damage.destroyed);
	mu_test(party.b.aircrafts.size() == 3);

	// who crashes says so himself, once
	aircraft_damage(party.a, find(party.a, _own(party.a)), 3, DamageCause::GROUND, {});
	party.run(1);
	for (auto* world : {&party.server, &party.b}) {
		mu_test(_seen(*world, "Anna").damage.taken == 3);
	}
	mu_test(_own(party.a).damage.taken == 3);
}

// The server says who has hit whom, so a client sees his hits, and feels those of others.
TEST_SUITE(test_network_hits_and_kills_of_a_client) {
	TEST_NEEDS_SOCKETS();
	Party party;
	_fly(party.a, {500, -1000, 0}, 0, 100);
	_fly(party.b, {-500, -1000, 0}, 0, 100);
	party.run(1);
	const auto bob = net_player_find(party.server, party.b.network.player)->aircraft;
	const auto damage = [&](float points) {
		aircraft_damage(party.server, &_seen(party.server, "Anna") - party.server.aircrafts.data(), points, DamageCause::WEAPON, {}, bob);
	};
	const auto& at_bob = party.b.instruments;
	const auto others_see = [&] { return party.a.instruments.hit_steps + party.a.instruments.kill_steps + party.server.instruments.hit_steps + party.server.instruments.kill_steps; };

	float felt = 0;
	damage(4);
	party.wait([&] {
		sys::vibration_update(party.a);
		felt = std::max(felt, party.a.vibration.strength);
		return at_bob.hit_steps > 0 && felt > 0;
	});
	mu_test(at_bob.kill_steps == 0 && others_see() == 0);
	damage(100);
	party.wait([&] { return at_bob.kill_steps > 0; });
	mu_test(at_bob.messages.back().text == mu::str_format("{} DESTROYED", _seen(party.b, "Anna").aircraft_template.short_name));
	mu_test(others_see() == 0);
}

TEST_SUITE(test_network_rules_and_weather_of_the_server) {
	TEST_NEEDS_SOCKETS();
	Party party(1);
	party.server.environment.hour = 20.5f;
	party.server.environment.visibility = 3000;
	party.server.wind = {5, 0, -3};
	party.server.settings.mid_air_collision = false;
	party.a.settings.buffet_shake = false; // that is his own
	party.run(0.5);
	mu_test(!party.a.settings.buffet_shake && !net_settings_of_user(party.a).buffet_shake && net_settings_of_user(party.a).mid_air_collision);
	mu_test(party.a.environment.hour == 20.5f && party.a.environment.visibility == 3000 && party.a.wind == glm::vec3(5, 0, -3));
	mu_test(!party.a.settings.mid_air_collision);

	net_leave(party.a);
	mu_test(party.a.environment.hour == 12 && party.a.settings.mid_air_collision && party.a.network.players.empty());
	party.run(0.5);
	mu_test(party.server.network.server.peers.empty() && party.server.aircrafts.size() == 1);
	mu_test(_has_line(party.server, "Anna left"));
}

TEST_SUITE(test_network_who_can_join) {
	TEST_NEEDS_SOCKETS();
	Party party(1);
	const auto try_join = [&](NetOptions options) {
		World world {};
		Party::init_world(world);
		options.host = "127.0.0.1";
		options.port = party.server.network.options.port;
		mu_test(net_join(world, options).empty());
		party.all.push_back(&world);
		party.wait([&] { return world.network.role != NetRole::JOINING; });
		party.all.pop_back();
		const auto result = world.network.role == NetRole::CLIENT ? world.network.players.empty() ? mu::Str() : world.network.options.name : world.network.error;
		net_leave(world);
		party.run(0.2);
		return result;
	};
	net_lock(party.server, true);
	mu_test(try_join({}) == "it is locked");
	net_lock(party.server, false);
	party.server.network.options.same_address_max = 1;
	mu_test(try_join({}) == "too many players from your address");
	party.server.network.options.same_address_max = 0;

	// the same name twice
	Party::init_world(party.b);
	party.join(party.b, "Anna");
	party.wait([&] { return party.a.network.players.size() == 3; });
	mu_test(party.a.network.players[1].name == "Anna" && party.a.network.players[2].name == "Anna(2)");

	mu_test(!net_kick(party.server, 9));
	mu_test(net_kick(party.server, party.b.network.player, "bad manners"));
	party.wait([&] { return party.b.network.role == NetRole::NONE; });
	mu_test(party.b.network.error == "bad manners");
	mu_test(party.b.aircrafts.size() <= 3 && net_is_client(party.a.network));
}

TEST_SUITE(test_network_full_server) {
	TEST_NEEDS_SOCKETS();
	Party party(0);
	mu::Vec<std::unique_ptr<World>> clients;
	const auto join = [&] {
		auto& world = *clients.emplace_back(std::make_unique<World>());
		Party::init_world(world);
		mu_test(net_join(world, NetOptions { .host = "127.0.0.1", .port = party.server.network.options.port }).empty());
		party.all.push_back(&world);
		party.wait([&] { return world.network.role != NetRole::JOINING; });
		return net_is_client(world.network);
	};
	for (int i = 1; i < NET_PLAYERS_MAX; i++) { // the host is one of them
		mu_test(join());
	}
	mu_test(!join() && clients.back()->network.error == "it is full");
	party.wait([&] { return clients[0]->aircrafts.size() == NET_PLAYERS_MAX && clients[0]->network.players.size() == NET_PLAYERS_MAX; });
	int crashed = 0; // there are fewer starts than players
	for (const auto& aircraft : clients[0]->aircrafts) {
		crashed += aircraft.damage.taken > 0;
	}
	mu_test(crashed == 0);

	// what the server needs for all of them
	double millis = 0;
	for (int i = 0; i < 120; i++) {
		party.frame();
		const auto before = time_now_millis();
		sys::network_update(party.server);
		millis += time_now_millis() - before;
	}
	fmt::print(stderr, "{} ms for each frame\n", millis / 120);
	mu_test(millis / 120 < 8); // half of a frame, in a debug build
	while (party.all.size() > 1) {
		net_leave(*party.all.back());
		party.all.pop_back();
	}
	party.run(0.2);
	mu_test(party.server.aircrafts.size() == 1);
}

TEST_SUITE(test_network_timeouts) {
	TEST_NEEDS_SOCKETS();
	World world {};
	airfield_world_init(world);
	mu_test(net_join(world, NetOptions { .host = "127.0.0.1:1" }).empty()); // nobody is there
	for (int i = 0; i < 11 / SIM_DT && world.network.role != NetRole::NONE; i++) {
		sim_advance(world, SIM_DT);
		world.loop_timer.delta_time = SIM_DT;
		sys::network_update(world);
	}
	mu_test(world.network.role == NetRole::NONE && world.network.error == "no answer");

	// one that dies without a word
	Party party;
	party.a.network.link.loss = 1;
	party.run(NET_TIMEOUT + 1);
	mu_test(party.server.network.server.peers.size() == 1 && _has_line(party.b, "Anna left: no connection"));
	mu_test(party.server.aircrafts.size() == 2 && party.b.aircrafts.size() == 2);
	net_server_leave(party.server, "closed");
	party.wait([&] { return party.b.network.role == NetRole::NONE; });
	party.frame();
	mu_test(party.b.network.error == "closed" && party.b.aircrafts.size() == 1);
}

TEST_SUITE(test_network_join_at_a_start_position) {
	TEST_NEEDS_SOCKETS();
	Party party(0);
	for (const auto& [name, expected] : {std::pair{"RUNWAY", "RUNWAY"}, {"NOWHERE", "AIR"}}) { // the host is at the first one
		World world {};
		Party::init_world(world);
		world.scenery_templates["TEST_AIRFIELD"].stp = fixture_path("modes/base.stp");
		mu_test(net_join(world, {.name = "Anna", .host = "127.0.0.1", .port = party.server.network.options.port, .iff_join = 2, .start = name}).empty());
		party.all.push_back(&world);
		party.wait([&] { return net_is_client(world.network) && world.network.client.net_id != 0; });
		mu_test(_own(world).start.name == expected && _own(world).iff == 2);
		net_leave(world);
		party.all.pop_back();
		party.wait([&] { return party.server.network.server.peers.empty(); });
	}
}

TEST_SUITE(test_network_other_scenery) {
	TEST_NEEDS_SOCKETS();
	Party party;
	party.server.scenery_templates["TEST_FIELD"].name = "TEST_FIELD";
	party.server.scenery.scenery_template = party.server.scenery_templates["TEST_FIELD"];
	party.server.scenery.should_be_loaded = true;
	party.run(1);
	party.wait([&] { return party.a.aircrafts.size() == 3 && party.b.aircrafts.size() == 3; });
	mu_test(party.a.scenery.scenery_template.name == "TEST_FIELD" && net_is_client(party.a.network));
	mu_test(party.a.scenery.ground_objs_hash == party.server.scenery.ground_objs_hash);

	// one that Anna doesn't have
	party.server.scenery_templates["OTHER"] = party.server.scenery_templates["TEST_FIELD"];
	party.server.scenery_templates["OTHER"].name = "OTHER";
	party.b.scenery_templates["OTHER"] = party.server.scenery_templates["OTHER"];
	party.server.scenery.scenery_template = party.server.scenery_templates["OTHER"];
	party.server.scenery.should_be_loaded = true;
	party.wait([&] { return party.a.network.role == NetRole::NONE; });
	mu_test(party.a.network.error == "you don't have its scenery 'OTHER'");
	mu_test(net_is_client(party.b.network));
}

// All fly with the numbers that the server has, whatever they like themselves.
TEST_SUITE(test_network_realistic_flight) {
	TEST_NEEDS_SOCKETS();
	realism_dir_set(fixture_path("realism"));
	const auto all_fly = [](const World& world, bool is_realistic) {
		return world.is_realistic == is_realistic && std::all_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const auto& aircraft) {
			return aircraft.is_realistic == is_realistic && aircraft.mass.clean == (is_realistic ? 12000 : 10000);
		});
	};
	Party party(1);
	auto& [server, anna, bob, all] = party;
	mu_test(all_fly(server, false) && all_fly(anna, false));

	anna.settings.realistic_flight = false;
	bob.settings.realistic_flight = true;
	for (const bool is_realistic : {true, false, true}) {
		server.settings.realistic_flight = is_realistic;
		party.run(0.5);
		mu_test(all_fly(server, !is_realistic) && all_fly(anna, !is_realistic)); // not before the next flight
		server.scenery.should_be_loaded = true;
		party.wait([&] { return anna.is_realistic == is_realistic && anna.aircrafts.size() == all.size() && server.aircrafts.size() == all.size(); });
		if (all.size() == 2) { // and who comes later
			Party::init_world(bob);
			bob.settings.realistic_flight = !is_realistic;
			party.join(bob, "Bob");
		}
		party.wait([&] { return server.aircrafts.size() == 3 && anna.aircrafts.size() == 3 && bob.aircrafts.size() == 3; });
		mu_test(all_fly(server, is_realistic) && all_fly(anna, is_realistic) && all_fly(bob, is_realistic));
	}
	mu_test(!anna.settings.realistic_flight && !bob.settings.realistic_flight);

	net_leave(anna);
	mu_test(all_fly(anna, true)); // the flight goes on as it is
	anna.scenery.should_be_loaded = true;
	sim_load(anna);
	mu_test(all_fly(anna, false));
}

// Whoever joins in the step after another scenery came must not get what was in the old one.
TEST_SUITE(test_network_join_while_the_scenery_changes) {
	TEST_NEEDS_SOCKETS();
	Party party(1);
	auto& server = party.server;
	auto& templates = server.scenery_templates;
	const auto airfield = templates["TEST_AIRFIELD"];
	auto field = templates["TEST_FIELD"];
	field.name = "TEST_FIELD";
	field.fld = fixture_path("scenery/hills.fld"); // has no ground objects at all
	for (auto* world : {&server, &party.a}) {
		world->scenery_templates["TEST_FIELD"] = field;
	}
	for (int i = 0; i < 6; i++) {
		World late {};
		Party::init_world(late);
		late.scenery_templates["TEST_FIELD"] = field;
		mu_test(net_join(late, {.name = "Late", .host = "127.0.0.1", .port = server.network.options.port}).empty());
		party.all.push_back(&late);
		for (int frame = 0; frame < 200 && server.network.server.peers.size() < 2; frame++) {
			// another one in each frame, that is there already when the packet comes, or only chosen
			server.scenery.scenery_template = server.scenery.scenery_template.name == "TEST_FIELD" ? airfield : field;
			server.scenery.should_be_loaded = true;
			if ((frame + i) % 3 != 0) {
				sim_load(server);
			}
			party.frame();
			time_delay_millis(1);
		}
		mu_test(server.network.server.peers.size() == 2);
		party.wait([&] { return late.scenery.scenery_template.name == server.scenery.scenery_template.name && net_is_client(late.network)
			&& late.ground_objs.size() == server.ground_objs.size() && party.a.ground_objs.size() == server.ground_objs.size(); });
		net_leave(late);
		party.all.pop_back();
		party.wait([&] { return server.network.server.peers.size() == 1; });
	}
}

template<typename T>
static std::pair<NetMessage, mu::Vec<uint8_t>> _message(NetMessage kind, T message) {
	mu::Vec<uint8_t> bytes;
	auto stream = net_stream_writer(bytes);
	net_sync(stream, message);
	return {kind, bytes};
}

// messages that make sense, some bytes of them will be changed
static std::vector<std::pair<NetMessage, mu::Vec<uint8_t>>> _messages(const Party& party) {
	const auto& client = party.a.network.client;
	const NetRef anna {NetRef::AIRCRAFT, client.net_id}, host {NetRef::AIRCRAFT, party.server.aircrafts[0].id}, tank {NetRef::GROUND_OBJECT, 0};
	const auto state = net_state_of(party.a, party.a.aircrafts[0]);
	const auto time = party.server.sim.time;
	std::vector<std::pair<NetMessage, mu::Vec<uint8_t>>> all {
		_message(NetMessage::STATE, state),
		_message(NetMessage::FLY, NetAircraft { .token = 1, .name = "TEST_PLANE", .state = state }),
		_message(NetMessage::AIRCRAFT, NetAircraft { .id = 1000, .name = "TEST_PLANE", .damage_taken = 5, .state = state }),
		_message(NetMessage::SELF_DAMAGE, NetDamage { .taken = 1, .cause = DamageCause::GROUND }),
		_message(NetMessage::DAMAGE, NetDamage { .target = anna, .attacker = host, .taken = 2, .cause = DamageCause::WEAPON }),
		_message(NetMessage::DAMAGE, NetDamage { .target = tank, .attacker = anna, .taken = 2, .destroyed = true, .cause = DamageCause::WEAPON }),
		_message(NetMessage::SHOT_END, NetShotEnd { .id = 5 }),
		_message(NetMessage::ENVIRONMENT, net_environment_of(party.server)),
		_message(NetMessage::WELCOME, NetWelcome { .player = 2, .time = time, .scenery = "TEST_AIRFIELD", .scenery_hash = party.server.scenery.ground_objs_hash }),
		_message(NetMessage::PLAYERS, party.server.network.players),
		_message(NetMessage::CHAT, NetChat { .from = "me", .text = "hello" }),
		_message(NetMessage::LOADOUT, NetLoadout { .id = client.net_id, .items = {{WeaponKind::AIM9, 2}} }),
		_message(NetMessage::GROUND_POSE, NetGroundPose { .front = {0, 0, 1}, .speed = 5 }),
		_message(NetMessage::GROUND_OBJ, NetGroundObj { .index = GROUND_OBJ_NEW + 5, .name = "TEST_TANK", .tag = "T", .iff = 1 }),
		_message(NetMessage::GROUND_OBJ_GONE, (uint32_t) (GROUND_OBJ_NEW + 5)),
		_message(NetMessage::CLEARINGS, NetClearings {{{1, 2}, {300, 4}, 50}}),
	};
	for (const auto kind : {WeaponKind::GUN, WeaponKind::AIM120, WeaponKind::B500, WeaponKind::FLR, WeaponKind::FUEL}) {
		all.push_back(_message(NetMessage::SHOT, NetShot {
			.id = 77, .token = 3, .shooter = anna, .target = host, .kind = kind, .time = time, .position = state.position,
			.velocity = state.velocity, .speed_max = 1000, .turn_rate = 1, .seeker_angle = 0.5f,
		}));
	}
	return all;
}

// in any order
static bool _same_clearings(const World& a, const World& b) {
	const auto sorted = [](const World& world) {
		std::vector<std::array<float, 5>> all;
		for (const auto& c : world.scenery.nature.clearings) {
			all.push_back({c.a.x, c.a.y, c.b.x, c.b.y, c.radius});
		}
		std::sort(all.begin(), all.end());
		return all;
	};
	return sorted(a) == sorted(b);
}

TEST_SUITE(test_network_trees_are_gone_for_all) {
	TEST_NEEDS_SOCKETS();
	Party party;
	const auto count = [](const World& world) { return world.scenery.nature.clearings.size(); };
	party.run(1);
	mu_test(_same_clearings(party.server, party.a) && _same_clearings(party.server, party.b));

	// somebody parks in the woods, a game mode makes room for a race
	const auto before = count(party.server);
	aircraft_set_start(_own(party.a), StartInfo { .name = "WOODS", .position = {5000, 0, 5000}, .attitude = {1, 0, 0} });
	nature_clear(party.server.scenery.nature, {-3000, 0}, {-3000, 9000}, 100);
	party.wait([&] { return count(party.server) == before + 2 && count(party.a) == before + 2 && count(party.b) == before + 2; });
	mu_test(_same_clearings(party.server, party.a) && _same_clearings(party.server, party.b));

	// who comes later
	World late {};
	Party::init_world(late);
	party.join(late, "Late");
	party.wait([&] { return count(late) >= before + 2; });
	party.run(1);
	mu_test(_same_clearings(party.server, late) && _same_clearings(party.server, party.b));

	// and the next scenery begins with all of them again
	for (int i = 0; i < 100; i++) {
		nature_clear(party.server.scenery.nature, {i, 0}, {i, 0}, 10);
	}
	party.wait([&] { return count(party.b) >= before + 102 && count(party.a) >= before + 102; });
	party.server.scenery.should_be_loaded = true;
	party.wait([&] { return count(party.server) < 100 && count(party.b) < 100 && count(party.a) < 100; });
	party.run(2);
	mu_test(_same_clearings(party.server, party.a) && _same_clearings(party.server, party.b));
	net_leave(late);
	party.all.erase(std::find(party.all.begin(), party.all.end(), &late));
}

TEST_SUITE(test_network_survives_garbage) {
	TEST_NEEDS_SOCKETS();
	Party party(1);
	auto messages = _messages(party);
	NetSocket stranger;
	mu_test(net_socket_open(stranger, {NET_IP_LOOPBACK, 0}).empty());
	mu_defer(net_socket_close(stranger));
	const auto client = party.server.network.server.peers[0];
	const NetAddress to_server {NET_IP_LOOPBACK, party.server.network.options.port};
	std::mt19937 random(test_fuzz_seed());

	for (int i = 0; i < 10000 * test_fuzz_factor(); i++) {
		if (i % 500 == 0) {
			messages = _messages(party); // there are others now
		}
		// from a stranger to the server
		mu::Vec<uint8_t> packet;
		auto stream = net_stream_writer(packet);
		uint32_t magic = NET_MAGIC;
		uint8_t kind = 1 + random() % 6;
		net_sync(stream, magic);
		net_sync(stream, kind);
		for (int k = random() % 400; k > 0; k--) {
			packet.push_back(random());
		}
		net_socket_send(stranger, to_server, packet.data(), packet.size());

		// as if it came from the one who knows the session, to both sides
		const auto hostile = [&](World& world, NetChannel& channel, const NetAddress& from) {
			mu::Vec<uint8_t> bytes;
			auto out = net_stream_writer(bytes);
			uint32_t number = channel.last_packet_in + 1, confirmed = 0, first = channel.last_id_in + 1;
			double time = channel.peer_time, echo = -1, sim_time = channel.peer_sim_time;
			uint8_t count = 1, message = 1 + random() % 18;
			net_sync(out, channel.session);
			net_sync(out, number);
			net_sync(out, time);
			net_sync(out, echo);
			net_sync(out, sim_time);
			net_sync(out, confirmed);
			net_sync(out, first);
			net_sync(out, count);
			mu::Vec<uint8_t> content(random() % 200);
			for (auto& byte : content) {
				byte = random();
			}
			if (random() % 10) { // makes more sense, so it gets further
				const auto& known = messages[random() % messages.size()];
				message = (uint8_t) known.first;
				content = known.second;
				for (int k = random() % 4; k > 0 && !content.empty(); k--) {
					content[random() % content.size()] = random();
				}
			}
			auto size = (uint16_t) content.size();
			net_sync(out, message);
			net_sync(out, size);
			bytes.insert(bytes.end(), content.begin(), content.end());
			auto in = net_stream_reader(bytes.data(), bytes.size());
			(net_is_server(world.network) ? net_server_receive : net_client_receive)(world, from, NetPacketKind::DATA, in);
			channel.malformed = 0;
		};
		if (!party.server.network.server.peers.empty()) {
			auto& peer = party.server.network.server.peers[0];
			hostile(party.server, peer.channel, client.address);
			peer.leaves.clear();
		}
		if (net_is_client(party.a.network)) {
			hostile(party.a, party.a.network.client.channel, to_server);
			party.a.network.client.leaves.clear();
		}
		if (i % 20 == 0) {
			party.frame();
		}
	}
	mu_test(net_is_server(party.server.network));
	mu_test(party.server.network.server.peers.size() <= 1); // no stranger came in
	bool finite = true;
	for (const auto& aircraft : party.server.aircrafts) {
		finite = finite && glm::length(aircraft.translation) < 1e9f;
	}
	mu_test(finite);
}

TEST_SUITE(test_network_refuses_another_version) {
	TEST_NEEDS_SOCKETS();
	Party party(0);
	NetSocket socket;
	mu_test(net_socket_open(socket, {NET_IP_LOOPBACK, 0}).empty());
	mu_defer(net_socket_close(socket));
	mu::Vec<uint8_t> packet;
	auto stream = net_stream_writer(packet);
	uint32_t magic = NET_MAGIC;
	auto kind = (uint8_t) NetPacketKind::HELLO;
	uint16_t version = NET_VERSION + 1;
	uint64_t salt = 5;
	net_sync(stream, magic);
	net_sync(stream, kind);
	net_sync(stream, version);
	net_sync(stream, salt);
	const auto ask = [&](size_t size) {
		packet.resize(size);
		net_socket_send(socket, {NET_IP_LOOPBACK, party.server.network.options.port}, packet.data(), packet.size());
		for (int i = 0; i < 10; i++) {
			party.frame();
			time_delay_millis(1);
		}
		uint8_t data[NET_PACKET_MAX];
		NetAddress from;
		const size_t answer = net_socket_receive(socket, from, data, sizeof(data));
		mu_test(answer <= size); // no amplification
		return answer == 0 ? 0 : (int) data[4];
	};
	mu_test(ask(100) == 0); // too short to be worth an answer
	mu_test(ask(300) == (int) NetPacketKind::DENY);
}

// ground objects of a mission that runs on the server, and the ones that come and go later
TEST_SUITE(test_network_ground_objects) {
	TEST_NEEDS_SOCKETS();
	Party party;
	Mission mission {.title = "a test", .scenery = "TEST_AIRFIELD", .has_scenery_ground_objs = false, .has_scenery_traffic = false};
	mission.aircrafts.push_back({.name = "TEST_PLANE", .is_player = true, .iff = 2, .position = glm::vec3{0, -1500, 0}, .attitude = glm::vec3{},
		.speed = 100.0f, .landing_gear_is_out = false});
	mission.ground_objs.push_back({.name = "TEST_TANK", .pos = {3000, 0, 100}, .rotation = {1, 0, 0}, .tag = "ENEMY", .iff = 1});
	mu_test(mission_start(party.server, mission));
	const auto count = [](const World& world) { return world.ground_objs.size(); };
	const auto find = [](const World& world, const char* tag) -> const GroundObj* {
		const auto it = std::find_if(world.ground_objs.begin(), world.ground_objs.end(), [&](const auto& other) { return other.spawn.tag == tag; });
		return it == world.ground_objs.end() ? nullptr : &*it;
	};
	party.wait([&] { return party.server.mission.is_running && count(party.server) == 1 && count(party.a) == 1 && count(party.b) == 1; });
	const auto& there = *find(party.server, "ENEMY");
	for (const auto* world : {&party.a, &party.b}) {
		const auto* here = find(*world, "ENEMY");
		mu_test(here && here->spawn.iff == 1 && glm::distance(here->translation, there.translation) < 0.1f);
		mu_test(glm::dot(here->angles.front, there.angles.front) > 0.999f && here->scenery_index == there.scenery_index);
	}
	party.wait([&] { return net_puppet_find(party.server.network, party.server.network.players[1].aircraft) != nullptr; });
	mu_test(_own(party.a).iff == 2 && _own(party.b).iff == 2 && _seen(party.server, "Anna").iff == 2); // of the player's team

	// one more, that drives without a path that they know
	auto& truck = party.server.ground_objs.emplace_back(ground_obj_new(party.server.ground_obj_templates["TEST_TANK"], glm::translate(glm::vec3{0, 0, 500})));
	truck.spawn.tag = "NEW";
	truck.speed = 10;
	party.wait([&] { return find(party.a, "NEW") && find(party.b, "NEW"); });
	party.run(3);
	const auto distance = [&] { return glm::distance(find(party.a, "NEW")->translation, find(party.server, "NEW")->translation); };
	mu_test(find(party.server, "NEW")->translation.z > 510 && distance() < 3);

	// who comes later sees the same
	ground_obj_damage(party.server, 0, 1000, DamageCause::WEAPON, {});
	party.run(1);
	mu_test(find(party.a, "ENEMY")->damage.destroyed);
	net_leave(party.b);
	party.wait([&] { return party.server.network.server.peers.size() == 1; });
	World late {};
	party.all[2] = &late;
	Party::init_world(late);
	NetOptions options {.name = "Late", .host = "127.0.0.1", .port = party.server.network.options.port};
	mu_test(net_join(late, options).empty());
	party.wait([&] { return find(late, "NEW") && find(late, "ENEMY") && count(late) == 2; });
	mu_test(find(late, "ENEMY")->damage.destroyed && !find(late, "NEW")->damage.destroyed);

	party.server.ground_objs[1].should_be_removed = true;
	party.wait([&] { return count(party.a) == 1 && count(late) == 1; });
	mu_test(find(late, "ENEMY") != nullptr);
	net_leave(late);
	party.all.pop_back();
}

TEST_SUITE(test_network_scenery_hash_and_state) {
	World world {};
	airfield_world_init(world);
	const auto hash = world.scenery.ground_objs_hash;
	const int count = world.scenery.num_ground_objs;
	mu_test(count > 0 && hash != 0);
	scenery_load(world.scenery);
	mu_test(world.scenery.ground_objs_hash == hash && world.scenery.num_ground_objs == count);
	world.scenery.scenery_template.fld = fixture_path("scenery/field.fld");
	scenery_load(world.scenery);
	mu_test(world.scenery.ground_objs_hash != hash);

	NetAircraftState state { .time = 10, .velocity = {0, 0, 100}, .acceleration = {10, 0, 0} };
	mu_test(glm::distance(net_state_at(state, 10).position, {0, 0, 0}) < 0.001f);
	mu_test(glm::distance(net_state_at(state, 10.2).position, {0.2f, 0, 20}) < 0.01f);
	mu_test(net_state_at(state, 1e9).position.z <= 301); // a lost connection doesn't send it to the moon
	state.angular_velocity = {0, 1, 0};
	mu_test((net_state_at(state, 10.1).orientation * glm::vec3{0, 0, 1}).x > 0.05f);
}

// Anna behind Bob in fighters, both fly north with the same speed. All see them there.
static void _duel(Party& party, float distance) {
	for (auto* world : party.all) {
		world->aircraft_templates["fighter"] = AircraftTemplate {
			.short_name = "fighter",
			.dat = fixture_path("weapons/fighter.dat"),
			.dnm = fixture_path("aircraft/plane.dnm"),
			.collision = fixture_path("crash/body.srf"),
			.cockpit = fixture_path("aircraft/tetra.srf"),
		};
	}
	for (auto* world : {&party.a, &party.b}) {
		_own(*world).aircraft_template = world->aircraft_templates["fighter"];
		_own(*world).should_be_loaded = true;
		sim_load(*world);
		_fly(*world, {0, -2000, world == &party.a ? 0 : distance}, 0, 200);
	}
	_own(party.b).iff = 1;
	party.wait([&] {
		int fighters = 0;
		for (auto* world : party.all) {
			for (const auto& aircraft : world->aircrafts) {
				fighters += aircraft.aircraft_template.short_name == "fighter";
			}
		}
		return fighters == 6;
	});
	_fly(party.a, {0, -2000, 0}, 0, 200);
	_fly(party.b, {0, -2000, distance}, 0, 200);
	party.run(0.5);
}

static void _run_straight(Party& party, double secs, const std::function<void()>& every_frame = [] {}) {
	for (int i = 0; i < secs / SIM_DT; i++) {
		for (auto* world : {&party.a, &party.b}) {
			auto& self = _own(*world);
			if (!self.damage.destroyed) {
				airfield_put_in_air(self, {0, -2000, self.translation.z}, 0, 200);
			}
		}
		every_frame();
		party.frame();
	}
}

TEST_SUITE(test_network_guns) {
	TEST_NEEDS_SOCKETS();
	Party party;
	_duel(party, 300);
	const auto anna = party.a.network.player, bob = party.b.network.player;
	int seen = 0;
	_run_straight(party, 0.5, [&] {
		_own(party.a).weapons.trigger_gun = true;
		seen = std::max(seen, (int) party.b.projectiles.size());
	});
	mu_test(seen > 5); // Bob sees the rounds
	_run_straight(party, 1);
	const float taken = _own(party.b).damage.taken;
	mu_test(taken > 0);
	mu_test(taken == _seen(party.a, "Bob").damage.taken && taken == _seen(party.server, "Bob").damage.taken);
	_run_straight(party, 3, [&] { _own(party.a).weapons.trigger_gun = true; });
	_run_straight(party, 1.5);
	mu_test(_own(party.b).damage.destroyed && !_own(party.a).damage.destroyed);
	mu_test(net_player_find(party.b, anna)->kills == 1 && net_player_find(party.a, bob)->deaths == 1);
}

// The guns on the ground aim in every world, and only those of the server fire.
TEST_SUITE(test_network_guns_on_the_ground) {
	TEST_NEEDS_SOCKETS();
	Party party;
	Turret turret {.min = {-RADIANS_MAX / 2, -1}, .max = {RADIANS_MAX / 2, 1.5f}};
	turret.weapon = {.kind = WeaponKind::GUN, .rounds = 1000, .interval = 0.1f, .interval_max = 0.1f,
		.power = 0, .range = 3000, .speed = 900};
	turret.weapon.anti_air = true;
	const auto place = party.server.ground_objs[0].translation;
	for (auto* world : party.all) {
		world->ground_objs[0].turrets = {turret};
		world->ground_objs[0].spawn.iff = 3;
		_fly(*world, place + glm::vec3{1500, -500, 0}, 0, 100);
	}
	party.run(3);
	const auto& at_server = party.server.ground_objs[0].turrets[0];
	mu_test(at_server.weapon.rounds < 1000);
	mu_test(std::abs(at_server.actual.x) > 0.5f);
	for (auto* world : {&party.a, &party.b}) {
		const auto& here = world->ground_objs[0].turrets[0];
		mu_test(here.weapon.rounds == 1000);
		mu_test(glm::distance(here.actual, at_server.actual) < 0.1f);
	}
}

TEST_SUITE(test_network_missiles_and_loadouts) {
	TEST_NEEDS_SOCKETS();
	Party party;
	for (auto* world : party.all) {
		world->network.link.latency = 0.05f;
	}
	_duel(party, 1500);
	const auto has_missiles = [](const Aircraft& self) { return self.weapons.counts[(int) WeaponKind::AIM9X]; };
	auto& anna = _own(party.a);
	mu_test(aircraft_load_weapon(anna, "AIM9X", 1) >= 0 && has_missiles(anna) > 0);
	aircraft_select_weapon(anna, WeaponKind::AIM9X);
	_run_straight(party, 2);
	mu_test(has_missiles(_seen(party.b, "Anna")) == has_missiles(anna) && has_missiles(_seen(party.server, "Anna")) == has_missiles(anna));
	mu_test(_own(party.a).weapons.locked_target == _seen(party.a, "Bob").id);
	mu_test(aircraft_is_locked_on(party.b, _own(party.b)));

	mu_test(aircraft_fire_weapon(party.a, party.a.camera.aircraft - party.a.aircrafts.data(), WeaponKind::AIM9X));
	int follows = 0, explosions = 0;
	_run_straight(party, 5, [&] {
		follows += aircraft_missile_incoming(party.b, _own(party.b)) != -1;
		for (const auto& event : party.b.weapon_events) {
			explosions += event.kind == WeaponEventKind::EXPLODED && event.weapon == WeaponKind::AIM9X;
		}
	});
	mu_test(follows > 10); // Bob is warned
	mu_test(explosions == 1); // and sees it explode once
	mu_test(_own(party.b).damage.taken > 0 && _own(party.b).damage.taken == _seen(party.a, "Bob").damage.taken);
	mu_test(party.a.projectiles.empty() && party.b.projectiles.empty() && party.server.projectiles.empty());
	mu_test(party.b.network.shots.empty() && party.server.network.shots.empty());
}

TEST_SUITE(test_network_shots_that_nobody_can_fire) {
	TEST_NEEDS_SOCKETS();
	Party party;
	_duel(party, 300);
	auto& peer = party.server.network.server.peers[0];
	const auto shoot = [&](NetShot shot) {
		const auto count = party.server.projectiles.size();
		net_channel_send(party.a.network.client.channel, NetMessage::SHOT, shot);
		party.frame();
		time_delay_millis(2);
		party.frame();
		return party.server.projectiles.size() > count;
	};
	const auto& anna = _own(party.a);
	const NetShot fine { .kind = WeaponKind::GUN, .time = party.server.sim.time, .position = anna.translation, .velocity = {0, 0, 1900} };
	mu_test(shoot(fine));
	auto shot = fine;
	shot.position.x += 5000;
	mu_test(!shoot(shot)); // from somewhere else
	shot = fine;
	shot.velocity.x = 9000;
	mu_test(!shoot(shot)); // too fast
	shot = fine;
	shot.kind = WeaponKind::AIM9;
	shot.velocity = anna.velocity;
	shot.speed_max = 9000;
	shot.turn_rate = 40;
	mu_test(shoot(shot));
	for (const auto& projectile : party.server.projectiles) {
		mu_test(projectile.speed_max <= 4 * 341 + 1000 && projectile.turn_rate < 2); // as any other
	}

	// more rounds than the gun has
	int accepted = 0;
	for (int i = 0; i < 500; i++) {
		net_channel_send(party.a.network.client.channel, NetMessage::SHOT, fine, false);
	}
	const auto before = party.server.weapon_events.size();
	party.frame();
	time_delay_millis(5);
	party.frame();
	for (const auto& event : party.server.weapon_events) {
		accepted += event.kind == WeaponEventKind::FIRED;
	}
	mu_test(accepted < 80 + (int) before);
	mu_test(peer.channel.malformed == 0);
}
