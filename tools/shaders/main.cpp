// Compiles src/shaders when the game is built, so that it neither needs a compiler nor files when it runs.
//
//   open-ysf-shaders <out.h> <name.vert|name.frag|name.comp>...
//
// For each file the header gets a GpuShader (src/gpu.h): SPIR-V for Vulkan, the source for Metal, and what SDL_GPU wants to know.
//
// Bindings are those that SDL_CreateGPUShader() and SDL_CreateGPUComputePipeline() ask for. What a shader reads and writes has the
// number that Vulkan needs, this tool finds the ones of Metal. The attributes of vertices are packed in the order of their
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
	unsigned resources, writable, uniforms; // descriptor sets
};

static const std::map<string, Stage> STAGES {
	{".vert", {EShLangVertex, spv::ExecutionModelVertex, "GpuStage::VERTEX", "VERTEX", 0, ~0u, 1}},
	{".frag", {EShLangFragment, spv::ExecutionModelFragment, "GpuStage::FRAGMENT", "FRAGMENT", 2, ~0u, 3}},
	{".comp", {EShLangCompute, spv::ExecutionModelGLCompute, "GpuStage::COMPUTE", "COMPUTE", 0, 1, 2}},
};

static std::vector<uint32_t> compile(const fs::path& path, const Stage& stage) {
	std::vector<fs::path> seen;
	const string source = "#version 450\n#extension GL_GOOGLE_cpp_style_line_directive : require\n"
		"#define " + string(stage.macro) + "\n#line 1 \"" + path.filename().string() + "\"\n" + with_includes(path, seen);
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

static void write_bytes(std::ostream& out, const string& name, const void* data, size_t size) {
	out << "alignas(4) inline constexpr uint8_t " << name << "[] = {";
	for (size_t i = 0; i < size; i++) {
		out << (i % 64 == 0 ? "\n" : "") << int(((const uint8_t*) data)[i]) << ",";
	}
	out << "\n};\n";
}

static void write_shader(std::ostream& out, const fs::path& path) {
	const auto& stage = STAGES.at(path.extension().string());
	const auto spirv = compile(path, stage);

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

	// Metal: textures and buffers have numbers of their own, uniforms are the first buffers
	const auto uniforms = of_set(resources.uniform_buffers, stage.uniforms);
	unsigned texture = 0, buffer = uniforms.size();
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
	// SDL_GPU reads storage textures as texture2D, and writes them as image2D
	const auto bind_set = [&](const auto& all_images, unsigned wanted, size_t& textures, size_t& buffers) {
		const auto images = of_set(all_images, wanted), storage = of_set(resources.storage_buffers, wanted);
		unsigned expected = of_set(resources.sampled_images, wanted).size();
		for (const auto& r : images) {
			bind(r, expected++, 0, texture++);
		}
		for (const auto& r : storage) {
			bind(r, expected++, buffer++, 0);
		}
		textures = images.size();
		buffers = storage.size();
	};
	const auto samplers = of_set(resources.sampled_images, stage.resources);
	for (const auto& r : samplers) {
		bind(r, texture, 0, texture);
		texture++;
	}
	size_t textures = 0, buffers = 0, textures_written = 0, buffers_written = 0;
	bind_set(resources.separate_images, stage.resources, textures, buffers);
	bind_set(resources.storage_images, stage.writable, textures_written, buffers_written);
	const size_t bound = samplers.size() + uniforms.size() + textures + buffers + textures_written + buffers_written;
	if (bound != resources.sampled_images.size() + resources.uniform_buffers.size() + resources.storage_images.size()
		+ resources.separate_images.size() + resources.storage_buffers.size()) {
		fail(resources.uniform_buffers.empty() ? "?" : resources.uniform_buffers[0].name, "or another one is in a set that SDL_GPU doesn't have");
	}

	string name = path.stem().string() + "_" + path.extension().string().substr(1);
	std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return toupper(c); });

	std::stringstream info;
	info << "inline constexpr GpuShader " << name << " {\n\t.name = \"" << path.filename().string() << "\", .stage = " << stage.sdl << ",\n"
		<< "\t.spirv = " << name << "_SPIRV, .spirv_size = sizeof " << name << "_SPIRV, .msl = " << name << "_MSL, .msl_size = sizeof " << name << "_MSL,\n"
		<< "\t.samplers = " << samplers.size() << ", .textures = " << textures << ", .buffers = " << buffers
		<< ", .textures_written = " << textures_written << ", .buffers_written = " << buffers_written << ", .uniforms = " << uniforms.size() << ",\n"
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
	info << "},\n";
	if (stage.glslang == EShLangCompute) {
		info << "\t.group = {";
		for (unsigned axis = 0; axis < 3; axis++) {
			info << msl.get_execution_mode_argument(spv::ExecutionModeLocalSize, axis) << ", ";
		}
		info << "},\n";
	}
	info << "};\n\n";

	const string source = msl.compile();
	write_bytes(out, name + "_SPIRV", spirv.data(), spirv.size() * sizeof(uint32_t));
	write_bytes(out, name + "_MSL", source.c_str(), source.size() + 1); // SDL wants its zero
	out << info.str();
}

int main(int argc, char** argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: open-ysf-shaders <out.h> <name.vert|name.frag|name.comp>...\n");
		return 1;
	}
	glslang::InitializeProcess();
	try {
		std::stringstream out;
		out << "// made of src/shaders by tools/shaders, don't edit. Include gpu.h before\n#pragma once\n\nnamespace shaders {\n\n";
		for (int i = 2; i < argc; i++) {
			write_shader(out, argv[i]);
		}
		out << "}\n";
		std::ofstream(argv[1], std::ios::binary) << out.str();
	} catch (const std::exception& err) {
		fprintf(stderr, "%s\n", err.what());
		return 1;
	}
	glslang::FinalizeProcess();
}
