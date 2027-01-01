/*
 * One cycle of the color combiner of motech/combiner.h, one body for GLSL 450 and GLSL ES 3.00. It has no
 * version line and no binding.
 *
 * The host defines this before it:
 *   vec4 motech_combine_at(int row)   row of the MoTechCombineForms of the draw, ten for each cycle
 *
 * a - b, c and d come as sums of the texel, the shade and the result of the last cycle, so no pixel asks
 * which source an input names.
 */

mediump vec3 motech_combine_color(int row, int form, mediump vec4 texel, mediump vec4 shade, mediump vec4 last) {
    mediump vec4 by = motech_combine_at(row + form * 2);
    mediump vec4 even = motech_combine_at(row + form * 2 + 1);
    mediump float of_last = motech_combine_at(row + 6)[form];
    mediump float grey = texel.a * by.w + shade.a * even.w + last.a * of_last;
    return texel.rgb * by.x + shade.rgb * by.y + last.rgb * by.z + grey + even.rgb;
}

mediump float motech_combine_alpha(int row, int form, mediump vec4 texel, mediump vec4 shade, mediump vec4 last) {
    mediump vec4 by = motech_combine_at(row + 7 + form);
    return texel.a * by.x + shade.a * by.y + last.a * by.z + by.w;
}

/* The cycle whose rows start at `row`. last is 0 in the first one. */
mediump vec4 motech_combine(int row, mediump vec4 texel, mediump vec4 shade, mediump vec4 last) {
    mediump vec3 color = motech_combine_color(row, 0, texel, shade, last) * motech_combine_color(row, 1, texel, shade, last) +
                 motech_combine_color(row, 2, texel, shade, last);
    mediump float alpha = motech_combine_alpha(row, 0, texel, shade, last) * motech_combine_alpha(row, 1, texel, shade, last) +
                  motech_combine_alpha(row, 2, texel, shade, last);
    return clamp(vec4(color, alpha), 0.0, 1.0);
}
