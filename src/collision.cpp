#include "world.h"

namespace sys {

	void models_handle_collision(World& world) {
		DEF_SYSTEM

		world.collisions.clear();

		if (!world.settings.handle_collision) {
			return;
		}

		// adhoc entity query
		struct Entity {
			AABB* aabb;
			int index;
			bool visible, is_aircraft;
		};
		mu::Vec<Entity> e;
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& a = world.aircrafts[i];
			e.push_back(Entity {
				.aabb = &a.current_aabb,
				.index = i,
				.visible = a.visible,
				.is_aircraft = true,
			});
		}
		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			auto& g = world.ground_objs[i];
			e.push_back(Entity {
				.aabb = &g.current_aabb,
				.index = i,
				.visible = g.visible,
				.is_aircraft = false,
			});
		}

		// test collision
		for (uint32_t i = 0; e.size() > 1 && i < e.size()-1 && e[i].is_aircraft; i++) {
			if (e[i].visible == false) {
				continue;
			}

			for (uint32_t j = i+1; j < e.size(); j++) {
				if (e[j].visible && aabbs_intersect(*e[i].aabb, *e[j].aabb)) {
					world.collisions.push_back(Collision {
						.aircraft = e[i].index,
						.other = e[j].index,
						.other_is_aircraft = e[j].is_aircraft,
					});
				}
			}
		}

	}

	void collisions_prepare_render(World& world) {
		DEF_SYSTEM

		if (!world.settings.handle_collision) {
			return;
		}

		for (const auto& c : world.collisions) {
			TEXT_OVERLAY("{}[air] collided with {}[{}]", world.aircrafts[c.aircraft].aircraft_template.short_name,
				c.other_is_aircraft ? world.aircrafts[c.other].aircraft_template.short_name : world.ground_objs[c.other].ground_obj_template.short_name,
				c.other_is_aircraft ? "air":"gro");
		}

		// render boxes as lines (12 edges per aabb)
		const auto add_box = [&world](const AABB& aabb, int index, bool is_aircraft) {
			constexpr glm::vec3 RED {1,0,0};
			constexpr glm::vec3 BLU {0,0,1};

			bool collided = false;
			for (const auto& c : world.collisions) {
				collided = collided
					|| (is_aircraft && c.aircraft == index)
					|| (is_aircraft == c.other_is_aircraft && c.other == index);
			}
			canvas_add(world.canvas, canvas::Box {
				.translation = aabb.min,
				.scale = aabb.max - aabb.min,
				.color = collided ? RED : BLU,
			});
		};
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			const auto& a = world.aircrafts[i];
			if (a.visible && a.render_aabb) {
				add_box(a.current_aabb, i, true);
			}
		}
		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			const auto& g = world.ground_objs[i];
			if (g.visible && g.render_aabb) {
				add_box(g.current_aabb, i, false);
			}
		}
	}

} // namespace sys
