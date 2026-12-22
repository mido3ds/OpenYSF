#include "graphics.h"

void gl_process_errors() {
	#ifndef NDEBUG
		GLenum err_code;
		int errors = 0;
		while ((err_code = glGetError()) != GL_NO_ERROR) {
			switch (err_code) {
			case GL_INVALID_ENUM:                  mu::log_error("GL::INVALID_ENUM"); break;
			case GL_INVALID_VALUE:                 mu::log_error("GL::INVALID_VALUE"); break;
			case GL_INVALID_OPERATION:             mu::log_error("GL::INVALID_OPERATION"); break;
			case GL_STACK_OVERFLOW:                mu::log_error("GL::STACK_OVERFLOW"); break;
			case GL_STACK_UNDERFLOW:               mu::log_error("GL::STACK_UNDERFLOW"); break;
			case GL_OUT_OF_MEMORY:                 mu::log_error("GL::OUT_OF_MEMORY"); break;
			case GL_INVALID_FRAMEBUFFER_OPERATION: mu::log_error("GL::INVALID_FRAMEBUFFER_OPERATION"); break;
			}
			errors++;
		}
		if (errors > 0) {
			mu::panic("found {} opengl error(s)", errors);
		}
	#endif
}

GLfloat gl_get_float(GLenum e) {
	GLfloat out;
	glGetFloatv(e, &out);
	return out;
}

GLProgram gl_program_new(const char* vertex_shader_src, const char* fragment_shader_src) {
	// vertex shader
    const GLuint vertex_shader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertex_shader, 1, &vertex_shader_src, NULL);
    glCompileShader(vertex_shader);

    GLint vertex_shader_success;
    glGetShaderiv(vertex_shader, GL_COMPILE_STATUS, &vertex_shader_success);
    if (!vertex_shader_success) {
    	char info_log[512];
        glGetShaderInfoLog(vertex_shader, 512, NULL, info_log);
        mu::panic("failed to compile vertex shader, err: {}", info_log);
    }

    // fragment shader
    const GLuint fragment_shader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragment_shader, 1, &fragment_shader_src, NULL);
    glCompileShader(fragment_shader);

	GLint fragment_shader_success;
    glGetShaderiv(fragment_shader, GL_COMPILE_STATUS, &fragment_shader_success);
    if (!fragment_shader_success) {
    	char info_log[512];
        glGetShaderInfoLog(fragment_shader, 512, NULL, info_log);
        mu::panic("failed to compile fragment shader, err: {}", info_log);
    }

    // link shaders
    const GLuint gpu_program = glCreateProgram();
    glAttachShader(gpu_program, vertex_shader);
    glAttachShader(gpu_program, fragment_shader);
    glLinkProgram(gpu_program);

	GLint shader_program_success;
    glGetProgramiv(gpu_program, GL_LINK_STATUS, &shader_program_success);
    if (!shader_program_success) {
    	char info_log[512];
        glGetProgramInfoLog(gpu_program, 512, NULL, info_log);
        mu::panic("failed to link vertex and fragment shaders, err: {}", info_log);
    }
    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);

	return GLProgram { .id = gpu_program };
}

void gl_program_free(GLProgram& self) {
	glDeleteProgram(self.id);
	self.id = 0;
}

void gl_buf_free(GLBuf& self) {
	if (self.vao == 0) {
		return;
	}
	glDeleteBuffers(1, &self.vbo);
	glBindVertexArray(0);
	glDeleteVertexArrays(1, &self.vao);
	self = {};
}
