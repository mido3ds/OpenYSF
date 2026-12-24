// Compiles src/shaders when the game is built, so that it neither needs a compiler nor files when it runs.
//
//   open-ysf-shaders [--web] <out.h> <name.vert|name.frag>...
//
// For each file the header gets a GpuShader (src/gpu.h): SPIR-V for Vulkan, the source for Metal, and what SDL_GPU wants to know.
// With --web it's the source for WebGL 2 in place of these two, and the shaders are compiled with WEB defined.
//
// Bindings are those that SDL_CreateGPUShader() asks for. What a shader reads has the number that
// Vulkan needs, this tool finds the ones of Metal. The attributes of vertices are packed in the order of their
// location. Those that begin with `instance_` come from a buffer of their own, with one entry for each instance.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <SPIRV/GlslangToSpv.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <spirv_msl.hpp>

using std::string;
namespace fs = std::filesystem;

static string read_file(const fs::path& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		throw std::runtime_error("can't read " + path.string());
	}
	std::stringstream out;
	out << file.rdbuf();
	return out.str();
}

// with all that it includes, each file once
static string with_includes(const fs::path& path, std::vector<fs::path>& seen) {
	if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
		return "";
	}
	seen.push_back(path);

	std::stringstream lines(read_file(path)), out;
	const string name = path.filename().string();
	string line;
	for (int number = 1; std::getline(lines, line); number++) {
		constexpr const char* INCLUDE = "#include \"";
		if (line.rfind(INCLUDE, 0) == 0) {
			const size_t begin = string(INCLUDE).size();
			const auto other = path.parent_path() / line.substr(begin, line.find('"', begin) - begin);
			out << "#line 1 \"" << other.filename().string() << "\"\n" << with_includes(other, seen);
			out << "#line " << number + 1 << " \"" << name << "\"\n";
		} else {
			out << line << "\n";
		}
	}
	return out.str();
}

struct Stage {
	EShLanguage glslang;
	spv::ExecutionModel model;
	const char *sdl, *macro;
	unsigned resources, uniforms; // descriptor sets
};

static const std::map<string, Stage> STAGES {
	{".vert", {EShLangVertex, spv::ExecutionModelVertex, "GpuStage::VERTEX", "VERTEX", 0, 1}},
	{".frag", {EShLangFragment, spv::ExecutionModelFragment, "GpuStage::FRAGMENT", "FRAGMENT", 2, 3}},
};

static std::vector<uint32_t> compile(const fs::path& path, const Stage& stage, bool is_web) {
	std::vector<fs::path> seen;
	const string source = "#version 450\n#extension GL_GOOGLE_cpp_style_line_directive : require\n"
		"#define " + string(stage.macro) + (is_web ? "\n#define WEB" : "") + "\n#line 1 \"" + path.filename().string() + "\"\n" + with_includes(path, seen);
	const char* text = source.c_str();

	glslang::TShader shader(stage.glslang);
	shader.setStrings(&text, 1);
	shader.setEnvInput(glslang::EShSourceGlsl, stage.glslang, glslang::EShClientVulkan, 100);
	shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
	shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
	const auto messages = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
	glslang::TProgram program;
	if (!shader.parse(GetDefaultResources(), 450, false, messages)) {
		throw std::runtime_error(path.string() + ":\n" + shader.getInfoLog());
	}
	program.addShader(&shader);
	if (!program.link(messages)) {
		throw std::runtime_error(path.string() + ":\n" + program.getInfoLog());
	}
	std::vector<uint32_t> spirv;
	glslang::GlslangToSpv(*program.getIntermediate(stage.glslang), spirv);
	return spirv;
}

// The names are what src/gpu_webgl.cpp looks for. The two stages can't have blocks of the same name, and find
// each other's variables by their names.
static string to_essl(const std::vector<uint32_t>& spirv, const fs::path& path, const Stage& stage) {
	spirv_cross::CompilerGLSL glsl(spirv);
	spirv_cross::CompilerGLSL::Options options;
	options.es = true;
	options.version = 300;
	options.vertex.flip_vert_y = true; // the first row of a picture is the upper one, as everywhere else
	options.fragment.default_float_precision = options.fragment.default_int_precision = spirv_cross::CompilerGLSL::Options::Highp;
	glsl.set_common_options(options);

	const bool is_vertex = stage.glslang == EShLangVertex;
	const string prefix = is_vertex ? "vertex_" : "fragment_";
	const auto resources = glsl.get_shader_resources();
	const auto numbered = [&](const spirv_cross::Resource& r, spv::Decoration number) { return std::to_string(glsl.get_decoration(r.id, number)); };
	for (const auto& r : resources.uniform_buffers) {
		glsl.set_name(r.base_type_id, prefix + "uniforms_" + numbered(r, spv::DecorationBinding));
	}
	for (const auto& r : resources.sampled_images) {
		glsl.set_name(r.id, prefix + "texture_" + numbered(r, spv::DecorationBinding));
	}
	for (const auto& r : is_vertex ? resources.stage_outputs : resources.stage_inputs) {
		glsl.set_name(r.id, "between_" + numbered(r, spv::DecorationLocation));
	}
	const string source = glsl.compile();

	// a browser would only say so when the game runs
	if (source.find("#extension") != string::npos) {
		throw std::runtime_error(path.string() + ": needs what WebGL 2 doesn't have:\n" + source.substr(0, source.find("void main()")));
	}
	const char* text = source.c_str();
	glslang::TShader shader(stage.glslang);
	shader.setStrings(&text, 1);
	if (!shader.parse(GetDefaultResources(), 300, EEsProfile, false, false, EShMsgDefault)) {
		throw std::runtime_error(path.string() + ", for WebGL 2:\n" + shader.getInfoLog() + source);
	}
	return source;
}

static void write_bytes(std::ostream& out, const string& name, const void* data, size_t size) {
	out << "alignas(4) inline constexpr uint8_t " << name << "[] = {";
	for (size_t i = 0; i < size; i++) {
		out << (i % 64 == 0 ? "\n" : "") << int(((const uint8_t*) data)[i]) << ",";
	}
	out << "\n};\n";
}

static void write_shader(std::ostream& out, const fs::path& path, bool is_web) {
	const auto& stage = STAGES.at(path.extension().string());
	const auto spirv = compile(path, stage, is_web);

	spirv_cross::CompilerMSL msl(spirv);
	spirv_cross::CompilerMSL::Options options;
	options.platform = spirv_cross::CompilerMSL::Options::macOS;
	options.set_msl_version(2, 2);
	msl.set_msl_options(options);

	const auto resources = msl.get_shader_resources();
	const auto number = [&](const spirv_cross::Resource& r) { return msl.get_decoration(r.id, spv::DecorationBinding); };
	const auto set = [&](const spirv_cross::Resource& r) { return msl.get_decoration(r.id, spv::DecorationDescriptorSet); };
	const auto fail = [&](const string& name, const string& what) {
		throw std::runtime_error(path.string() + ": '" + name + "' " + what);
	};
	const auto of_set = [&](const auto& list, unsigned wanted) {
		std::vector<spirv_cross::Resource> found;
		for (const auto& r : list) {
			if (set(r) == wanted) {
				found.push_back(r);
			}
		}
		std::sort(found.begin(), found.end(), [&](const auto& a, const auto& b) { return number(a) < number(b); });
		return found;
	};

	// Metal: textures and buffers have numbers of their own
	const auto uniforms = of_set(resources.uniform_buffers, stage.uniforms);
	unsigned texture = 0;
	const auto bind = [&](const spirv_cross::Resource& r, unsigned expected, unsigned msl_buffer, unsigned msl_texture) {
		if (number(r) != expected) {
			fail(r.name, "has binding " + std::to_string(number(r)) + ", but it's number " + std::to_string(expected) + " of its set");
		}
		spirv_cross::MSLResourceBinding binding;
		binding.stage = stage.model;
		binding.desc_set = set(r);
		binding.binding = number(r);
		binding.msl_buffer = msl_buffer;
		binding.msl_texture = binding.msl_sampler = msl_texture;
		msl.add_msl_resource_binding(binding);
	};
	for (unsigned i = 0; i < uniforms.size(); i++) {
		bind(uniforms[i], i, i, 0);
	}
	const auto samplers = of_set(resources.sampled_images, stage.resources);
	for (const auto& r : samplers) {
		bind(r, texture, 0, texture);
		texture++;
	}
	const size_t bound = samplers.size() + uniforms.size();
	if (bound != resources.sampled_images.size() + resources.uniform_buffers.size() + resources.storage_images.size()
		+ resources.separate_images.size() + resources.storage_buffers.size()) {
		fail(resources.uniform_buffers.empty() ? "?" : resources.uniform_buffers[0].name, "or another one is in a set that SDL_GPU doesn't have");
	}

	string name = path.stem().string() + "_" + path.extension().string().substr(1);
	std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return toupper(c); });

	std::stringstream info;
	info << "inline constexpr GpuShader " << name << " {\n\t.name = \"" << path.filename().string() << "\", .stage = " << stage.sdl << ",\n";
	if (is_web) {
		info << "\t.essl = " << name << "_ESSL,\n";
	} else {
		info << "\t.spirv = " << name << "_SPIRV, .spirv_size = sizeof " << name << "_SPIRV, .msl = " << name << "_MSL, .msl_size = sizeof " << name << "_MSL,\n";
	}
	info << "\t.samplers = " << samplers.size() << ", .uniforms = " << uniforms.size() << ",\n"
		<< "\t.uniform_sizes = {";
	for (const auto& r : uniforms) {
		info << msl.get_declared_struct_size(msl.get_type(r.base_type_id)) << ", ";
	}
	info << "},\n\t.attributes = {";
	if (stage.glslang == EShLangVertex) {
		auto inputs = resources.stage_inputs;
		std::sort(inputs.begin(), inputs.end(), [&](const auto& a, const auto& b) {
			return msl.get_decoration(a.id, spv::DecorationLocation) < msl.get_decoration(b.id, spv::DecorationLocation);
		});
		for (size_t i = 0; i < inputs.size(); i++) {
			const auto& type = msl.get_type(inputs[i].type_id);
			if (type.basetype != spirv_cross::SPIRType::Float || type.columns != 1 || msl.get_decoration(inputs[i].id, spv::DecorationLocation) != i) {
				fail(inputs[i].name, "must be a float or a vector of floats, and locations go from 0 to the last one");
			}
			info << "{" << type.vecsize << ", " << (inputs[i].name.rfind("instance_", 0) == 0 ? "true" : "false") << "}, ";
		}
	}
	info << "},\n};\n\n";

	if (is_web) {
		out << "inline constexpr char " << name << "_ESSL[] = R\"essl(" << to_essl(spirv, path, stage) << ")essl\";\n";
	} else {
		const string source = msl.compile();
		write_bytes(out, name + "_SPIRV", spirv.data(), spirv.size() * sizeof(uint32_t));
		write_bytes(out, name + "_MSL", source.c_str(), source.size() + 1); // SDL wants its zero
	}
	out << info.str();
}

int main(int argc, char** argv) {
	const bool is_web = argc > 1 && string(argv[1]) == "--web";
	argc -= is_web;
	argv += is_web;
	if (argc < 3) {
		fprintf(stderr, "usage: open-ysf-shaders [--web] <out.h> <name.vert|name.frag>...\n");
		return 1;
	}
	glslang::InitializeProcess();
	try {
		std::stringstream out;
		out << "// made of src/shaders by tools/shaders, don't edit. Include gpu.h before\n#pragma once\n\nnamespace shaders {\n\n";
		for (int i = 2; i < argc; i++) {
			write_shader(out, argv[i], is_web);
		}
		out << "}\n";
		std::ofstream(argv[1], std::ios::binary) << out.str();
	} catch (const std::exception& err) {
		fprintf(stderr, "%s\n", err.what());
		return 1;
	}
	glslang::FinalizeProcess();
}
