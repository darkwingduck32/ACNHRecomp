#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_cliff_fringe.glsl"

// The stock cliff-fringe shading equations use the measured neutral cube passes.
layout(set = 0, binding = 0) uniform sampler2D albedo_grey;
layout(set = 0, binding = 1) uniform sampler2D normal_map;
layout(set = 0, binding = 2) uniform sampler2D mix_map;
layout(set = 0, binding = 3) uniform sampler2D opacity_map;
layout(set = 0, binding = 6) uniform sampler2D prior_probe;
layout(set = 0, binding = 7) uniform sampler2D gradation;
layout(set = 0, binding = 8) uniform sampler2D edge_gradation;

layout(location = 0) in vec2 cliff_uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 eye_to_vertex;
layout(location = 3) in vec3 world_position;
layout(location = 4) in float vertex_opacity;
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
    vec4 _56 = vec4(cliff_uv, 0, vertex_opacity);
    vec4 _58 = vec4(0, world_normal.z, -world_normal.y, 0);
    vec4 _60 = vec4(1, 0, 0, 0);
    vec4 _62 = vec4(eye_to_vertex, 0);
    vec4 _64 = vec4(world_normal, 0);
    vec4 _66 = vec4(world_position, 0);
    vec4 _74 = vec4(0);
    float _88 = _56.x;
    float _90 = _56.y;
    vec2 _94 = texture(normal_map, vec2(_88, _90)).xy;
    float _96 = _94.x;
    float _98 = _94.y;
    vec2 _100 = texture(mix_map, vec2(_88, _90)).yz;
    float _102 = _100.x;
    vec3 _106 = texture(edge_gradation, vec2(0.0, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    float _108 = _106.x;
    float _110 = _106.y;
    float _112 = _106.z;
    vec3 _114 = texture(edge_gradation, vec2(1.0, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    vec3 _116 = texture(gradation, vec2(texture(albedo_grey, vec2(_88, _90)).x, vec4(1, room.grass_controls.x, 0, 0).y)).xyz;
    float _118 = _58.x;
    float _120 = _58.y;
    float _122 = _60.x;
    float _124 = _58.z;
    float _126 = _60.y;
    float _128 = _62.x;
    float _130 = _64.x;
    float _132 = _60.z;
    float _134 = _62.y;
    float _136 = _64.y;
    float _138 = _64.z;
    float _140 = _62.z;
    float _142 = _66.z;
    float _144 = inversesqrt(fma(_124, _124, fma(_120, _120, _118 * _118)));
    float _146 = inversesqrt(fma(_132, _132, fma(_126, _126, _122 * _122)));
    float _148 = inversesqrt(fma(_140, _140, fma(_134, _134, _128 * _128)));
    float _150 = inversesqrt(fma(_138, _138, fma(_136, _136, _130 * _130)));
    float _152 = _134 * _148;
    float _154 = _128 * _148;
    float _156 = _140 * _148;
    float _158 = sqrt(clamp((-fma(_96, _96, _98 * _98)) + 1.0, 0.0, 1.0));
    float _160 = fma(_130 * _150, _158, fma(_96, _122 * _146, (_118 * _144) * _98));
    float _162 = fma(_136 * _150, _158, fma(_96, _126 * _146, (_120 * _144) * _98));
    float _164 = fma(_138 * _150, _158, fma(_96, _132 * _146, (_124 * _144) * _98));
    float _166 = inversesqrt(fma(_164, _164, fma(_162, _162, _160 * _160)));
    float _168 = (vec4(material.alpha.y, 0, 0, 0).x * vec4(0, 0, material.alpha.x, 0).z) * (_56.w * texture(opacity_map, vec2(_88, _90)).x);
    float _170 = _162 * _166;
    float _172 = _160 * _166;
    float _174 = _164 * _166;
    float _176 = (((fma(vec4(0).y, -vec4(0).z, _142) + vec4(0).y) * 0.0062500000931322574615478515625) * vec4(0).x) * 0.01745329238474369049072265625;
    float _178 = clamp(fma(_174, -_156, fma(_172, -_154, _170 * (-_152))), 0.0, 1.0);
    float _180 = fma(_174 * _178, 2.0, _156);
    float _182 = fma(_170 * _178, 2.0, _152);
    float _184 = fma(_172 * _178, 2.0, _154);
    float _186 = sin(_176);
    float _188 = cos(_176);
    float _190 = _148;
    if (_168 <= 0.0)
    {
        discard;
    }
    float _192 = fma((-_180) + fma(_182, -sin(_176), cos(_176) * _180), vec4(0).z, _180);
    bool _196 = 0.0 <= vec4(0, 0, 0, material.reflection.z).w;
    float _198 = fma(_192, _192, _184 * _184);
    float _200 = fma(_100.y, original_constants[0].z, 0.100000001490116119384765625);
    float _202 = fma((-_182) + fma(cos(_176), _182, _180 * sin(_176)), vec4(0).z, _182);
    bool _206 = sqrt(_198) > original_constants[1].y;
    float _208 = abs(_202) + (-0.0);
    if (_206)
    {
        _186 = inversesqrt(_198);
    }
    if (!_206)
    {
        _188 = 0.0;
    }
    float _210 = _188;
    if (_206)
    {
        _190 = inversesqrt(_198);
    }
    float _212 = _190;
    if (!_206)
    {
        _212 = 0.0;
    }
    float _214 = _212;
    float _216 = _214;
    if (_206)
    {
        _210 = _184 * _186;
    }
    float _218 = _210;
    if (_206)
    {
        _216 = _184 * _214;
    }
    float _222 = _216;
    float _224 = fma(_208, original_constants[1].z, 0.074261002242565155029296875);
    float _226 = abs(_218) + (-0.0);
    float _230 = abs(_222) + (-0.0);
    float _232 = _224;
    if (_196)
    {
        _232 = vec4(room.grass_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.reflection.z).w;
    }
    float _234 = _232;
    if (!_196)
    {
        _234 = vec4(room.grass_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.reflection.z).w);
    }
    float _236 = float(_222 < 0.0);
    float _240 = fma(fma(_224, _208, original_constants[1].w), _208, original_constants[2].x) * sqrt((-abs(_202)) + 1.0);
    bool _244 = _192 > 0.0;
    float _246 = float(_202 < 0.0);
    float _248 = float(_218 < 0.0);
    float _250 = clamp(_234 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    float _252 = fma(fma(fma(_226, original_constants[1].z, 0.074261002242565155029296875), _226, original_constants[1].w), _226, original_constants[2].x) * sqrt((-abs(_218)) + 1.0);
    float _254 = fma(fma(fma(_230, original_constants[1].z, 0.074261002242565155029296875), _230, original_constants[1].w), _230, original_constants[2].x) * sqrt((-abs(_222)) + 1.0);
    float _256 = fma((-_200) + room.feature_targets.z, clamp(_250 + (-0.0), 0.0, 1.0), _200);
    float _262 = fma(_236, original_constants[2].y, fma(_254 * _236, -2.0, _254));
    float _266 = fma(_248, original_constants[2].y, fma(_252 * _248, -2.0, _252));
    float _276 = _248;
    float _278 = 0.0;
    if (_244)
    {
        _276 = _266 * 0.15915493667125701904296875;
    }
    float _282 = _276;
    if (!_244)
    {
        _282 = _266 * (-0.15915493667125701904296875);
    }
    if (_244)
    {
        _278 = _262 * 0.15915493667125701904296875;
    }
    float _286 = _278;
    if (!_244)
    {
        _286 = _262 * (-0.15915493667125701904296875);
    }
    float _292 = fma(_246, original_constants[2].y, fma(_240 * _246, -2.0, _240)) * 0.3183098733425140380859375;
    vec3 _294 = textureLod(prior_probe, vec2(_286, _292), 4.0).xyz;
    float _296 = _294.x;
    float _298 = _294.y;
    float _300 = _294.z;
    vec3 _302 = textureLod(prior_probe, vec2(_282, _292), _256 * 3.0).xyz;
    float _304 = _302.x;
    float _306 = _302.y;
    float _308 = _302.z;
    float _312 = (-_178) + 1.0;
    float _314 = (-_156) + (-room.light_travel.z);
    float _316 = exp2(log2(_312) * vec4(0, 0, 0, material.edge.w).w);
    float _318 = _102 * _102;
    float _320 = clamp(fma(fma((-_112) + _114.z, vec4(room.grass_controls.y, 1, 0, 0).x, _112) * _316, _102, _116.z), 0.0, 1.0);
    float _325 = (-_154) + (-room.light_travel.x);
    float _329 = (-_152) + (-room.light_travel.y);
    float _337 = inversesqrt(fma(_314, _314, fma(_329, _329, _325 * _325)));
    float _351 = _325 * _337;
    float _353 = _329 * _337;
    float _355 = _314 * _337;
    float _359 = _250 * room.feature_targets.x;
    float _361 = (-_102) + 1.0;
    float _363 = fma(fma(_136, _150, -_170), _359, _170);
    float _365 = fma(fma(_130, _150, -_172), _359, _172);
    float _367 = fma(fma(_138, _150, -_174), _359, _174);
    float _369 = clamp(min(_250, original_constants[1].x) + (-0.0), 0.0, 1.0) * room.feature_targets.w;
    float _371 = fma(_363, 0.5, 0.5);
    float _373 = _256 * _256;
    float _377 = _373 * 0.5;
    float _379 = fma(_367, -room.light_travel.z, fma(_365, -room.light_travel.x, _363 * (-room.light_travel.y)));
    float _383 = clamp(_379 + (-0.0), 0.0, 1.0);
    float _387 = clamp(max(_369, _361) + (-0.0), 0.0, 1.0);
    float _389 = (_256 * 0.5) * _256;
    float _391 = abs(_379) + (-0.0);
    float _395 = clamp(fma(fma((-_108) + _114.x, vec4(room.grass_controls.y, 1, 0, 0).x, _108) * _316, _102, _116.x), 0.0, 1.0);
    float _397 = _373 * _373;
    float _399 = clamp(fma(_367, _355, fma(_365, _351, _363 * _353)), 0.0, 1.0) * clamp(fma(_367, _355, fma(_365, _351, _363 * _353)), 0.0, 1.0);
    float _401 = clamp(fma(fma((-_110) + _114.y, vec4(room.grass_controls.y, 1, 0, 0).x, _110) * _316, _102, _116.y), 0.0, 1.0);
    float _405 = fma(_395, fma(_102, -_318, _102), _102 * _318);
    float _409 = clamp(min(_250 * vec4(room.reflection_controls.z, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _411 = fma(fma(_395, _395, -_395), _409, _395);
    float _413 = fma(fma(_401, _401, -_401), _409, _401);
    float _415 = exp2(log2(_312) * 5.0);
    float _417 = fma(_401 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _419 = fma(_395 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _421 = fma(_320 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _423 = clamp(min(_250, 0.5) + (-0.0), 0.0, 1.0);
    float _425 = fma(fma(_320, _320, -_320), _409, _320);
    float _427 = fma((-_417) + room.feature_targets.y, _423, _417);
    float _429 = fma((-_419) + room.feature_targets.y, _423, _419);
    float _431 = fma((-_421) + room.feature_targets.y, _423, _421);
    float _433 = (-clamp(fma((-_387) + (_369 + max(0.0, _361)), vec4(material.reflection.w, 0, 0, 0).x, _387), 0.0, 1.0)) + 1.0;
    float _435 = exp2(log2((-clamp(fma(_355, -room.light_travel.z, fma(_351, -room.light_travel.x, _353 * (-room.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _439 = _383 * ((((1.0 / (_377 + fma(_178, -_377, _178))) * 0.25) * (1.0 / (_377 + fma(_377, -_383, _383)))) * (_397 * (1.0 / ((fma(_399, _397, -_399) + 1.0) * (fma(_399, _397, -_399) + 1.0)))));
    float _441 = (1.0 / (_389 + fma(_178, -_389, _178))) * (1.0 / (_389 + fma(_178, -_389, _178)));
    float _443 = _102 * (_425 * _425);
    float _447 = fma(_391, 0.5, _391 * 0.25) + 0.5;
    float _449 = _405 * clamp(_435 + fma(_429, -_435, _429), 0.0, 1.0);
    float _451 = clamp((-_363) + (-0.0), 0.0, 1.0);
    float _460 = (-clamp((-_102) + 1.0, 0.0, 1.0)) + 1.0;
    float _462 = fma(_433 + (-_460), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).z, 1.0);
    float _464 = _102 * (_411 * _411);
    float _466 = _102 * (_413 * _413);
    float _468 = 0.0;
    float _470 = (max(0.0, (_379 + 0.300000011920928955078125) * 0.769230782985687255859375) * max(0.0, (_379 + 0.300000011920928955078125) * 0.769230782985687255859375)) * 1.10253584384918212890625;
    float _472 = _405 * clamp(_435 + fma(_427, -_435, _427), 0.0, 1.0);
    float _474 = _405 * clamp(_435 + fma(_431, -_435, _431), 0.0, 1.0);
    float _476 = 0.0;
    float _478 = fma(_476, -_462, _462);
    float _480 = _464 + fma(_464, -_433, _433);
    float _482 = (_478 * room.light_rgb.x) * (_464 + fma(_464, -_460, _460));
    float _484 = (_478 * room.light_rgb.y) * (_466 + fma(_466, -_460, _460));
    float _486 = (_478 * room.light_rgb.z) * (_443 + fma(_443, -_460, _460));
    float _488 = fma(_449, -_470, _470) * _482;
    float _490 = _451 * ((-_296) + _74.x);
    float _492 = fma(_472, -_470, _470) * _484;
    float _494 = _466 + fma(_466, -_433, _433);
    float _496 = ((_472 * _484) * _439) * 0.3183098733425140380859375;
    float _498 = _443 + fma(_443, -_433, _433);
    float _500 = _451 * ((-_298) + _74.y);
    float _502 = fma(_490, -vec4(1, room.grass_controls.x, 0, 0).x, _296 + _490);
    float _504 = fma(_474, -_470, _470) * _486;
    float _506 = ((_449 * _482) * _439) * 0.3183098733425140380859375;
    float _508 = _451 * ((-_300) + _74.z);
    float _510 = ((_474 * _486) * _439) * 0.3183098733425140380859375;
    float _530 = _488;
    float _532 = _492;
    float _534 = _504;
    float _536 = _468;
    float _538 = _468;
    float _540 = _468;
    float _542 = _506;
    float _544 = _496;
    float _546 = _510;
    float _710 = _530;
    float _712 = _532;
    float _714 = _534;
    float _716 = fma(_500, -vec4(1, room.grass_controls.x, 0, 0).x, _298 + _500);
    float _718 = fma(_508, -vec4(1, room.grass_controls.x, 0, 0).x, _300 + _508);
    float _720 = _476 * fma(fma(fma(_447, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _447 * 0.699999988079071044921875), -vec4(1, room.grass_controls.x, 0, 0).x, fma(fma(_447, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _447 * 0.699999988079071044921875));
    float _724 = fma(clamp(fma(_714, original_constants[2].w, fma(_712, original_constants[2].z, _710 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(room.reflection_controls.x, 1, 1, 0).x, vec4(room.reflection_controls.x, 1, 1, 0).x);
    float _726 = fma(_718, original_constants[2].w, fma(_716, original_constants[2].z, _502 * 0.298911988735198974609375));
    float _728 = exp2(log2(_312) * vec4(material.edge.yz, 0, 0).x);
    float _732 = fma(fma((fma(_716 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_427, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _371, room.hemisphere_bottom.y), -(_405 * _427), fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _371, room.hemisphere_bottom.y))), _724, fma((fma(_716 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_427, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _371, room.hemisphere_bottom.y), -(_405 * _427), fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _371, room.hemisphere_bottom.y))));
    float _734 = fma(fma((fma(_718 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_431, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _371, room.hemisphere_bottom.z), -(_405 * _431), fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _371, room.hemisphere_bottom.z))), _724, fma((fma(_718 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_431, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _371, room.hemisphere_bottom.z), -(_405 * _431), fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _371, room.hemisphere_bottom.z))));
    float _736 = exp2(log2(_312) * vec4(material.edge.x, 0, 0, 0).x);
    float _738 = fma(fma((fma(_502 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_429, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _371, room.hemisphere_bottom.x), -(_405 * _429), fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _371, room.hemisphere_bottom.x))), _724, fma((fma(_502 + (-_726), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _726) * room.probe_eye_gain.w) * fma(_429, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _371, room.hemisphere_bottom.x), -(_405 * _429), fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _371, room.hemisphere_bottom.x))));
    float _744 = fma(_734, original_constants[2].w, fma(_732, original_constants[2].z, _738 * 0.298911988735198974609375));
    float _3841 = 0.0;
    float _746 = _405 * _3841;
    float _748 = fma(_308, original_constants[2].w, fma(_306, original_constants[2].z, _304 * 0.298911988735198974609375));
    float _3965 = fma(_480, fma(_746, vec4(0).x, fma(_178 * fma(fma(_304 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w, -_720, fma(_304 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w), _178 * (_441 * (_405 * clamp(_415 + fma(_429, -_415, _429), 0.0, 1.0))), _405 * ((_411 + fma(_411, -_728, _728)) * (_738 * ((_736 * (_744 + _536)) * vec4(material.edge.yz, 0, 0).y))))), _542);
    float _754 = fma(_411 * fma(fma(_738, _480, _710), -vec4(material.reflection.y, 0, 0, 0).x, fma(_738, _480, _710)), original_constants[3].y, _3965);
    float _4051 = fma(_494, fma(_746, vec4(0).y, fma(_178 * fma(fma(_306 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w, -_720, fma(_306 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w), _178 * (_441 * (_405 * clamp(_415 + fma(_427, -_415, _427), 0.0, 1.0))), _405 * ((_413 + fma(_413, -_728, _728)) * (_732 * ((_736 * (_744 + _538)) * vec4(material.edge.yz, 0, 0).y))))), _544);
    float _756 = fma(_413 * fma(fma(_732, _494, _712), -vec4(material.reflection.y, 0, 0, 0).x, fma(_732, _494, _712)), original_constants[3].y, _4051);
    float _4137 = fma(_498, fma(_746, vec4(0).z, fma(_178 * fma(fma(_308 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w, -_720, fma(_308 + (-_748), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _748) * room.probe_eye_gain.w), _178 * (_441 * (_405 * clamp(_415 + fma(_431, -_415, _431), 0.0, 1.0))), _405 * ((_425 + fma(_425, -_728, _728)) * (_734 * ((_736 * (_744 + _540)) * vec4(material.edge.yz, 0, 0).y))))), _546);
    float _758 = fma(_425 * fma(fma(_734, _498, _714), -vec4(material.reflection.y, 0, 0, 0).x, fma(_734, _498, _714)), original_constants[3].y, _4137);
    float _762 = fma((-_754) + vec4(1).x, vec4(0).x, _754);
    float _764 = fma((-_756) + vec4(1).y, vec4(0).x, _756);
    float _766 = fma((-_758) + vec4(1).z, vec4(0).x, _758);
    color.x = _762;
    color.y = _764;
    color.z = _766;
    color.w = _168;
}
