#include "world.h"

namespace sys {

	void models_handle_collision(World& world) {
		DEF_SYSTEM

		if (!world.settings.handle_collision) {
			return;
		}

		// adhoc entity query
		struct Entity {
			AABB* aabb;
			const char* name;
			bool render_aabb, visible, is_aircraft, collided;
		};
		mu::Vec<Entity> e(mu::memory::tmp());
		for (auto& a : world.aircrafts) {
			e.push_back(Entity {
				.aabb = &a.current_aabb,
				.name = a.aircraft_template.short_name.c_str(),
				.render_aabb = a.render_aabb,
				.visible = a.visible,
				.is_aircraft = true,
				.collided = false,
			});
		}
		for (auto& g : world.ground_objs) {
			e.push_back(Entity {
				.aabb = &g.current_aabb,
				.name = g.ground_obj_template.short_name.c_str(),
				.render_aabb = g.render_aabb,
				.visible = g.visible,
				.is_aircraft = false,
				.collided = false,
			});
		}

		// test collision
		for (uint32_t i = 0; e.size() > 1 && i < e.size()-1 && e[i].is_aircraft; i++) {
			if (e[i].visible == false) {
				continue;
			}

			for (uint32_t j = i+1; j < e.size(); j++) {
				if (e[j].visible && aabbs_intersect(*e[i].aabb, *e[j].aabb)) {
					e[i].collided = true;
					e[j].collided = true;
					TEXT_OVERLAY("{}[air] collided with {}[{}]", e[i].name, e[j].name, e[j].is_aircraft ? "air":"gro");
				}
			}
		}

		// render boxes as lines (12 edges per aabb)
		constexpr glm::vec3 RED {1,0,0};
		constexpr glm::vec3 BLU {0,0,1};
		for (int i = 0; i < e.size(); i++) {
			if (e[i].visible && e[i].render_aabb) {
				canvas_add(world.canvas, canvas::Box {
					.translation = e[i].aabb->min,
					.scale = e[i].aabb->max - e[i].aabb->min,
					.color = e[i].collided ? RED : BLU,
				});
			}
		}
	}

} // namespace sys
