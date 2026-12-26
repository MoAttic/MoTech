#!/bin/sh
# Compiles the shared light shader as GLSL 450 for SPIR-V and as GLSL ES 3.00, with every tap count
# and with highlights on and off. Usage: light_surface_glsl.sh <glslangValidator> <light_surface.glsl>
set -eu
compiler=$1
body=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

host() {
    cat <<'END'
uniform highp sampler2D light_rows;
uniform highp sampler2D tile_rows;
uniform highp sampler2D atlas;
END
}

# $1 is the language, $2 the taps, $3 the highlights.
shader() {
    if [ "$1" = es ]; then
        printf '#version 300 es\nprecision highp float;\nprecision highp int;\n'
        host
        printf 'in vec3 world;\nin vec3 normal;\nout vec4 color;\n'
    else
        printf '#version 450\n'
        host | sed 's/^uniform highp/uniform/' | awk '{print "layout(binding = " NR - 1 ") " $0}'
        printf 'layout(location = 0) in vec3 world;\nlayout(location = 1) in vec3 normal;\n'
        printf 'layout(location = 0) out vec4 color;\n'
    fi
    printf '#define MOTECH_SHADOW_TAPS %s\n#define MOTECH_LIGHT_SPECULAR %s\n' "$2" "$3"
    cat <<'END'
vec4 motech_light_at(int row) { return texelFetch(light_rows, ivec2(row, 0), 0); }
vec4 motech_tile_at(int row) { return texelFetch(tile_rows, ivec2(row, 0), 0); }
float motech_shadow_depth(vec2 uv) { return textureLod(atlas, uv, 0.0).r; }
vec2 motech_shadow_texel() { return 1.0 / vec2(textureSize(atlas, 0)); }
float motech_light_visibility(int light) { return 1.0; }
END
    cat "$body"
    cat <<'END'
void main() {
    vec3 n = normalize(normal);
    vec3 eye = normalize(-world);
    vec3 light = motech_light_surface(0, 4, world, n, eye, vec3(0.5), 0.5, 0.0, vec3(0.1));
    light += motech_light_ambient(n, vec3(0.2), vec3(0.1)) * 0.5;
    light += motech_light_rim(n, eye, vec3(0.3), vec3(0.0, -1.0, 0.0));
    color = vec4(motech_light_bend(light, 0.9), 1.0);
}
END
}

for taps in 1 4 9; do
    for highlights in 0 1; do
        shader es "$taps" "$highlights" >"$work/es.frag"
        "$compiler" "$work/es.frag"
        shader vulkan "$taps" "$highlights" >"$work/vulkan.frag"
        "$compiler" -V -o "$work/vulkan.spv" "$work/vulkan.frag"
    done
done
