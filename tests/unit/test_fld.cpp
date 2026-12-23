#include "src/parser.h"
#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

static Field _field_from(mu::StrView str) {
	auto parser = parser_from_str(str);
	return _field_from_fld_str(parser);
}

// one of everything that the original files have
constexpr auto EVERYTHING = R"(FIELD
FLDVERSION 20150228
FLDNAME "Test Island"
TEXMAN TEXTURE "sign"
TEXMAN TEXTUREFORMAT .png
TEXMAN TEXTUREFILE "C:/sign.png"
TEXMAN TEXTUREFILTER NEAREST
TEXMAN RANDOMNOISE 0.05
TEXMAN TEXTUREDATA 2
TEXMAN QUJD
TEXMAN REVG
TEXMAN ENDTEXTURE
GND 255 0 51
SKY 0 255 0
GNDSPECULAR TRUE
DEFAREA WATER
BASEELV 1000.00ft
MAGVAR 9.00deg
CANRESUME FALSE
AIRROUTE
LABEL "NORTH"
AIRPORT ILS:RW36 ILS:RW18 APPROACH:18520.10m DEPTALT:500.00ft LABEL:HOME ALT:1000.00ft
FIX LABEL:ALPHA ALT:5000.00ft
CARRIER APPROACH:100.00m DEPTALT:10.00m LABEL:SHIP ALT:20.00m
VOR LABEL:V1 ALT:30.00m
NDB LABEL:N1 ALT:40.00m
ENDAIRROUTE

PCK "sub.fld" 12
FIELD
GND 0 0 200
SKY 0 0 200
DEFAREA NOAREA
RGN
ARE -1.00 -2.00  3.00 4.00
SUB DEADLOCKFREEAP
POS 0.00 0.00 0.00 0 0 0
ID 4
TAG "HOME"
END


PCK a.ter 17
TerrMesh
SPEC FALSE
NBL 1 1
TMS 10.00 20.00
CBE 0.00 100.00 0 0 255 255 0 0
BOT 255 0 0
RIG 0 255 0
TOP 0 0 255
LEF 255 255 255
BLO 1.00 L 1 0 0 255 0 0 255 0
BLO 2.00
BLO 3.00
BLO 4.00
END

PCK "a.pc2" 52
Pict2
PLG
DST 2000.00
SPEC TRUE
COL 255 0 0
VER 0.00 0.00
VER 10.00 0.00
VER 10.00 10.00
VER 0.00 10.00
ENDO
GQS
COL 255 0 0
CL2 0 0 255
VER 0.00 0.00
VER 1.00 0.00
VER 0.00 1.00
VER 1.00 1.00
ENDO
QST
COL 1 1 1
VER 0.00 0.00
VER 1.00 0.00
VER 0.00 1.00
VER 1.00 1.00
ENDO
QDR
COL 1 1 1
TXL "sign"
VER 0.00 0.00
TXC 0.00 1.00
VER 1.00 0.00
TXC 1.00 1.00
VER 1.00 1.00
TXC 1.00 0.00
VER 0.00 1.00
TXC 0.00 0.00
ENDO
APL
COL 255 255 255
VER 0.00 0.00
VER 0.00 30.00
ENDO
PLL
COL 1 1 1
VER 0.00 0.00
VER 0.00 30.00
VER 9.00 30.00
ENDO
ENDPICT

FLD
FIL "sub.fld"
POS 1.00 2.00 3.00 16384 0 0
ID 0
END
TER
FIL a.ter
POS 0.00 0.00 0.00 0 0 0
ID 1
TAG "hill"
END
PC2
FIL "a.pc2"
POS 0.00 0.00 0.00 0 0 0
ID 0
END
PLT
FIL "a.pc2"
POS 5.00 0.00 0.00 0 0 0
ID 0
END
PST
ISLOOP TRUE
AREA LAND
PNT 0.00 0.00 0.00
PNT 1.00 2.00 0.00
FIL ""
POS 0.00 0.00 0.00 0 0 0
ID 2
TAG "SHIPWAY"
END
GOB
POS 1.00 2.00 3.00 0 0 32768
ID 0
TAG "SHIP"
NAM TEST_TANK
IFF 3
FLG 128
MPN "SHIPWAY"
MPS
PMT
END
AOB
POS 0.00 1000.00 0.00 0 0 0
ID 0
NAM TEST_PLANE
IFF 1
FLG 0
FUEL 80%
SPEED 100.00m/s
LOWFUEL 0.00
ACTION FLYAIRROUTE "NORTH"
CMD CTLLDGEA FALSE
END
)";

TEST_SUITE(test_fld_everything) {
	LogCounter logs;
	const auto field = _field_from(EVERYTHING);
	mu_test(logs.warnings == 0 && logs.errors == 0);

	mu_test(field.version == 20150228);
	mu_test(field.title == "Test Island");
	mu_test(field.ground_color == glm::vec3(1, 0, 0.2f));
	mu_test(field.sky_color == glm::vec3(0, 1, 0));
	mu_test(field.ground_specular);
	mu_test(field.default_area == AreaKind::WATER);
	mu_test(almost_equal(field.base_elevation, 304.8f));
	mu_test(almost_equal(field.magnetic_variation, glm::radians(9.0f)));
	mu_test(field.can_resume == false);

	mu_test(field.pending_textures.size() == 1);
	const auto& texture = field.pending_textures[0];
	mu_test(texture.name == "sign" && texture.filter == GpuFilter::NEAREST && almost_equal(texture.random_noise, 0.05f));
	mu_test(mu::StrView((const char*) texture.png_data.data(), texture.png_data.size()) == "ABCDEF");

	using PointKind = AirRoute::Point::Kind;
	mu_test(field.air_routes.size() == 1 && field.air_routes[0].name == "NORTH");
	const auto& points = field.air_routes[0].points;
	mu_test(points.size() == 5);
	mu_test(points[0].kind == PointKind::AIRPORT && points[0].label == "HOME");
	mu_test(points[0].ils == mu::Vec<mu::Str>({"RW36", "RW18"}));
	mu_test(almost_equal(points[0].approach_distance, 18520.1f) && almost_equal(points[0].departure_altitude, 152.4f));
	mu_test(points[1].kind == PointKind::FIX && points[1].label == "ALPHA" && almost_equal(points[1].altitude, 1524.0f));
	mu_test(points[2].kind == PointKind::CARRIER && points[3].kind == PointKind::VOR && points[4].kind == PointKind::NDB);

	mu_test(field.subfields.size() == 1);
	const auto& subfield = field.subfields[0];
	mu_test(subfield.name == "sub.fld" && subfield.default_area == AreaKind::NOAREA);
	mu_test(subfield.translation == glm::vec3(1, -2, 3)); // +y is down
	mu_test(almost_equal(subfield.rotation.x, RADIANS_MAX / 4));
	mu_test(subfield.regions.size() == 1);
	mu_test(subfield.regions[0].min == glm::vec2(-1, -2) && subfield.regions[0].max == glm::vec2(3, 4));
	mu_test(subfield.regions[0].id == FieldID::AIRPORT_AREA && subfield.regions[0].tag == "HOME");
	mu_test(subfield.regions[0].deadlock_free_airport);

	mu_test(field.terr_meshes.size() == 1);
	const auto& terrain = field.terr_meshes[0];
	mu_test(terrain.name == "a.ter" && terrain.tag == "hill" && terrain.id == FieldID::RUNWAY);
	mu_test(terrain.scale == glm::vec2(10, 20));
	mu_test(terrain.nodes_height == mu::Vec<mu::Vec<float>>({{1, 2}, {3, 4}}));
	mu_test(terrain.blocks[0][0].orientation == Block::LEFT);
	mu_test(terrain.blocks[0][0].faces_color[0] == glm::vec4(0, 0, 1, 1));
	mu_test(terrain.blocks[0][0].faces_color[1].a == 0); // hidden
	mu_test(terrain.gradient.enabled && terrain.gradient.top_y == -100 && terrain.gradient.top_color == glm::vec3(1, 0, 0));
	mu_test(terrain.bottom_side_color == glm::vec4(1, 0, 0, 1) && terrain.right_side_color == glm::vec4(0, 1, 0, 1));
	mu_test(terrain.top_side_color == glm::vec4(0, 0, 1, 1) && terrain.left_side_color == glm::vec4(1, 1, 1, 1));

	using Kind = Primitive2D::Kind;
	mu_test(field.pictures.size() == 2); // the same twice
	mu_test(field.pictures[1].translation.x == 5);
	const auto& primitives = field.pictures[1].primitives;
	mu_test(primitives.size() == 6);
	mu_test(primitives[0].kind == Kind::POLYGON && primitives[0].vertices.size() == 6);
	mu_test(primitives[0].max_distance == 2000 && primitives[0].specular && primitives[0].color == glm::vec3(1, 0, 0));
	mu_test(primitives[1].kind == Kind::GRADATION_QUAD_STRIPS && primitives[1].gradient_color2 == glm::vec3(0, 0, 1));
	mu_test(primitives[1].vertices.size() == 6 && primitives[2].vertices.size() == 6);
	mu_test(primitives[3].kind == Kind::QUADRILATERAL && primitives[3].tex_name == "sign");
	mu_test(primitives[3].tex_coords.size() == 6);
	mu_test(primitives[4].kind == Kind::APPROACH_LIGHTS && primitives[4].vertices.size() == 2);
	mu_test(primitives[5].kind == Kind::LINE_SEGMENTS && primitives[5].vertices.size() == 3);

	mu_test(field.ground_paths.size() == 1);
	const auto& path = field.ground_paths[0];
	mu_test(path.is_loop && path.area == AreaKind::LAND && path.tag == "SHIPWAY" && (int) path.id == 2);
	mu_test(path.points == mu::Vec<glm::vec3>({{0, 0, 0}, {1, -2, 0}}));

	mu_test(field.gobs.size() == 1);
	const auto& gob = field.gobs[0];
	mu_test(gob.name == "TEST_TANK" && gob.tag == "SHIP" && gob.iff == 3 && gob.flags == 128);
	mu_test(gob.path_tag == "SHIPWAY" && gob.mps && gob.is_primary_target);
	mu_test(gob.pos == glm::vec3(1, -2, 3) && almost_equal(gob.rotation.z, RADIANS_MAX / 2));

	mu_test(field.aircraft_spawns.size() == 1);
	const auto& spawn = field.aircraft_spawns[0];
	mu_test(spawn.name == "TEST_PLANE" && spawn.iff == 1 && spawn.pos.y == -1000);
	mu_test(almost_equal(spawn.fuel, 0.8f) && spawn.speed == 100 && !spawn.landing_gear_is_out);
	mu_test(spawn.action == "FLYAIRROUTE" && spawn.air_route == "NORTH");
}

// every line replaced by nonsense, or missing: something may be skipped, but the rest is there
TEST_SUITE(test_fld_malformed_lines) {
	const mu::StrView str = EVERYTHING;
	int skipped = 0;
	for (size_t line = str.find('\n') + 1; line < str.size(); line = str.find('\n', line) + 1) {
		const auto end = str.find('\n', line);
		for (const auto garbage : {"", "garbage\n", "NBL -1 99999999999999999999\n", "PCK \"x\" 99999999999\n", "POS 1 2\n", "VER nan\n"}) {
			const auto field = _field_from(mu::Str(str.substr(0, line)) + garbage + mu::Str(str.substr(end+1)));
			const int found = !field.subfields.empty() + !field.terr_meshes.empty() + !field.pictures.empty()
				+ !field.ground_paths.empty() + !field.gobs.empty() + !field.aircraft_spawns.empty();
			skipped += found < 6;
			mu_test(found >= 4); // the one with the line, and the next one if an END is missing
		}
	}
	mu_test(skipped > 0);
	memory_reset_tmp();
}

TEST_SUITE(test_fld_only_malformed_part_is_skipped) {
	LogCounter logs;
	const auto field = _field_from(
		"FIELD\nGND 1 2 3\nWHATISTHIS 1\nWHATISTHIS 2\nSKY 1 2 3\n"
		"PCK \"p\" 9\nPict2\nTRI\nCOL 1 2 3\nVER 0 0\nENDO\nNEW\nENDO\nPST\nCOL 255 0 0\nVER 1 1\nENDO\nENDPICT\n"
		"PC2\nFIL \"p\"\nPOS 0 0 0 0 0 0\nID 0\nEND\n"
		"PC2\nFIL \"nothing\"\nPOS 0 0 0 0 0 0\nID 0\nEND\n"
		"GOB\nPOS 0 0 0 0 0 0\nID 0\nNAM A\nNEW 1\nIFF 0\nEND\n");
	mu_test(logs.warnings == 3); // WHATISTHIS once, both NEW
	mu_test(logs.errors == 2);   // the triangle and nothing
	mu_test(field.sky_color == glm::vec3(1, 2, 3) / 255.0f);
	mu_test(field.pictures.size() == 1 && field.pictures[0].primitives.size() == 1);
	mu_test(field.gobs.size() == 1 && field.gobs[0].name == "A");
}

// a file can't make the parser call itself until the stack is full
TEST_SUITE(test_fld_fields_in_fields_forever) {
	mu::Str str = "GND 0 0 0\n";
	for (int i = 1; i <= 300; i++) {
		str = mu::str_format("PCK \"{}\" {}\nFIELD\n{}FLD\nFIL \"{}\"\nPOS 0 0 0 0 0 0\nID 0\nEND\n", i, 7*i - 5, str, i);
	}
	int depth = 0;
	const auto field = _field_from("FIELD\n" + str);
	for (const Field* f = &field; !f->subfields.empty(); f = &f->subfields[0]) {
		depth++;
	}
	mu_test(depth > 3 && depth < 100);
}

// one that isn't at the end of a line made it wait forever
TEST_SUITE(test_fld_tab_in_an_air_route) {
	const auto field = _field_from("FIELD\nAIRROUTE\nFIX LABEL:A \t ALT:10.00m\t\nVOR LABEL:B\nENDAIRROUTE\nEND\n");
	mu_test(field.air_routes.size() == 1);
}

TEST_SUITE(test_stp_everything) {
	LogCounter logs;
	const auto starts = start_info_from_stp_file(fixture_path("scenery/everything.stp"));

	mu_test(logs.warnings == 1 && logs.errors == 0);
	mu_test(starts.size() == 2);
	mu_test(starts[0].iff == 2 && starts[0].carrier == "SHIP");
	mu_test(starts[0].carrier_position == glm::vec3(1, -15, -3));
	mu_test(almost_equal(starts[0].carrier_attitude.x, RADIANS_MAX / 4));
	mu_test(almost_equal(starts[0].position, glm::vec3(100, -15.24f, 0)));
	mu_test(almost_equal(starts[0].attitude.x, RADIANS_MAX / 2));
	mu_test(std::abs(starts[0].speed - 5.14444f) < 0.001f && starts[0].throttle == 0.5f && !starts[0].landing_gear_is_out);
	mu_test(starts[1].iff == -1 && starts[1].carrier.empty() && starts[1].position.y == -1);
}
