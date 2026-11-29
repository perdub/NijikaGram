#include "IntroRenderer.h"
#include <math.h>
#include <stdlib.h>
#include <jni.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BUFFER_OFFSET(i) ((void*)(i))
#define NUM_INTRO_PAGES 6

float scale_factor;
int width, height;
int y_offset_absolute;

static TextureProgram texture_program_one;
static float y_offset = 0.0f;
static int surfaceCreated = 0;

static TexturedShape telegram_plane;
static TexturedShape private_door;

static GLuint telegram_plane_texture = 0;
static GLuint private_door_texture = 0;

static mat4x4 main_matrix;

static int32_t current_page = 0;
static int32_t prev_page = 0;
static float scroll_offset = 0.0f;
static float date = 0.0f;
static float time_local = 0.0f;

vec4 background_color = {1.0f, 1.0f, 1.0f, 1.0f};

typedef struct {
    float x, y, scale, rot, alpha;
    float vx, vy, vscale, vrot, valpha;
} SpringPose;

static SpringPose tri_state;
static SpringPose bow_state;
static int tri_initialized = 0;

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float lerpf(float a, float b, float f) {
    return a + (b - a) * f;
}

static inline float MAXf(float a, float b) {
    return a > b ? a : b;
}

static inline float MINf(float a, float b) {
    return a < b ? a : b;
}

static inline float deg_to_radf(float deg) {
    return deg * (float) M_PI / 180.0f;
}

static inline void mat4x4_identity(mat4x4 M) {
    int32_t i, j;
    for (i = 0; i < 4; ++i) {
        for (j = 0; j < 4; ++j) {
            M[i][j] = i == j ? 1.0f : 0.0f;
        }
    }
}

static inline void mat4x4_dup(mat4x4 M, mat4x4 N) {
    int32_t i, j;
    for (i = 0; i < 4; ++i) {
        for (j = 0; j < 4; ++j) {
            M[i][j] = N[i][j];
        }
    }
}

static inline void vec4_scale(vec4 r, vec4 v, float s) {
    int32_t i;
    for (i = 0; i < 4; ++i) {
        r[i] = v[i] * s;
    }
}

static inline void mat4x4_scale_aniso(mat4x4 M, mat4x4 a, float x, float y, float z) {
    vec4_scale(M[0], a[0], x);
    vec4_scale(M[1], a[1], y);
    vec4_scale(M[2], a[2], z);
}

static inline void mat4x4_mul(mat4x4 M, mat4x4 a, mat4x4 b) {
    int32_t k, r, c;
    for (c = 0; c < 4; ++c) {
        for (r = 0; r < 4; ++r) {
            M[c][r] = 0.0f;
            for (k = 0; k < 4; ++k) {
                M[c][r] += a[k][r] * b[c][k];
            }
        }
    }
}

static inline void mat4x4_translate(mat4x4 T, float x, float y, float z) {
    mat4x4_identity(T);
    T[3][0] = x;
    T[3][1] = y;
    T[3][2] = z;
}

static inline void mat4x4_rotate_Z2(mat4x4 Q, mat4x4 M, float angle) {
    float s = sinf(angle);
    float c = cosf(angle);
    mat4x4 R = {
            {c,   s,   0.0f, 0.0f},
            {-s,  c,   0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}
    };
    mat4x4_mul(Q, M, R);
}

static inline void mat4x4_translate_in_place(mat4x4 m, float x, float y, float z) {
    int32_t i;
    for (i = 0; i < 4; ++i) {
        m[3][i] += m[0][i] * x + m[1][i] * y + m[2][i] * z;
    }
}

static void mat4x4_translate_independed(mat4x4 m, float x, float y, float z) {
    mat4x4 tr;
    mat4x4_identity(tr);
    mat4x4_translate_in_place(tr, x, y, z);
    mat4x4 m_dup;
    mat4x4_dup(m_dup, m);
    mat4x4_mul(m, tr, m_dup);
}

static inline void mat4x4_plain(mat4x4 M, float w, float h) {
    int32_t i, j;
    for (i = 0; i < 4; ++i) {
        for (j = 0; j < 4; ++j) {
            M[i][j] = 0.0f;
        }
    }
    M[0][0] = 1.0f;
    M[1][1] = (h > 0.0f) ? (w / h) : 1.0f;
    M[2][2] = 1.0f;
    M[3][3] = (w > 0.0f) ? (w / 2.0f) : 1.0f;
}

static GLuint compile_shader(const GLenum type, const GLchar *source, const GLint length) {
    GLuint shader_object_id = glCreateShader(type);
    GLint compile_status;
    glShaderSource(shader_object_id, 1, &source, &length);
    glCompileShader(shader_object_id);
    glGetShaderiv(shader_object_id, GL_COMPILE_STATUS, &compile_status);
    return shader_object_id;
}

static GLuint link_program(const GLuint vertex_shader, const GLuint fragment_shader) {
    GLuint program_object_id = glCreateProgram();
    GLint link_status;
    glAttachShader(program_object_id, vertex_shader);
    glAttachShader(program_object_id, fragment_shader);
    glLinkProgram(program_object_id);
    glGetProgramiv(program_object_id, GL_LINK_STATUS, &link_status);
    return program_object_id;
}

static GLuint build_program(const GLchar *vsrc, const GLint vlen, const GLchar *fsrc, const GLint flen) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vsrc, vlen);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fsrc, flen);
    return link_program(vs, fs);
}

static GLuint create_vbo(const GLsizeiptr size, const GLvoid *data, const GLenum usage) {
    GLuint vbo_object;
    glGenBuffers(1, &vbo_object);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_object);
    glBufferData(GL_ARRAY_BUFFER, size, data, usage);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vbo_object;
}

static TextureProgram get_texture_program(GLuint program) {
    return (TextureProgram) {
            program,
            (GLuint) glGetAttribLocation(program, "a_Position"),
            (GLuint) glGetAttribLocation(program, "a_TextureCoordinates"),
            glGetUniformLocation(program, "u_MvpMatrix"),
            glGetUniformLocation(program, "u_TextureUnit"),
            glGetUniformLocation(program, "u_Alpha")};
}

static void setup_shaders() {
    const char *vshader =
            "uniform mat4 u_MvpMatrix;"
            "attribute vec4 a_Position;"
            "attribute vec2 a_TextureCoordinates;"
            "varying vec2 v_TextureCoordinates;"
            "void main(){"
            "    v_TextureCoordinates = a_TextureCoordinates;"
            "    gl_Position = u_MvpMatrix * a_Position;"
            "}";

    const char *fshader =
            "precision lowp float;"
            "uniform sampler2D u_TextureUnit;"
            "varying vec2 v_TextureCoordinates;"
            "uniform float u_Alpha;"
            "void main(){"
            "    gl_FragColor = texture2D(u_TextureUnit, v_TextureCoordinates);"
            "    gl_FragColor *= u_Alpha;"
            "}";

    texture_program_one = get_texture_program(
            build_program(vshader, (GLint) strlen(vshader), fshader, (GLint) strlen(fshader)));
}

static CPoint CPointMake(float x, float y) {
    CPoint p = {x, y};
    return p;
}

static CSize CSizeMake(float w, float h) {
    CSize s = {w, h};
    return s;
}

static xyz xyzMake(float x, float y, float z) {
    xyz result;
    result.x = x;
    result.y = y;
    result.z = z;
    return result;
}

static LayerParams default_layer_params() {
    LayerParams params;
    params.anchor.x = params.anchor.y = params.anchor.z = 0.0f;
    params.position.x = params.position.y = params.position.z = 0.0f;
    params.rotation = 0.0f;
    params.scale.x = params.scale.y = params.scale.z = 1.0f;
    return params;
}

static Params default_params() {
    Params params;
    params.anchor.x = params.anchor.y = params.anchor.z = 0.0f;
    params.position.x = params.position.y = params.position.z = 0.0f;
    params.rotation = 0.0f;
    params.scale.x = params.scale.y = params.scale.z = 1.0f;
    params.alpha = 1.0f;
    params.var_params.side_length = 0.0f;
    params.var_params.start_angle = 0.0f;
    params.var_params.end_angle = 0.0f;
    params.var_params.angle = 0.0f;
    params.var_params.size = CSizeMake(0.0f, 0.0f);
    params.var_params.radius = 0.0f;
    params.var_params.width = 0.0f;
    params.const_params.is_star = 0;
    params.layer_params = default_layer_params();
    return params;
}

static inline CPoint rectangle_texture_point(CPoint p, CSize size) {
    return CPointMake(1.0f - (-p.x / size.width + 0.5f), p.y / size.height + 0.5f);
}

static inline void gen_textured_rectangle(CPoint *out, CSize size) {
    out[0] = CPointMake(-size.width / 2.0f, -size.height / 2.0f);
    out[1] = rectangle_texture_point(out[0], size);
    out[2] = CPointMake(size.width / 2.0f, -size.height / 2.0f);
    out[3] = rectangle_texture_point(out[2], size);
    out[4] = CPointMake(-size.width / 2.0f, size.height / 2.0f);
    out[5] = rectangle_texture_point(out[4], size);
    out[6] = CPointMake(size.width / 2.0f, size.height / 2.0f);
    out[7] = rectangle_texture_point(out[6], size);
}

static TexturedShape create_textured_rectangle(CSize size, GLuint texture) {
    int32_t real_vertex_count = 4;
    Params params = default_params();
    params.const_params.datasize = sizeof(CPoint) * real_vertex_count * 2;
    params.const_params.triangle_mode = GL_TRIANGLE_STRIP;
    CPoint *data = (CPoint *) malloc((size_t) params.const_params.datasize);
    gen_textured_rectangle(data, size);
    return (TexturedShape) {texture, data, create_vbo(params.const_params.datasize, data, GL_STATIC_DRAW), real_vertex_count, params};
}

static inline void mvp_matrix(mat4x4 model_view_projection_matrix, Params params, mat4x4 view_projection_matrix) {
    mat4x4 model_matrix;
    mat4x4_identity(model_matrix);
    mat4x4 id;
    mat4x4_identity(id);
    mat4x4_translate(model_matrix, -params.anchor.x, -params.anchor.y, params.anchor.z);
    mat4x4 scaled;
    mat4x4_identity(scaled);
    mat4x4_scale_aniso(scaled, scaled, params.scale.x, -params.scale.y, params.scale.z);
    mat4x4 tmp;
    mat4x4_dup(tmp, model_matrix);
    mat4x4_mul(model_matrix, scaled, tmp);
    mat4x4 rotate;
    mat4x4_dup(rotate, id);
    mat4x4_rotate_Z2(rotate, id, deg_to_radf(-params.rotation));
    mat4x4_dup(tmp, model_matrix);
    mat4x4_mul(model_matrix, rotate, tmp);
    mat4x4_translate_independed(model_matrix, params.position.x, -params.position.y, params.position.z);
    mat4x4_mul(model_view_projection_matrix, view_projection_matrix, model_matrix);
    mat4x4_translate_independed(model_view_projection_matrix, 0.0f, -y_offset / view_projection_matrix[3][3], 0.0f);
}

static void draw_textured_shape_one(const TexturedShape *shape, mat4x4 view_projection_matrix) {
    if (shape->texture == 0 || shape->params.alpha <= 0.005f) {
        return;
    }
    if (fabsf(shape->params.scale.x) <= 0.001f || fabsf(shape->params.scale.y) <= 0.001f) {
        return;
    }
    mat4x4 model_view_projection_matrix;
    mvp_matrix(model_view_projection_matrix, shape->params, view_projection_matrix);

    glUseProgram(texture_program_one.program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, shape->texture);
    glUniformMatrix4fv(texture_program_one.u_mvp_matrix_location, 1, GL_FALSE, (GLfloat *) model_view_projection_matrix);
    glUniform1i(texture_program_one.u_texture_unit_location, 0);
    glUniform1f(texture_program_one.u_alpha_loaction, clampf(shape->params.alpha, 0.0f, 1.0f));

    glBindBuffer(GL_ARRAY_BUFFER, shape->buffer);
    glVertexAttribPointer(texture_program_one.a_position_location, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GL_FLOAT), BUFFER_OFFSET(0));
    glVertexAttribPointer(texture_program_one.a_texture_coordinates_location, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GL_FLOAT), BUFFER_OFFSET(2 * sizeof(GL_FLOAT)));
    glEnableVertexAttribArray(texture_program_one.a_position_location);
    glEnableVertexAttribArray(texture_program_one.a_texture_coordinates_location);
    glDrawArrays(shape->params.const_params.triangle_mode, 0, shape->num_points);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void step_spring(float *val, float *vel, float target, float omega, float zeta, float dt) {
    float accel = omega * omega * (target - *val) - 2.0f * zeta * omega * (*vel);
    *vel += accel * dt;
    *val += (*vel) * dt;
}

static void compute_slide_sway(int page, float t_anim, float *sx, float *sy, float *srot, float *sscale) {
    switch (page) {
        case 0:
            *sx = sinf(t_anim * 1.1f) * 2.5f;
            *sy = sinf(t_anim * 2.1f) * 6.0f;
            *srot = sinf(t_anim * 1.5f) * 4.5f;
            *sscale = 1.0f + 0.025f * sinf(t_anim * 2.4f);
            break;
        case 1:
            *sx = cosf(t_anim * 1.3f) * 4.5f;
            *sy = sinf(t_anim * 2.2f) * 9.0f;
            *srot = sinf(t_anim * 1.9f) * 7.5f;
            *sscale = 1.0f + 0.035f * sinf(t_anim * 2.6f);
            break;
        case 2:
            // Playful figure-8 / pendulum sway on the left middle
            *sx = sinf(t_anim * 1.7f) * 7.0f;
            *sy = sinf(t_anim * 3.4f) * 7.0f;
            *srot = sinf(t_anim * 1.7f + 0.6f) * 11.5f;
            *sscale = 1.0f + 0.030f * cosf(t_anim * 2.8f);
            break;
        case 3:
            *sx = sinf(t_anim * 0.9f) * 4.0f;
            *sy = cosf(t_anim * 1.6f) * 7.0f;
            *srot = sinf(t_anim * 1.2f) * 6.0f;
            *sscale = 1.0f + 0.020f * sinf(t_anim * 1.8f);
            break;
        case 4:
            *sx = cosf(t_anim * 1.1f) * 6.0f;
            *sy = sinf(t_anim * 1.8f) * 8.5f;
            *srot = cosf(t_anim * 1.4f) * 9.0f;
            *sscale = 1.0f + 0.040f * sinf(t_anim * 2.2f);
            break;
        default:
            *sx = sinf(t_anim * 1.4f) * 5.0f;
            *sy = sinf(t_anim * 2.3f) * 7.5f;
            *srot = sinf(t_anim * 2.0f) * 8.5f;
            *sscale = 1.0f + 0.030f * sinf(t_anim * 2.9f);
            break;
    }
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setBackgroundColor(JNIEnv *env, jclass class, jfloat r, jfloat g, jfloat b, jfloat a) {
    background_color[0] = r;
    background_color[1] = g;
    background_color[2] = b;
    background_color[3] = a;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_onDrawFrame(JNIEnv *env, jclass class, jint deltaMs) {
    glClearColor(background_color[0], background_color[1], background_color[2], background_color[3]);
    glClear(GL_COLOR_BUFFER_BIT);

    if (surfaceCreated == 0) {
        return;
    }

    float dt_total = clampf((float) deltaMs / 1000.0f, 0.0f, 0.05f);
    time_local += dt_total;

    float w = MAXf(1.0f, (float) width);
    float h = MAXf(1.0f, (float) height);
    float span_x = MINf(w, h * 0.65f);
    float resp_scale = clampf(MINf(w, h) / 360.0f, 0.85f, 1.35f);

    // Keyframe poses across the 6 intro slides (kept in the upper area above the title & text)
    const float kx[NUM_INTRO_PAGES]     = {  0.00f,  0.24f, -0.24f,  0.20f, -0.20f,  0.00f };
    const float ky[NUM_INTRO_PAGES]     = { -0.24f, -0.23f, -0.25f, -0.24f, -0.22f, -0.24f };
    const float kscale[NUM_INTRO_PAGES] = {  1.55f,  2.15f,  1.95f,  1.65f,  1.85f,  1.75f };
    const float krot[NUM_INTRO_PAGES]   = {  0.00f, -16.0f,  32.0f, -38.0f,  14.0f,  -8.0f };
    const float kalpha[NUM_INTRO_PAGES] = {  1.00f,  1.00f,  1.00f,  1.00f,  1.00f,  1.00f };

    float page_pos = clampf((float) current_page + scroll_offset, 0.0f, (float) (NUM_INTRO_PAGES - 1));
    int idx = (int) floorf(page_pos);
    if (idx >= NUM_INTRO_PAGES - 1) {
        idx = NUM_INTRO_PAGES - 2;
    }
    if (idx < 0) {
        idx = 0;
    }
    float frac = page_pos - (float) idx;

    float target_x = lerpf(kx[idx], kx[idx + 1], frac) * span_x;
    float target_y = lerpf(ky[idx], ky[idx + 1], frac) * h;
    float target_scale = lerpf(kscale[idx], kscale[idx + 1], frac) * resp_scale;
    float target_rot = lerpf(krot[idx], krot[idx + 1], frac);
    float target_alpha = lerpf(kalpha[idx], kalpha[idx + 1], frac);

    // Nijika's bow is active on the 4th (index 3) and 5th (index 4) slides,
    // blooming up from a point on entry and shrinking down to a point on exit.
    float bow_presence = 0.0f;
    if (page_pos >= 3.0f && page_pos <= 4.0f) {
        bow_presence = 1.0f;
    } else if (page_pos > 2.45f && page_pos < 3.0f) {
        bow_presence = (page_pos - 2.45f) / 0.55f;
    } else if (page_pos > 4.0f && page_pos < 4.55f) {
        bow_presence = (4.55f - page_pos) / 0.55f;
    }
    bow_presence = clampf(bow_presence, 0.0f, 1.0f);
    float bow_ease = bow_presence * bow_presence * (3.0f - 2.0f * bow_presence);
    float bow_slide_t = clampf(page_pos - 3.0f, 0.0f, 1.0f);
    float bow_target_x = lerpf(-0.20f, 0.20f, bow_slide_t) * span_x;
    float bow_target_y = lerpf(-0.25f, -0.25f, bow_slide_t) * h;
    float bow_target_scale = 1.20f * bow_ease * resp_scale;
    float bow_target_rot = lerpf(-10.0f, 6.0f, bow_slide_t);

    if (!tri_initialized) {
        tri_state.x = target_x;
        tri_state.y = target_y + 20.0f * resp_scale;
        tri_state.scale = target_scale * 0.25f;
        tri_state.rot = target_rot - 18.0f;
        tri_state.alpha = 0.0f;
        tri_state.vx = tri_state.vy = tri_state.vscale = tri_state.vrot = tri_state.valpha = 0.0f;

        bow_state.x = bow_target_x;
        bow_state.y = bow_target_y;
        bow_state.scale = bow_target_scale;
        bow_state.rot = bow_target_rot;
        bow_state.alpha = bow_target_scale > 0.01f ? 1.0f : 0.0f;
        bow_state.vx = bow_state.vy = bow_state.vscale = bow_state.vrot = bow_state.valpha = 0.0f;

        tri_initialized = 1;
    }

    if (dt_total > 0.0f) {
        int steps = (int) ceilf(dt_total / 0.004f);
        if (steps < 1) {
            steps = 1;
        }
        float dt = dt_total / (float) steps;
        int s;
        for (s = 0; s < steps; ++s) {
            step_spring(&tri_state.x, &tri_state.vx, target_x, 6.0f, 0.86f, dt);
            step_spring(&tri_state.y, &tri_state.vy, target_y, 6.0f, 0.86f, dt);
            step_spring(&tri_state.scale, &tri_state.vscale, target_scale, 6.0f, 0.86f, dt);
            step_spring(&tri_state.rot, &tri_state.vrot, target_rot, 5.8f, 0.86f, dt);
            step_spring(&tri_state.alpha, &tri_state.valpha, target_alpha, 10.0f, 1.0f, dt);

            float bow_scale_zeta = (bow_target_scale > 0.01f) ? 0.78f : 0.96f;
            step_spring(&bow_state.x, &bow_state.vx, bow_target_x, 6.4f, 0.85f, dt);
            step_spring(&bow_state.y, &bow_state.vy, bow_target_y, 6.4f, 0.85f, dt);
            step_spring(&bow_state.scale, &bow_state.vscale, bow_target_scale, 7.2f, bow_scale_zeta, dt);
            step_spring(&bow_state.rot, &bow_state.vrot, bow_target_rot, 6.4f, 0.85f, dt);
            if (bow_state.scale <= 0.0f) {
                bow_state.scale = 0.0f;
                if (bow_state.vscale < 0.0f) {
                    bow_state.vscale = 0.0f;
                }
            }
        }
    }
    bow_state.alpha = clampf(bow_state.scale / (0.14f * resp_scale), 0.0f, 1.0f);

    float sx0, sy0, srot0, sscale0;
    float sx1, sy1, srot1, sscale1;
    compute_slide_sway(idx, time_local, &sx0, &sy0, &srot0, &sscale0);
    compute_slide_sway(idx + 1, time_local, &sx1, &sy1, &srot1, &sscale1);

    float sway_x = lerpf(sx0, sx1, frac) * resp_scale;
    float sway_y = lerpf(sy0, sy1, frac) * resp_scale;
    float sway_rot = lerpf(srot0, srot1, frac);
    float sway_scale = lerpf(sscale0, sscale1, frac);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(0);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    if (bow_state.alpha > 0.01f && private_door_texture != 0) {
        float bow_sway_x = sinf(time_local * 1.5f) * 4.0f * resp_scale;
        float bow_sway_y = cosf(time_local * 2.0f) * 6.5f * resp_scale;
        float bow_sway_rot = sinf(time_local * 2.3f) * 16.0f;
        float bow_sway_scale = 1.0f + 0.025f * cosf(time_local * 2.8f);

        float final_bow_scale = MAXf(0.0f, bow_state.scale * bow_sway_scale);
        private_door.params.alpha = bow_state.alpha;
        private_door.params.position = xyzMake(bow_state.x + bow_sway_x, bow_state.y + bow_sway_y, 0.0f);
        private_door.params.rotation = bow_state.rot + bow_sway_rot;
        private_door.params.scale = xyzMake(final_bow_scale, final_bow_scale, 1.0f);
        draw_textured_shape_one(&private_door, main_matrix);
    }

    if (tri_state.alpha > 0.01f && telegram_plane_texture != 0) {
        float final_tri_scale = MAXf(0.0f, tri_state.scale * sway_scale);
        telegram_plane.params.alpha = tri_state.alpha;
        telegram_plane.params.position = xyzMake(tri_state.x + sway_x, tri_state.y + sway_y, 0.0f);
        telegram_plane.params.rotation = tri_state.rot + sway_rot;
        telegram_plane.params.scale = xyzMake(final_tri_scale, final_tri_scale, 1.0f);
        draw_textured_shape_one(&telegram_plane, main_matrix);
    }

    prev_page = current_page;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setScrollOffset(JNIEnv *env, jclass class, float a_offset) {
    scroll_offset = a_offset;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setPage(JNIEnv *env, jclass class, int32_t page) {
    if (current_page != page) {
        prev_page = current_page;
        current_page = page;
    }
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setDate(JNIEnv *env, jclass class, float a) {
    date = a;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setIcTextures(JNIEnv *env, jclass class, GLuint a_ic_bubble_dot, GLuint a_ic_bubble, GLuint a_ic_cam_lens, GLuint a_ic_cam, GLuint a_ic_pencil, GLuint a_ic_pin, GLuint a_ic_smile_eye, GLuint a_ic_smile, GLuint a_ic_videocam) {
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setTelegramTextures(JNIEnv *env, jclass class, GLuint a_telegram_sphere, GLuint a_telegram_plane, GLuint a_telegram_mask) {
    telegram_plane_texture = a_telegram_plane;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setFastTextures(JNIEnv *env, jclass class, GLuint a_fast_body, GLuint a_fast_spiral, GLuint a_fast_arrow, GLuint a_fast_arrow_shadow) {
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setFreeTextures(JNIEnv *env, jclass class, GLuint a_knot_up, GLuint a_knot_down) {
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setPowerfulTextures(JNIEnv *env, jclass class, GLuint a_powerful_mask, GLuint a_powerful_star, GLuint a_powerful_infinity, GLuint a_powerful_infinity_white) {
}

JNIEXPORT void Java_org_telegram_messenger_Intro_setPrivateTextures(JNIEnv *env, jclass class, GLuint a_private_door, GLuint a_private_screw) {
    private_door_texture = a_private_door;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_onSurfaceCreated(JNIEnv *env, jclass class) {
    current_page = 0;
    prev_page = 0;
    scroll_offset = 0.0f;
    date = 0.0f;
    time_local = 0.0f;
    tri_initialized = 0;

    setup_shaders();

    if (telegram_plane.data != NULL) {
        free(telegram_plane.data);
        telegram_plane.data = NULL;
    }
    if (private_door.data != NULL) {
        free(private_door.data);
        private_door.data = NULL;
    }

    telegram_plane = create_textured_rectangle(CSizeMake(150.0f, 150.0f), telegram_plane_texture);
    private_door = create_textured_rectangle(CSizeMake(136.0f, 136.0f), private_door_texture);
    surfaceCreated = 1;
}

JNIEXPORT void Java_org_telegram_messenger_Intro_onSurfaceChanged(JNIEnv *env, jclass class, int32_t a_width_px, int32_t a_height_px, float a_scale_factor, int32_t a1) {
    glViewport(0, 0, a_width_px, a_height_px);
    float logical_w = (a_scale_factor > 0.0f) ? ((float) a_width_px / a_scale_factor) : (float) a_width_px;
    float logical_h = (a_scale_factor > 0.0f) ? ((float) a_height_px / a_scale_factor) : (float) a_height_px;
    width = (int32_t) logical_w;
    height = (int32_t) logical_h;
    scale_factor = a_scale_factor;
    mat4x4_plain(main_matrix, logical_w, logical_h);
    y_offset = a1 * main_matrix[1][1];
    y_offset_absolute = a1;
}
