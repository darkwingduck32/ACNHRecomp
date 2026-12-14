// The CPU factors out Common and FMAT terms shared by all vertices of this instance.
vec3 bend_field_plant(vec3 position, vec4 pivot_weight, vec4 row_x, vec4 row_y, vec4 row_z, vec4 wind) {
    if (pivot_weight.w == 0.0 || all(equal(wind.zw, vec2(0.0)))) return position;
    vec3 translation = vec3(row_x.w, row_y.w, row_z.w);
    vec3 pivot = vec3(dot(row_x.xyz, pivot_weight.xyz), dot(row_y.xyz, pivot_weight.xyz),
                      dot(row_z.xyz, pivot_weight.xyz));
    vec3 arm = (position - translation) - pivot;
    float phase = fma(pivot_weight.x + pivot_weight.y, wind.y, wind.x);
    float wave = length(arm) * cos(phase * 3.0) * cos(phase) * pivot_weight.w;
    vec2 angle = wave * wind.zw;
    if (any(isnan(angle)) || any(isinf(angle))) return position;
    float cx = cos(angle.x), cz = cos(angle.y), sx = sin(angle.x), sz = sin(angle.y);
    return pivot + translation + vec3(fma(arm.z, sx * sz, fma(arm.y, -cx * sz, arm.x * cz)),
                                      fma(arm.z, -cz * sx, fma(arm.y, cz * cx, arm.x * sz)),
                                      fma(arm.z, cx, arm.y * sx));
}
