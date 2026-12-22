#pragma once

#include "field.h"
#include "stp.h"
#include "templates.h"

struct Scenery {
	SceneryTemplate scenery_template;
	Field root_fld;
	mu::Vec<StartInfo> start_infos;

	bool should_be_loaded;
};

Scenery scenery_new(SceneryTemplate& scenery_template);

void scenery_load(Scenery& self);

void scenery_unload(Scenery& self);
