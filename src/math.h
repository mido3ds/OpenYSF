#pragma once

#include <glm/vec3.hpp> // glm::vec3
#include <glm/vec4.hpp> // glm::vec4
#include <glm/mat4x4.hpp> // glm::mat4
#include <glm/ext/matrix_transform.hpp> // glm::translate, glm::rotate, glm::scale
#include <glm/ext/matrix_clip_space.hpp> // glm::perspective
#include <glm/gtc/type_ptr.hpp> // glm::value_ptr
#include <glm/gtx/transform.hpp>
#include <glm/gtx/norm.hpp> // glm::length2
#include <glm/gtc/quaternion.hpp> // glm::quat, glm::angleAxis

#include <mu/utils.h>

// YS angle format, a turn is 0x10000: crescent.fld turns its runways by 60 and 80 degrees, and writes 10922.67 and 14563.56
constexpr float YS_MAX      = 0x10000;
constexpr float RADIANS_MAX = 6.283185307179586f;
constexpr float DEGREES_MAX = 360.0f;

// euclidean modulo (https://stackoverflow.com/a/52529440)
// always positive
constexpr
inline int mod(int a, int b) {
	const auto r = a % b;
	if (r < 0) {
		// return r + (b < 0) ? -b : b; // avoid this form: it is UB when b == INT_MIN
		return (b < 0) ? r - b : r + b;
	}
	return r;
}

static_assert(mod(+7, +3) == 1);
static_assert(mod(+7, -3) == 1);
static_assert(mod(-7, +3) == 2);
static_assert(mod(-7, -3) == 2);
static_assert(mod(0-1, 5) == 4);

// region R = { (x, y, z) | min.x<=x<=max.x, min.y<=y<=max.y, min.z<=z<=max.z }
struct AABB {
	glm::vec3 min, max;
};

// no intersection if separated along an axis
// overlapping on all axes means AABBs are intersecting
inline bool aabbs_intersect(const AABB& a, const AABB& b) {
	return glm::all(glm::greaterThanEqual(a.max, b.min)) && glm::all(glm::greaterThanEqual(b.max, a.min));
}

// The box around the given one after m moves and turns it. An empty box (min > max) stays empty and intersects nothing.
AABB aabb_transform(const AABB& self, const glm::mat4& m);

// margin of error
constexpr double EPS = 0.001;

inline bool almost_equal(const glm::vec3& a, const glm::vec3& b) {
	const auto c = a - b;
	return ::fabs(c.x) < EPS && ::fabs(c.y) < EPS && ::fabs(c.z) < EPS;
}

inline bool almost_equal(const glm::vec2& a, const glm::vec2& b) {
	const auto c = a - b;
	return ::fabs(c.x) < EPS && ::fabs(c.y) < EPS;
}

inline bool almost_equal(const glm::vec4& a, const glm::vec4& b) {
	const auto c = a - b;
	return ::fabs(c.x) < EPS && ::fabs(c.y) < EPS && ::fabs(c.z) < EPS && ::fabs(c.w) < EPS;
}

inline bool almost_equal(const float& a, const float& b) {
	return ::fabs(a - b) < EPS;
}

// http://paulbourke.net/geometry/pointlineplane/
// http://paulbourke.net/geometry/pointlineplane/lineline.c
bool lines_intersect(const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& p4);

bool lines2d_intersect(const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3, const glm::vec2& p4);

mu::Vec<uint32_t> polygons_to_triangles(const mu::Vec<glm::vec3>& vertices, const mu::Vec<uint32_t>& orig_indices, const glm::vec3& center);

mu::Vec<uint32_t> polygons2d_to_triangles(const mu::Vec<glm::vec2>& vertices, mu::memory::Allocator* allocator = mu::memory::default_allocator());

template<typename T>
inline T clamp(T x, T lower_limit, T upper_limit) {
	if (x > upper_limit) {
		return upper_limit;
	}
	if (x < lower_limit) {
		return lower_limit;
	}
	return x;
}

// From coordinates of a thing to the ones of what it is in: translation in metres, +y is down, rotation in radians.
// rotation is {heading, pitch, bank} as all YSFLIGHT files have it: heading is counter-clockwise seen from above, pitch
// is nose up, bank is right wing up, and the thing banks first, then pitches, then turns to its heading.
// Only this order and these signs bring runways, swing-wings, main gears and wing-tip lights to where they belong.
glm::mat4 transformation_matrix(glm::vec3 translation, glm::vec3 rotation);

struct LocalEulerAngles {
	float roll, pitch, yaw;
	glm::vec3 up {0, -1, 0}, front {0, 0, 1};
};

glm::mat4 local_euler_angles_matrix(const LocalEulerAngles& self, glm::vec3 pos);

void local_euler_angles_rotate(LocalEulerAngles& self, float delta_yaw, float delta_pitch, float delta_roll);

inline LocalEulerAngles local_euler_angles_from_quat(const glm::quat& q) {
	glm::vec3 front = q * glm::vec3(0.0f, 0.0f, 1.0f);
	glm::vec3 up = -(q * glm::vec3(0.0f, 1.0f, 0.0f));
	return LocalEulerAngles{0.0f, 0.0f, 0.0f, up, front};
}

// of a matrix that only translates and rotates
inline LocalEulerAngles local_euler_angles_from_mat(const glm::mat4& m) {
	return LocalEulerAngles { .up = -glm::vec3(m[1]), .front = glm::vec3(m[2]) };
}

// line segments: [0, 1, 2, 3]
// lines:         [0, 1, 1, 2, 2, 3]
mu::Vec<glm::vec2> line_segments_to_lines(const mu::Vec<glm::vec2>& line_segments);

// f(x) = a*x^2 + b*x + c
// consts = {a,b,c}
using QuadraticFuncConsts = glm::vec3;

// using center and a point on parabola
QuadraticFuncConsts quad_func_new(glm::vec2 c, glm::vec2 p);

// f(x)
inline float quad_func_eval(QuadraticFuncConsts c, float x) {
	return c[0]*x*x + c[1]*x + c[2];
}

// f(x) = a*x + b
// consts = {a,b}
using LinearFuncConsts = glm::vec2;

LinearFuncConsts linear_func_new(glm::vec2 p1, glm::vec2 p2);

// f(x)
inline float linear_func_eval(LinearFuncConsts c, float x) {
	return c[0]*x + c[1];
}

namespace fmt {
	template<>
	struct formatter<glm::uvec2> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::uvec2 &v, FormatContext &ctx) {
			return fmt::format_to(ctx.out(), "glm::uvec2{{{}, {}}}", v.x, v.y);
		}
	};

	template<>
	struct formatter<glm::vec2> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::vec2 &v, FormatContext &ctx) {
			return fmt::format_to(ctx.out(), "glm::vec2{{{}, {}}}", v.x, v.y);
		}
	};

	template<>
	struct formatter<glm::vec3> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::vec3 &v, FormatContext &ctx) {
			return fmt::format_to(ctx.out(), "glm::vec3{{{}, {}, {}}}", v.x, v.y, v.z);
		}
	};

	template<>
	struct formatter<glm::vec4> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::vec4 &v, FormatContext &ctx) {
			return fmt::format_to(ctx.out(), "glm::vec4{{{}, {}, {}, {}}}", v.x, v.y, v.z, v.w);
		}
	};

	template<>
	struct formatter<glm::mat3> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::mat3 &m, FormatContext &ctx) {
			return fmt::format_to(
				ctx.out(),
				"glm::mat3{{\n"
				" {} {} {}\n"
				" {} {} {}\n"
				" {} {} {}\n"
				"}}",
				m[0][0], m[1][0], m[2][0],
				m[0][1], m[1][1], m[2][1],
				m[0][2], m[1][2], m[2][2]
			);
		}
	};

	template<>
	struct formatter<glm::mat4> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const glm::mat4 &m, FormatContext &ctx) {
			return fmt::format_to(
				ctx.out(),
				"glm::mat4{{\n"
				" {} {} {} {}\n"
				" {} {} {} {}\n"
				" {} {} {} {}\n"
				" {} {} {} {}\n"
				"}}",
				m[0][0], m[0][1], m[0][2], m[0][3],
				m[1][0], m[1][1], m[1][2], m[1][3],
				m[2][0], m[2][1], m[2][2], m[2][3],
				m[3][0], m[3][1], m[3][2], m[3][3]
			);
		}
	};

	template<>
	struct formatter<AABB> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const AABB &s, FormatContext &ctx) {
			return fmt::format_to(ctx.out(), "AABB{{max: {}, min: {}}}", s.min, s.max);
		}
	};
}
