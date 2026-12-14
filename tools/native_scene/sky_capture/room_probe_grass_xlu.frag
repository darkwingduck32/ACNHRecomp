#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_grass_xlu.glsl"

// The stock GrassXlu shading equations use the measured neutral cube passes.
layout(set = 0, binding = 0) uniform sampler2D normal_map;
layout(set = 0, binding = 1) uniform sampler2D detail_normal;
layout(set = 0, binding = 2) uniform sampler2D mix_map;
layout(set = 0, binding = 3) uniform sampler2D opacity_map;
layout(set = 0, binding = 6) uniform sampler2D prior_probe;
layout(set = 0, binding = 7) uniform sampler2D gradation;
layout(set = 0, binding = 8) uniform sampler2D edge_gradation;

layout(location = 0) in vec2 base_uv;
layout(location = 1) in vec4 detail_and_authored_uv;
layout(location = 2) in vec3 world_normal;
layout(location = 3) in vec3 eye_to_vertex;
layout(location = 4) in vec3 world_position;
layout(location = 5) in vec3 vertex_tint;
layout(location = 0) out vec4 color;

const vec4 original_constants[5] = vec4[] (
    vec4(1.0, -0.1111111119389534, 0.8999999761581421, 0.3499999940395355),
    vec4(0.949999988079071, 1.0000000116860974e-07, -0.018729299306869507, -0.2121143937110901),
    vec4(1.5707287788391113, 3.1415927410125732, 0.5866109728813171, 0.11447799950838089),
    vec4(-0.699999988079071, 0.31830987334251404, -3.1415927410125732, 0.9523809552192688),
    vec4(-1.899999976158142, 0.050387609750032425, 0.0, 0.0)
);

void main()
{
    vec4 _60 = detail_and_authored_uv;
    vec4 _62 = vec4(base_uv, 0, 0);
    vec4 _64 = vec4(0, world_normal.z, -world_normal.y, 0);
    vec4 _66 = vec4(1, 0, 0, 0);
    vec4 _68 = vec4(eye_to_vertex, 0);
    vec4 _70 = vec4(world_normal, 0);
    vec4 _72 = vec4(world_position, 0);
    vec4 _80 = vec4(vertex_tint, 0);
    vec4 _82 = vec4(0);
    float _96 = _60.x;
    float _98 = _60.y;
    vec3 _102 = texture(mix_map, vec2(_62.x, _62.y)).yzw;
    float _104 = _102.x;
    vec2 _108 = texture(normal_map, vec2(_96, _98)).xy;
    float _110 = _108.x;
    float _112 = _108.y;
    float _114 = _60.w;
    float _116 = _60.z;
    float _118 = texture(opacity_map, vec2(_116, _114)).w;
    vec2 _120 = texture(detail_normal, vec2(_116, _114)).xy;
    vec3 _122 = texture(edge_gradation, vec2(0.0, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    float _124 = _122.x;
    float _126 = _122.y;
    float _128 = _122.z;
    vec3 _130 = texture(edge_gradation, vec2(1.0, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    vec3 _132 = texture(gradation, vec2(_102.z * texture(mix_map, vec2(_96, _98)).x, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    float _134 = _64.x;
    float _136 = _66.x;
    float _138 = _64.y;
    float _140 = _66.y;
    float _142 = _64.z;
    float _144 = _66.z;
    float _146 = _68.x;
    float _148 = _70.x;
    float _150 = _68.y;
    float _152 = _70.y;
    float _154 = _70.z;
    float _156 = _72.z;
    float _158 = _68.z;
    float _160 = _118 * (vec4(material.coverage.y, 0, 0, 0).x * vec4(0, 0, material.coverage.x, 0).z);
    float _162 = inversesqrt(fma(_142, _142, fma(_138, _138, _134 * _134)));
    float _164 = inversesqrt(fma(_144, _144, fma(_140, _140, _136 * _136)));
    float _166 = inversesqrt(fma(_158, _158, fma(_150, _150, _146 * _146)));
    float _168 = fma(_110, vec4(material.coverage.zw, 0, 0).y, _120.x * vec4(material.coverage.zw, 0, 0).x);
    float _170 = fma(_112, vec4(material.coverage.zw, 0, 0).y, _120.y * vec4(material.coverage.zw, 0, 0).x);
    float _172 = sqrt(clamp((-fma(_110, _110, _112 * _112)) + 1.0, 0.0, 1.0));
    float _174 = _158 * _166;
    float _176 = _150 * _166;
    float _178 = _146 * _166;
    float _180 = inversesqrt(fma(_154, _154, fma(_152, _152, _148 * _148)));
    float _182 = inversesqrt(fma(_172, _172, fma(_170, _170, _168 * _168)));
    float _184 = _170 * _182;
    float _186 = _168 * _182;
    float _188 = _172 * _182;
    float _190 = fma(_186, _144 * _164, _184 * (_142 * _162));
    float _192 = fma(_188, _148 * _180, fma(_186, _136 * _164, _184 * (_134 * _162)));
    float _194 = fma(_188, _152 * _180, fma(_186, _140 * _164, _184 * (_138 * _162)));
    float _196 = fma(_188, _154 * _180, _190);
    float _198 = inversesqrt(fma(_196, _196, fma(_194, _194, _192 * _192)));
    float _200 = _194 * _198;
    float _202 = _192 * _198;
    float _204 = _196 * _198;
    float _206 = (((fma(vec4(0).y, -vec4(0).z, _156) + vec4(0).y) * 0.0062500000931322574615478515625) * vec4(0).x) * 0.01745329238474369049072265625;
    float _208 = clamp(fma(_204, -_174, fma(_202, -_178, _200 * (-_176))), 0.0, 1.0);
    float _210 = fma(_204 * _208, 2.0, _174);
    float _212 = fma(_200 * _208, 2.0, _176);
    float _214 = _190;
    float _216 = sin(_206);
    if (_160 <= 0.0)
    {
        discard;
    }
    float _218 = fma(_202 * _208, 2.0, _178);
    float _220 = fma(_204, _204, _202 * _202);
    float _222 = fma((-_210) + fma(_212, -sin(_206), cos(_206) * _210), vec4(0).z, _210);
    float _224 = _210 * sin(_206);
    float _226 = fma(_222, _222, _218 * _218);
    bool _230 = sqrt(_220) > original_constants[1].y;
    float _232 = fma(_102.y, original_constants[0].z, 0.100000001490116119384765625);
    float _234 = _224;
    if (_230)
    {
        _214 = inversesqrt(_220);
    }
    bool _236 = sqrt(_226) > original_constants[1].y;
    float _238 = abs(_200) + (-0.0);
    float _240 = fma((-_212) + fma(cos(_206), _212, _224), vec4(0).z, _212);
    if (!_230)
    {
        _234 = 0.0;
    }
    float _242 = _234;
    if (_236)
    {
        _216 = inversesqrt(_226);
    }
    float _244 = abs(_240) + (-0.0);
    if (_230)
    {
        _242 = _202 * _214;
    }
    float _246 = _242;
    bool _248 = 0.0 <= vec4(0, 0, 0, material.reflection.z).w;
    float _250 = 0.0;
    if (!_236)
    {
        _250 = 0.0;
    }
    float _252 = abs(_246) + (-0.0);
    float _254 = _250;
    if (_236)
    {
        _254 = _218 * _216;
    }
    float _256 = _254;
    float _260 = fma(_252, original_constants[1].z, 0.074261002242565155029296875);
    bool _262 = (-_204) > 0.0;
    float _264 = fma(fma(fma(_238, original_constants[1].z, 0.074261002242565155029296875), _238, original_constants[1].w), _238, original_constants[2].x) * sqrt((-abs(_200)) + 1.0);
    float _266 = abs(_256) + (-0.0);
    float _270 = _260;
    if (_248)
    {
        _270 = vec4(room.grass_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.reflection.z).w;
    }
    float _272 = _270;
    if (!_248)
    {
        _272 = vec4(room.grass_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.reflection.z).w);
    }
    float _274 = float(_246 < 0.0);
    float _276 = fma(fma(fma(_244, original_constants[1].z, 0.074261002242565155029296875), _244, original_constants[1].w), _244, original_constants[2].x) * sqrt((-abs(_240)) + 1.0);
    float _280 = float(_200 < 0.0);
    float _282 = fma(fma(_260, _252, original_constants[1].w), _252, original_constants[2].x) * sqrt((-abs(_246)) + 1.0);
    float _284 = clamp(_272 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    bool _286 = _222 > 0.0;
    float _292 = float(_240 < 0.0);
    float _296 = float(_256 < 0.0);
    float _298 = fma(fma(fma(_266, original_constants[1].z, 0.074261002242565155029296875), _266, original_constants[1].w), _266, original_constants[2].x) * sqrt((-abs(_256)) + 1.0);
    float _300 = fma((-_232) + room.feature_targets.z, clamp(_284 + (-0.0), 0.0, 1.0), _232);
    float _304 = fma(_274, original_constants[2].y, fma(_274 * _282, -2.0, _282));
    float _318 = fma(_296 * _298, -2.0, _298);
    float _320 = fma(_296, original_constants[2].y, _318);
    float _322 = _318;
    float _324 = _296;
    if (_262)
    {
        _322 = _304 * 0.15915493667125701904296875;
    }
    float _326 = _322;
    if (!_262)
    {
        _326 = _304 * (-0.15915493667125701904296875);
    }
    if (_286)
    {
        _324 = _320 * 0.15915493667125701904296875;
    }
    float _328 = _324;
    if (!_286)
    {
        _328 = _320 * (-0.15915493667125701904296875);
    }
    vec3 _330 = textureLod(prior_probe, vec2(_326, fma(_280, original_constants[2].y, fma(_280 * _264, -2.0, _264)) * 0.3183098733425140380859375), 4.0).xyz;
    float _332 = _330.x;
    float _334 = _330.y;
    float _336 = _330.z;
    vec3 _338 = textureLod(prior_probe, vec2(_328, fma(_292, original_constants[2].y, fma(_292 * _276, -2.0, _276)) * 0.3183098733425140380859375), _300 * 3.0).xyz;
    float _340 = _338.x;
    float _342 = _338.y;
    float _344 = _338.z;
    float _348 = (_300 * 0.5) * _300;
    float _350 = (-_208) + 1.0;
    float _352 = _110 * vec4(0, material.edge.w, material.reflection.w, 0).z;
    float _354 = exp2(log2(_350) * vec4(0, material.edge.w, material.reflection.w, 0).y);
    float _356 = _104 * _104;
    float _358 = fma((-_124) + _130.x, vec4(room.grass_controls.y, 1, 0, 0).x, _124) * _354;
    float _360 = (-_178) + (-room.light_travel.x);
    float _362 = fma(_358, fma(_104, -_356, _104), _104 * _356);
    float _367 = (-_176) + (-room.light_travel.y);
    float _369 = clamp(_104 * _118, 0.0, 1.0);
    float _373 = (-_174) + (-room.light_travel.z);
    float _375 = clamp(fma(_104, fma((-_126) + _130.y, vec4(room.grass_controls.y, 1, 0, 0).x, _126) * _354, clamp(fma(_132.y, _80.y, _352), 0.0, 1.0)), 0.0, 1.0);
    float _381 = inversesqrt(fma(_373, _373, fma(_367, _367, _360 * _360)));
    float _387 = _284 * room.feature_targets.x;
    float _391 = fma(fma(_152, _180, -_200), _387, _200);
    float _393 = _367 * _381;
    float _395 = _360 * _381;
    float _405 = fma(fma(_148, _180, -_202), _387, _202);
    float _407 = fma(fma(_154, _180, -_204), _387, _204);
    float _409 = _373 * _381;
    float _413 = fma(_391, 0.5, 0.5);
    float _417 = clamp(fma(_104, fma((-_128) + _130.z, vec4(room.grass_controls.y, 1, 0, 0).x, _128) * _354, clamp(fma(_132.z, _80.z, _352), 0.0, 1.0)), 0.0, 1.0);
    float _421 = _300 * _300;
    float _423 = fma(_407, -room.light_travel.z, fma(_405, -room.light_travel.x, _391 * (-room.light_travel.y)));
    float _425 = clamp(fma(_104, _358, clamp(fma(_132.x, _80.x, _352), 0.0, 1.0)), 0.0, 1.0);
    float _427 = clamp(fma(_407, _409, fma(_405, _395, _391 * _393)), 0.0, 1.0) * clamp(fma(_407, _409, fma(_405, _395, _391 * _393)), 0.0, 1.0);
    float _429 = _421 * 0.5;
    float _433 = clamp(_423 + (-0.0), 0.0, 1.0);
    float _437 = _421 * _421;
    float _439 = abs(_423) + (-0.0);
    float _443 = clamp(min(_284 * vec4(room.reflection_controls.z, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _445 = fma(_439, 0.5, _439 * 0.25) + 0.5;
    float _447 = fma(_375 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _449 = fma(fma(_375, _375, -_375), _443, _375);
    float _451 = fma(_425 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _453 = fma(_417 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _455 = fma(fma(_425, _425, -_425), _443, _425);
    float _457 = clamp(min(_284, 0.5) + (-0.0), 0.0, 1.0);
    float _459 = fma(fma(_417, _417, -_417), _443, _417);
    float _461 = exp2(log2((-clamp(fma(_409, -room.light_travel.z, fma(_395, -room.light_travel.x, _393 * (-room.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _463 = fma((-_451) + room.feature_targets.y, _457, _451);
    float _465 = clamp((-_391) + (-0.0), 0.0, 1.0);
    float _467 = fma((-_453) + room.feature_targets.y, _457, _453);
    float _469 = exp2(log2(_350) * 5.0);
    float _471 = 0.0;
    float _473 = fma((-_447) + room.feature_targets.y, _457, _447);
    float _475 = _433 * ((((1.0 / (_429 + fma(_208, -_429, _208))) * 0.25) * (1.0 / (_429 + fma(_433, -_429, _433)))) * (_437 * (1.0 / ((fma(_427, _437, -_427) + 1.0) * (fma(_427, _437, -_427) + 1.0)))));
    float _479 = _362 * clamp(_461 + fma(_463, -_461, _463), 0.0, 1.0);
    float _488 = _362 * clamp(_461 + fma(_473, -_461, _473), 0.0, 1.0);
    float _490 = (1.0 / (_348 + fma(_208, -_348, _208))) * (1.0 / (_348 + fma(_208, -_348, _208)));
    float _492 = _369 * (_455 * _455);
    float _494 = _369 * (_449 * _449);
    float _496 = _369 * (_459 * _459);
    float _498 = (-clamp(max((-_369) + 1.0, clamp(fma(clamp(min(_284, original_constants[1].x) + (-0.0), 0.0, 1.0), room.feature_targets.w, -vec4(1).x) + 1.0, 0.0, 1.0)) + (-0.0), 0.0, 1.0)) + 1.0;
    float _500 = (-clamp((-_369) + 1.0, 0.0, 1.0)) + 1.0;
    float _504 = (max(0.0, (_423 + 0.300000011920928955078125) * 0.769230782985687255859375) * max(0.0, (_423 + 0.300000011920928955078125) * 0.769230782985687255859375)) * 1.10253584384918212890625;
    float _506 = 0.0;
    float _508 = fma(_498 + (-_500), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).z, 1.0);
    float _510 = fma(_506, -_508, _508);
    float _512 = _362 * clamp(_461 + fma(_467, -_461, _467), 0.0, 1.0);
    float _514 = (_510 * room.light_rgb.x) * (_492 + fma(_500, -_492, _500));
    float _516 = (_510 * room.light_rgb.y) * (_494 + fma(_500, -_494, _500));
    float _518 = (_510 * room.light_rgb.z) * (_496 + fma(_500, -_496, _500));
    float _520 = _465 * ((-_332) + _82.x);
    float _522 = _514 * fma(_479, -_504, _504);
    float _524 = _516 * fma(_488, -_504, _504);
    float _526 = _465 * ((-_334) + _82.y);
    float _528 = _518 * fma(_512, -_504, _504);
    float _530 = ((_479 * _514) * _475) * 0.3183098733425140380859375;
    float _532 = ((_488 * _516) * _475) * 0.3183098733425140380859375;
    float _534 = fma(_520, -vec4(1, room.grass_controls.x, 0, 0).x, _332 + _520);
    float _536 = _465 * ((-_336) + _82.z);
    float _538 = ((_512 * _518) * _475) * 0.3183098733425140380859375;
    float _558 = _522;
    float _560 = _524;
    float _562 = _528;
    float _564 = _471;
    float _566 = _471;
    float _568 = _471;
    float _570 = _530;
    float _572 = _532;
    float _574 = _538;
    float _738 = _558;
    float _740 = _560;
    float _742 = _562;
    float _746 = fma(_526, -vec4(1, room.grass_controls.x, 0, 0).x, _334 + _526);
    float _748 = fma(_536, -vec4(1, room.grass_controls.x, 0, 0).x, _336 + _536);
    float _750 = _506 * fma(fma(fma(_445, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _445 * 0.699999988079071044921875), -vec4(1, room.grass_controls.x, 0, 0).x, fma(fma(_445, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _445 * 0.699999988079071044921875));
    float _752 = _494 + fma(_498, -_494, _498);
    float _758 = fma(_748, original_constants[2].w, fma(_746, original_constants[2].z, _534 * 0.298911988735198974609375));
    float _762 = exp2(log2(_350) * vec4(material.edge.x, 0, 0, 0).x);
    float _764 = exp2(log2(_350) * vec4(material.edge.yz, 0, 0).x);
    float _766 = fma(clamp(fma(_742, original_constants[2].w, fma(_740, original_constants[2].z, _738 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(room.reflection_controls.x, 1, 1, 0).x, vec4(room.reflection_controls.x, 1, 1, 0).x);
    float _768 = fma(fma((fma(_534 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_463, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _413, room.hemisphere_bottom.x), -(_362 * _463), fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _413, room.hemisphere_bottom.x))), _766, fma((fma(_534 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_463, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _413, room.hemisphere_bottom.x), -(_362 * _463), fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _413, room.hemisphere_bottom.x))));
    float _770 = fma(fma((fma(_746 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_473, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _413, room.hemisphere_bottom.y), -(_362 * _473), fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _413, room.hemisphere_bottom.y))), _766, fma((fma(_746 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_473, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _413, room.hemisphere_bottom.y), -(_362 * _473), fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _413, room.hemisphere_bottom.y))));
    float _3841 = 0.0;
    float _772 = _362 * _3841;
    float _774 = fma(fma((fma(_748 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_467, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _413, room.hemisphere_bottom.z), -(_362 * _467), fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _413, room.hemisphere_bottom.z))), _766, fma((fma(_748 + (-_758), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _758) * room.probe_eye_gain.w) * fma(_467, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _413, room.hemisphere_bottom.z), -(_362 * _467), fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _413, room.hemisphere_bottom.z))));
    float _776 = _492 + fma(_498, -_492, _498);
    float _782 = fma(_774, original_constants[2].w, fma(_770, original_constants[2].z, _768 * 0.298911988735198974609375));
    float _784 = fma(_344, original_constants[2].w, fma(_342, original_constants[2].z, _340 * 0.298911988735198974609375));
    float _786 = _496 + fma(_498, -_496, _498);
    float _4130 = fma(_776, fma(_772, vec4(0).x, fma(_208 * fma(fma(_340 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w, -_750, fma(_340 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w), _208 * (_490 * (_362 * clamp(_469 + fma(_463, -_469, _463), 0.0, 1.0))), _362 * ((_455 + fma(_455, -_764, _764)) * (_768 * ((_762 * (_782 + _564)) * vec4(material.edge.yz, 0, 0).y))))), _570);
    float _792 = fma(_455 * fma(fma(_768, _776, _738), -vec4(material.reflection.y, 0, 0, 0).x, fma(_768, _776, _738)), original_constants[3].y, _4130);
    float _4219 = fma(_752, fma(_772, vec4(0).y, fma(_208 * fma(fma(_342 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w, -_750, fma(_342 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w), _208 * (_490 * (_362 * clamp(_469 + fma(_473, -_469, _473), 0.0, 1.0))), _362 * ((_449 + fma(_449, -_764, _764)) * (_770 * ((_762 * (_782 + _566)) * vec4(material.edge.yz, 0, 0).y))))), _572);
    float _796 = fma(_449 * fma(fma(_770, _752, _740), -vec4(material.reflection.y, 0, 0, 0).x, fma(_770, _752, _740)), original_constants[3].y, _4219);
    float _4305 = fma(_786, fma(_772, vec4(0).z, fma(_208 * fma(fma(_344 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w, -_750, fma(_344 + (-_784), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _784) * room.probe_eye_gain.w), _208 * (_490 * (_362 * clamp(_469 + fma(_467, -_469, _467), 0.0, 1.0))), _362 * ((_459 + fma(_459, -_764, _764)) * (_774 * ((_762 * (_782 + _568)) * vec4(material.edge.yz, 0, 0).y))))), _574);
    float _798 = fma(_459 * fma(fma(_774, _786, _742), -vec4(material.reflection.y, 0, 0, 0).x, fma(_774, _786, _742)), original_constants[3].y, _4305);
    float _800 = fma((-_792) + vec4(1).x, vec4(0).x, _792);
    float _802 = fma((-_796) + vec4(1).y, vec4(0).x, _796);
    float _804 = fma((-_798) + vec4(1).z, vec4(0).x, _798);
    color.x = _800;
    color.y = _802;
    color.z = _804;
    color.w = _160;
}
