#include "presenter.h"

#include <GLES3/gl3.h>
#include <emscripten/html5_webgl.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

namespace {

constexpr auto kVertex = R"(#version 300 es
out vec2 vUV;
void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Keep these in sync with the Vulkan shaders in assets/shaders. The CPU already
// applies the camera, so the web passes sample the scene at identity coordinates.
constexpr auto kBright = R"(#version 300 es
precision highp float;
in vec2 vUV;
out vec4 outColor;
uniform sampler2D uScene;
uniform vec2 uChrome;
void main() {
    outColor = vec4(0.0, 0.0, 0.0, 1.0);
    if (vUV.x < uChrome.x || vUV.y < uChrome.y) return;
    vec4 sampleColor = texture(uScene, vUV);
    vec3 c = sampleColor.rgb;
    float brightness = dot(c, vec3(0.2126, 0.7152, 0.0722));
    bool warm = c.b < 0.22 && brightness > 0.30;
    bool electric = sampleColor.a > 0.95 && c.b > 0.94 && c.g > 0.80 && c.b - c.r > 0.42;
    if (warm || electric) outColor = vec4(c, 1.0);
}
)";

constexpr auto kBlur = R"(#version 300 es
precision highp float;
in vec2 vUV;
out vec4 outColor;
uniform sampler2D uScene;
uniform vec2 uTexel;
const float kWeight[11] = float[11](
    0.0093, 0.028002, 0.065984, 0.121703, 0.175713, 0.198596,
    0.175713, 0.121703, 0.065984, 0.028002, 0.0093
);
void main() {
    vec3 color = vec3(0.0);
    for (int i = -5; i <= 5; ++i) {
        color += texture(uScene, vUV + uTexel * float(i)).rgb * kWeight[i + 5];
    }
    outColor = vec4(color, 1.0);
}
)";

constexpr auto kComposite = R"(#version 300 es
precision highp float;
in vec2 vUV;
out vec4 outColor;
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform sampler2D uLight;
uniform vec2 uChrome;
void main() {
    // The source is top-row first. Only the presentation pass reverses GL's Y.
    vec2 uv = vec2(vUV.x, 1.0 - vUV.y);
    vec4 scene = texture(uScene, uv);
    vec3 albedo = mix(vec3(0.1), scene.rgb, scene.a);
    if (uv.x >= uChrome.x && uv.y >= uChrome.y) {
        vec3 light = texture(uLight, uv).rgb;
        float warm = clamp((light.r * 0.62 + light.g * 0.28 - light.b * 0.65) * 4.0, 0.0, 1.6);
        float arc = clamp((light.b - light.r) * 4.2, 0.0, 1.6);
        albedo *= vec3(1.0) + warm * vec3(1.2, 0.38, 0.05) + arc * vec3(0.20, 0.78, 1.35);
        albedo += texture(uBloom, uv).rgb * 0.40;
    }
    outColor = vec4(albedo, 1.0);
}
)";

GLuint compile(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (success) return shader;

    GLint length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    std::string log(std::max(length, 1), '\0');
    glGetShaderInfoLog(shader, length, nullptr, log.data());
    glDeleteShader(shader);
    throw std::runtime_error("WebGL2 着色器编译失败：" + log);
}

GLuint makeProgram(const char* fragment) {
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
    GLuint vs;
    try {
        vs = compile(GL_VERTEX_SHADER, kVertex);
    } catch (...) {
        glDeleteShader(fs);
        throw;
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint success = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (success) return program;

    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    std::string log(std::max(length, 1), '\0');
    glGetProgramInfoLog(program, length, nullptr, log.data());
    glDeleteProgram(program);
    throw std::runtime_error("WebGL2 着色器链接失败：" + log);
}

GLuint createTexture(GLenum format, GLint filter, int width, int height) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexStorage2D(GL_TEXTURE_2D, 1, format, width, height);
    return texture;
}

void bindTexture(GLenum unit, GLuint texture) {
    glActiveTexture(unit);
    glBindTexture(GL_TEXTURE_2D, texture);
}

struct Target {
    GLuint texture = 0;
    GLuint framebuffer = 0;
    int width = 0;
    int height = 0;

    void reset() {
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &texture);
        *this = {};
    }

    bool create(GLenum format, int w, int h) {
        width = w;
        height = h;
        texture = createTexture(format, GL_LINEAR, w, h);
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    void bind() const {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, width, height);
    }
};

class WebPresenter final : public Presenter {
public:
    WebPresenter(SDL_Window* window, int texWidth, int texHeight)
        : m_texWidth(texWidth), m_texHeight(texHeight) {
        m_context = SDL_GL_CreateContext(window);
        if (!m_context) {
            throw std::runtime_error(std::string("无法创建 WebGL2 上下文，请检查浏览器是否启用 WebGL2。") +
                                     SDL_GetError());
        }
    }

    ~WebPresenter() override {
        resetTargets();
        glDeleteProgram(m_brightProgram);
        glDeleteProgram(m_blurProgram);
        glDeleteProgram(m_compositeProgram);
        glDeleteVertexArrays(1, &m_vao);
        glDeleteTextures(1, &m_scene);
        SDL_GL_DestroyContext(m_context);
    }

    void init(int width, int height) {
        m_floatTargets = emscripten_webgl_enable_extension(
            emscripten_webgl_get_current_context(), "EXT_color_buffer_float");
        m_scene = createTexture(GL_RGBA8, GL_NEAREST, m_texWidth, m_texHeight);
        glGenVertexArrays(1, &m_vao);
        glBindVertexArray(m_vao);
        glDisable(GL_DITHER);

        m_brightProgram = makeProgram(kBright);
        m_blurProgram = makeProgram(kBlur);
        m_compositeProgram = makeProgram(kComposite);
        m_brightChrome = glGetUniformLocation(m_brightProgram, "uChrome");
        m_blurTexel = glGetUniformLocation(m_blurProgram, "uTexel");
        m_compositeChrome = glGetUniformLocation(m_compositeProgram, "uChrome");
        glUseProgram(m_compositeProgram);
        glUniform1i(glGetUniformLocation(m_compositeProgram, "uBloom"), 1);
        glUniform1i(glGetUniformLocation(m_compositeProgram, "uLight"), 2);
        resize(width, height);
        SPDLOG_INFO("WebGL2 ready ({} post targets)", m_floatTargets ? "RGBA16F" : "RGBA8");
    }

    void resize(int width, int height) override {
        m_width = width;
        m_height = height;
        if (width <= 0 || height <= 0) return;
        glActiveTexture(GL_TEXTURE0);
        resetTargets();
        if (m_floatTargets && !createTargets(GL_RGBA16F)) {
            m_floatTargets = false;
            resetTargets();
        }
        if (!m_floatTargets && !createTargets(GL_RGBA8)) {
            throw std::runtime_error("无法创建 WebGL2 后期处理缓冲区。");
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void draw(std::span<const uint8_t> rgba, int hudPixels, int toolbarPixels) override {
        if (emscripten_is_webgl_context_lost(emscripten_webgl_get_current_context())) {
            throw std::runtime_error("WebGL2 上下文已丢失，请刷新页面。");
        }
        if (m_width <= 0 || m_height <= 0) return;
        const float panel = float(hudPixels) / float(m_texWidth);
        const float toolbar = float(toolbarPixels) / float(m_texHeight);

        bindTexture(GL_TEXTURE0, m_scene);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m_texWidth, m_texHeight, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

        m_bright.bind();
        glUseProgram(m_brightProgram);
        glUniform2f(m_brightChrome, panel, toolbar);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glUseProgram(m_blurProgram);
        blur(m_bright.texture, m_light[0], true);
        blur(m_light[0].texture, m_light[1], false);
        blur(m_bright.texture, m_bloom[0], true);
        blur(m_bloom[0].texture, m_bloom[1], false);

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, m_width, m_height);
        glUseProgram(m_compositeProgram);
        glUniform2f(m_compositeChrome, panel, toolbar);
        bindTexture(GL_TEXTURE0, m_scene);
        bindTexture(GL_TEXTURE1, m_bloom[1].texture);
        bindTexture(GL_TEXTURE2, m_light[1].texture);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

private:
    bool createTargets(GLenum format) {
        const int lightW = std::max(m_width / 8, 1);
        const int lightH = std::max(m_height / 8, 1);
        const int bloomW = std::max(m_width / 16, 1);
        const int bloomH = std::max(m_height / 16, 1);
        return m_bright.create(format, lightW, lightH) &&
            m_light[0].create(format, lightW, lightH) && m_light[1].create(format, lightW, lightH) &&
            m_bloom[0].create(format, bloomW, bloomH) && m_bloom[1].create(format, bloomW, bloomH);
    }

    void resetTargets() {
        m_bright.reset();
        for (auto& target : m_light) target.reset();
        for (auto& target : m_bloom) target.reset();
    }

    void blur(GLuint source, const Target& dest, bool vertical) const {
        dest.bind();
        bindTexture(GL_TEXTURE0, source);
        glUniform2f(m_blurTexel, vertical ? 0.f : 1.f / dest.width, vertical ? 1.f / dest.height : 0.f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    SDL_GLContext m_context = nullptr;
    int m_texWidth;
    int m_texHeight;
    int m_width = 0;
    int m_height = 0;
    bool m_floatTargets = false;
    GLuint m_scene = 0;
    GLuint m_vao = 0;
    GLuint m_brightProgram = 0;
    GLuint m_blurProgram = 0;
    GLuint m_compositeProgram = 0;
    GLint m_brightChrome = -1;
    GLint m_blurTexel = -1;
    GLint m_compositeChrome = -1;
    Target m_bright;
    std::array<Target, 2> m_light;
    std::array<Target, 2> m_bloom;
};

} // namespace

std::unique_ptr<Presenter> makePresenter(SDL_Window* window, int width, int height, int texWidth, int texHeight) {
    auto presenter = std::make_unique<WebPresenter>(window, texWidth, texHeight);
    presenter->init(width, height);
    return presenter;
}
