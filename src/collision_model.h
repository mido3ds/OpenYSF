#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "math.h"

struct Model;

// The shape of an aircraft or a ground object for collisions, in its own coordinates.
// Only the surface counts, because hangars, tunnels and bridges are open: what is inside without touching doesn't collide.
struct CollisionModel {
	mu::Vec<glm::vec3> vertices; // 3 for each triangle
	AABB aabb;
	float radius; // of the sphere around the origin that has all of it
};

// vertices: 3 for each triangle
CollisionModel collision_model_new(mu::Vec<glm::vec3>&& vertices);

CollisionModel collision_model_from_box(const AABB& box);

// .srf or .dnm, has no vertices if the file is missing or malformed
CollisionModel collision_model_from_file(mu::StrView path);

// all faces of a model that isn't animated
CollisionModel collision_model_from_model(const Model& model);

// Does the surface of a touch the one of b while a moves from one place to another? It can't be too fast or too thin
// to be seen. Give the same place twice if nothing moves.
// from, to: from the coordinates of a to the ones of b, translation and rotation only.
// point: where they touch, in the coordinates of b.
// shortcut: every vertex moves on a straight line, call it in smaller steps if something turns by more than about
// 20 degrees at once
bool collision_models_touch(const CollisionModel& a, const CollisionModel& b, const glm::mat4& from, const glm::mat4& to, glm::vec3& point);

// The first point of the model on the way from `from` to `to`.
// t: 0 at from, 1 at to. normal: unit length, on the side that the segment comes from.
bool collision_model_segment_hit(const CollisionModel& self, const glm::vec3& from, const glm::vec3& to, float& t, glm::vec3& normal);
