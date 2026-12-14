#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_soil_road.glsl"

// Opaque stock soil-road state after applying the measured neutral cube passes.
layout(set = 0, binding = 0) uniform sampler2D normal_map;
layout(set = 0, binding = 1) uniform sampler2D detail_normal;
layout(set = 0, binding = 2) uniform sampler2D mix_map;
layout(set = 0, binding = 3) uniform sampler2D gradation;
layout(set = 0, binding = 6) uniform sampler2D prior_probe;

layout(location = 0) in vec4 terrain_uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 eye_to_vertex;
layout(location = 3) in vec3 world_position;
layout(location = 0) out vec4 color;

const vec4 original_constants[5] = vec4[] (
    vec4(-0.1111111119389534, 1.0, 0.8999999761581421, 0.3499999940395355),
    vec4(0.949999988079071, 1.0000000116860974e-07, -0.018729299306869507, -0.2121143937110901),
    vec4(1.5707287788391113, 3.1415927410125732, 0.5866109728813171, 0.11447799950838089),
    vec4(-0.699999988079071, 0.31830987334251404, -3.1415927410125732, 0.9523809552192688),
    vec4(-1.899999976158142, 0.050387609750032425, 0.0, 0.0)
);

void main()
{
    vec4 _56 = vec4(terrain_uv.xy, 0, 0);
    vec4 _58 = vec4(terrain_uv.zw, 0, 0);
    vec4 _60 = vec4(1, 0, 0, 0);
    vec4 _62 = vec4(0, world_normal.z, -world_normal.y, 0);
    vec4 _66 = vec4(world_normal, 0);
    vec4 _68 = vec4(eye_to_vertex, 0);
    vec4 _70 = vec4(world_position, 0);
    vec4 _76 = vec4(0);
    bool _91 = 0.0 <= vec4(0, 0, 0, material.reflection.z).w;
    float _94 = _56.x;
    float _96 = _56.y;
    float _98 = _58.x;
    float _100 = _58.y;
    vec2 _104 = texture(normal_map, vec2(_94, _96)).xy;
    float _106 = _104.x;
    float _108 = _104.y;
    vec2 _110 = texture(detail_normal, vec2(_98, _100)).xy;
    vec3 _114 = texture(mix_map, vec2(_94, _96)).yzw;
    float _116 = _114.x;
    float _118 = _60.x;
    float _120 = _60.y;
    float _122 = _60.z;
    float _124 = _62.x;
    float _126 = _62.y;
    float _128 = _62.z;
    float _136 = _66.x;
    float _138 = _68.x;
    float _140 = _66.y;
    float _142 = _68.y;
    float _144 = _66.z;
    float _146 = _68.z;
    float _148 = _70.z;
    float _152 = fma(_126, _126, _124 * _124);
    float _154 = inversesqrt(fma(_122, _122, fma(_120, _120, _118 * _118)));
    float _156 = _152;
    if (_91)
    {
        _156 = vec4(room.grass_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.reflection.z).w;
    }
    float _158 = inversesqrt(fma(_128, _128, _152));
    float _160 = _156;
    if (!_91)
    {
        _160 = vec4(room.grass_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.reflection.z).w);
    }
    float _176 = inversesqrt(fma(_144, _144, fma(_140, _140, _136 * _136)));
    float _178 = _114.z * texture(mix_map, vec2(_98, _100)).x;
    float _180 = fma(_106, material.normals.y, _110.x * material.normals.x);
    float _182 = fma(_108, material.normals.y, _110.y * material.normals.x);
    float _184 = sqrt(clamp((-fma(_106, _106, _108 * _108)) + 1.0, 0.0, 1.0));
    float _186 = inversesqrt(fma(_146, _146, fma(_142, _142, _138 * _138)));
    float _188 = inversesqrt(fma(_184, _184, fma(_182, _182, _180 * _180)));
    float _190 = _142 * _186;
    float _192 = _138 * _186;
    float _194 = _146 * _186;
    float _196 = _182 * _188;
    float _198 = _180 * _188;
    float _200 = _184 * _188;
    float _202 = fma(_200, _136 * _176, fma(_198, _118 * _154, _196 * (_124 * _158)));
    float _204 = fma(_200, _140 * _176, fma(_198, _120 * _154, _196 * (_126 * _158)));
    float _206 = fma(_200, _144 * _176, fma(_198, _122 * _154, _196 * (_128 * _158)));
    float _208 = inversesqrt(fma(_206, _206, fma(_204, _204, _202 * _202)));
    float _210 = (((fma(vec4(0).y, -vec4(0).z, _148) + vec4(0).y) * 0.0062500000931322574615478515625) * vec4(0).x) * 0.01745329238474369049072265625;
    float _212 = _204 * _208;
    float _214 = _202 * _208;
    float _216 = _206 * _208;
    float _218 = clamp(fma(_194, -_216, fma(_192, -_214, _190 * (-_212))), 0.0, 1.0);
    float _220 = fma(_216 * _218, 2.0, _194);
    float _222 = fma(_212 * _218, 2.0, _190);
    float _224 = fma(_214 * _218, 2.0, _192);
    float _226 = fma((-_220) + fma(_222, -sin(_210), cos(_210) * _220), vec4(0).z, _220);
    float _228 = _220 * sin(_210);
    float _230 = fma(_226, _226, _224 * _224);
    float _232 = fma(cos(_210), _222, _228);
    float _234 = fma((-_222) + _232, vec4(0).z, _222);
    bool _236 = sqrt(_230) > original_constants[1].y;
    float _238 = abs(_234) + (-0.0);
    float _240 = _200;
    float _242 = _232;
    float _244 = sqrt(_230);
    float _246 = _228;
    if (_236)
    {
        _240 = inversesqrt(_230);
    }
    if (!_236)
    {
        _242 = 0.0;
    }
    float _250 = _242;
    if (_236)
    {
        _244 = inversesqrt(_230);
    }
    if (!_236)
    {
        _246 = 0.0;
    }
    float _252 = float(_234 < 0.0);
    float _254 = _246;
    float _256 = _252;
    if (_236)
    {
        _250 = _224 * _240;
    }
    float _258 = _250;
    if (_236)
    {
        _254 = _224 * _244;
    }
    float _260 = _254;
    bool _262 = _226 > 0.0;
    float _264 = abs(_258) + (-0.0);
    float _266 = abs(_260) + (-0.0);
    float _268 = clamp(_160 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    float _270 = fma(_114.y, original_constants[0].z, 0.100000001490116119384765625);
    float _272 = float(_260 < 0.0);
    float _274 = fma(fma(fma(_238, original_constants[1].z, 0.074261002242565155029296875), _238, original_constants[1].w), _238, original_constants[2].x) * sqrt((-abs(_234)) + 1.0);
    float _278 = float(_258 < 0.0);
    float _280 = fma(fma(fma(_264, original_constants[1].z, 0.074261002242565155029296875), _264, original_constants[1].w), _264, original_constants[2].x) * sqrt((-abs(_258)) + 1.0);
    float _282 = fma(fma(fma(_266, original_constants[1].z, 0.074261002242565155029296875), _266, original_constants[1].w), _266, original_constants[2].x) * sqrt((-abs(_260)) + 1.0);
    float _284 = fma(_274 * _252, -2.0, _274);
    float _288 = fma((-_270) + room.feature_targets.z, clamp(_268 + (-0.0), 0.0, 1.0), _270);
    float _290 = fma(_278, original_constants[2].y, fma(_280 * _278, -2.0, _280));
    float _292 = fma(_272, original_constants[2].y, fma(_282 * _272, -2.0, _282));
    float _294 = _284;
    if (_262)
    {
        _294 = _290 * 0.15915493667125701904296875;
    }
    float _296 = _294;
    if (!_262)
    {
        _296 = _290 * (-0.15915493667125701904296875);
    }
    if (_262)
    {
        _256 = _292 * 0.15915493667125701904296875;
    }
    float _298 = _256;
    if (!_262)
    {
        _298 = _292 * (-0.15915493667125701904296875);
    }
    float _300 = fma(_252, original_constants[2].y, _284) * 0.3183098733425140380859375;
    vec3 _302 = texture(gradation, vec2(_178, material.palette.x)).xyz;
    vec3 _304 = textureLod(prior_probe, vec2(_296, _300), 4.0).xyz;
    float _306 = _304.x;
    float _308 = _304.y;
    float _310 = _304.z;
    vec3 _312 = textureLod(prior_probe, vec2(_298, _300), _288 * 3.0).xyz;
    float _314 = _312.x;
    float _316 = _312.y;
    float _318 = _312.z;
    float _329 = (-_190) + (-room.light_travel.y);
    float _331 = (-_192) + (-room.light_travel.x);
    float _353 = (-_194) + (-room.light_travel.z);
    float _355 = inversesqrt(fma(_353, _353, fma(_329, _329, _331 * _331)));
    float _357 = _329 * _355;
    float _359 = _331 * _355;
    float _361 = _353 * _355;
    float _370 = _268 * room.feature_targets.x;
    float _372 = clamp(min(_268, 0.5) + (-0.0), 0.0, 1.0);
    float _374 = (-_116) + 1.0;
    float _376 = fma(fma(_140, _176, -_212), _370, _212);
    float _378 = fma(fma(_136, _176, -_214), _370, _214);
    float _380 = clamp(min(_268, original_constants[1].x) + (-0.0), 0.0, 1.0);
    float _382 = 0.0;
    float _384 = fma(fma(_144, _176, -_216), _370, _216);
    float _386 = clamp(min(_268 * vec4(room.reflection_controls.z, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _388 = fma(_378, -room.light_travel.x, _376 * (-room.light_travel.y));
    float _390 = _288 * _288;
    float _392 = clamp(fma(_384, -room.light_travel.z, _388), 0.0, 1.0);
    float _394 = _390 * 0.5;
    float _396 = abs(fma(_384, -room.light_travel.z, _388)) + (-0.0);
    float _398 = clamp(max(_374, clamp(fma(_380, room.feature_targets.w, _382), 0.0, 1.0)) + (-0.0), 0.0, 1.0);
    float _400 = _390 * _390;
    float _402 = (-_218) + 1.0;
    float _404 = clamp(fma(_384, _361, fma(_378, _359, _376 * _357)), 0.0, 1.0) * clamp(fma(_384, _361, fma(_378, _359, _376 * _357)), 0.0, 1.0);
    float _406 = fma(_396, 0.5, _396 * 0.25) + 0.5;
    float _408 = (-clamp(fma(fma(_380, room.feature_targets.w, max(_374, _382)) + (-_398), vec4(material.reflection.w, 0, 0, 0).x, _398), 0.0, 1.0)) + 1.0;
    float _410 = (-clamp((-_116) + 1.0, 0.0, 1.0)) + 1.0;
    float _412 = _106 * material.palette.z;
    float _414 = exp2(log2(_402) * material.palette.y);
    float _416 = 0.0;
    float _418 = fma(_408 + (-_410), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).z, 1.0);
    float _420 = clamp(fma(fma(material.wet_edge.x + (-material.dry_edge.x), vec4(room.grass_controls.y, 1, 0, 0).x, material.dry_edge.x), _414, fma(_116, _302.x, _412)), 0.0, 1.0);
    float _422 = clamp(fma(fma((-material.dry_edge.y) + material.wet_edge.y, vec4(room.grass_controls.y, 1, 0, 0).x, material.dry_edge.y), _414, fma(_116, _302.y, _412)), 0.0, 1.0);
    float _424 = clamp(fma(fma((-material.dry_edge.z) + material.wet_edge.z, vec4(room.grass_controls.y, 1, 0, 0).x, material.dry_edge.z), _414, fma(_116, _302.z, _412)), 0.0, 1.0);
    float _426 = fma(_416, -_418, _418);
    float _428 = fma(fma(_420, _420, -_420), _386, _420);
    float _430 = fma(fma(_422, _422, -_422), _386, _422);
    float _432 = clamp((-_376) + (-0.0), 0.0, 1.0);
    float _434 = fma(_420 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _436 = fma(_422 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _438 = fma(fma(_424, _424, -_424), _386, _424);
    float _440 = _432 * ((-_306) + _76.x);
    float _442 = fma(_424 + (-vec4(0, 0, 0, material.reflection.x).w), vec4(material.reflection.y, 0, 0, 0).x, vec4(0, 0, 0, material.reflection.x).w);
    float _444 = _432 * ((-_308) + _76.y);
    float _446 = fma((-_434) + room.feature_targets.y, _372, _434);
    float _448 = exp2(log2((-clamp(fma(_361, -room.light_travel.z, fma(_359, -room.light_travel.x, _357 * (-room.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _450 = _432 * ((-_310) + _76.z);
    float _452 = fma(_440, -vec4(1, 0, 0, 0).x, _306 + _440);
    float _454 = _392 * ((_400 * (1.0 / ((fma(_404, _400, -_404) + 1.0) * (fma(_404, _400, -_404) + 1.0)))) * (((1.0 / (_394 + fma(_218, -_394, _218))) * 0.25) * (1.0 / (_394 + fma(_394, -_392, _392)))));
    float _456 = fma((-_436) + room.feature_targets.y, _372, _436);
    float _458 = fma((-_442) + room.feature_targets.y, _372, _442);
    float _460 = fma(_444, -vec4(1, 0, 0, 0).x, _308 + _444);
    float _462 = _116 * (_428 * _428);
    float _464 = _116 * (_430 * _430);
    float _466 = _116 * (_438 * _438);
    float _468 = fma(_450, -vec4(1, 0, 0, 0).x, _310 + _450);
    float _470 = clamp(_448 + fma(_446, -_448, _446), 0.0, 1.0);
    float _472 = clamp(_448 + fma(_456, -_448, _456), 0.0, 1.0);
    float _474 = fma(_468, original_constants[2].w, fma(_460, original_constants[2].z, _452 * 0.298911988735198974609375));
    float _476 = clamp(_448 + fma(_458, -_448, _458), 0.0, 1.0);
    float _478 = (_462 + fma(_462, -_410, _410)) * (_426 * room.light_rgb.x);
    float _480 = _478 * _392;
    float _482 = (_464 + fma(_464, -_410, _410)) * (_426 * room.light_rgb.y);
    float _484 = fma(_318, original_constants[2].w, fma(_316, original_constants[2].z, _314 * 0.298911988735198974609375));
    float _486 = (_466 + fma(_466, -_410, _410)) * (_426 * room.light_rgb.z);
    float _488 = _416 * fma(fma(fma(_406, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _406 * 0.699999988079071044921875), -vec4(1, 0, 0, 0).x, fma(fma(_406, original_constants[3].x, 0.85000002384185791015625), vec4(material.reflection.y, 0, 0, 0).x, _406 * 0.699999988079071044921875));
    float _490 = fma(_470, -_480, _480);
    float _492 = _486 * _392;
    float _494 = _482 * _392;
    float _496 = fma(_476, -_492, _492);
    float _498 = fma(_472, -_494, _494);
    float _500 = ((_470 * _478) * _454) * 0.3183098733425140380859375;
    float _502 = ((_472 * _482) * _454) * 0.3183098733425140380859375;
    float _504 = ((_476 * _486) * _454) * 0.3183098733425140380859375;
    float _518 = _490;
    float _520 = _498;
    float _522 = _496;
    float _524 = _502;
    float _526 = _500;
    float _528 = _504;
    float _672 = _518;
    float _674 = _520;
    float _676 = _522;
    float _678 = (_288 * 0.5) * _288;
    float _682 = exp2(log2(_402) * 5.0);
    float _686 = _462 + fma(_462, -_408, _408);
    float _688 = fma(_376, 0.5, 0.5);
    float _690 = _464 + fma(_464, -_408, _408);
    float _692 = _466 + fma(_466, -_408, _408);
    float _696 = fma((-room.hemisphere_bottom.x) + room.hemisphere_top.x, _688, room.hemisphere_bottom.x);
    float _698 = fma((-room.hemisphere_bottom.y) + room.hemisphere_top.y, _688, room.hemisphere_bottom.y);
    float _700 = fma((-room.hemisphere_bottom.z) + room.hemisphere_top.z, _688, room.hemisphere_bottom.z);
    float _702 = (1.0 / (_678 + fma(_218, -_678, _218))) * (1.0 / (_678 + fma(_218, -_678, _218)));
    float _3300 = 0.0;
    float _704 = _3300;
    float _706 = fma(clamp(fma(_676, original_constants[2].w, fma(_674, original_constants[2].z, _672 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(room.reflection_controls.x, 1, 1, 0).x, vec4(room.reflection_controls.x, 1, 1, 0).x);
    float _3457 = _430 * fma(fma(_690, fma(fma((fma(_460 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_456, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_456, -_698, _698)), _706, fma((fma(_460 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_456, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_456, -_698, _698))), _674), -vec4(material.reflection.y, 0, 0, 0).x, fma(_690, fma(fma((fma(_460 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_456, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_456, -_698, _698)), _706, fma((fma(_460 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_456, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_456, -_698, _698))), _674));
    float _712 = fma(_3457, original_constants[3].y, fma(fma(_218 * (clamp(_682 + fma(_456, -_682, _456), 0.0, 1.0) * _702), _218 * fma(fma(_316 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w, -_488, fma(_316 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w), _704 * vec4(0).y), _690, _524));
    float _3645 = _428 * fma(fma(_686, fma(fma((fma(_452 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_446, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_446, -_696, _696)), _706, fma((fma(_452 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_446, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_446, -_696, _696))), _672), -vec4(material.reflection.y, 0, 0, 0).x, fma(_686, fma(fma((fma(_452 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_446, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_446, -_696, _696)), _706, fma((fma(_452 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_446, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_446, -_696, _696))), _672));
    float _716 = fma(_3645, original_constants[3].y, fma(fma(_218 * (clamp(_682 + fma(_446, -_682, _446), 0.0, 1.0) * _702), _218 * fma(fma(_314 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w, -_488, fma(_314 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w), _704 * vec4(0).x), _686, _526));
    float _3810 = _438 * fma(fma(_692, fma(fma((fma(_468 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_458, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_458, -_700, _700)), _706, fma((fma(_468 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_458, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_458, -_700, _700))), _676), -vec4(material.reflection.y, 0, 0, 0).x, fma(_692, fma(fma((fma(_468 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_458, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_458, -_700, _700)), _706, fma((fma(_468 + (-_474), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _474) * room.probe_eye_gain.w) * fma(_458, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_458, -_700, _700))), _676));
    float _720 = fma(_3810, original_constants[3].y, fma(fma(_218 * (clamp(_682 + fma(_458, -_682, _458), 0.0, 1.0) * _702), _218 * fma(fma(_318 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w, -_488, fma(_318 + (-_484), vec4(room.grass_controls.z, 0, room.reflection_controls.y, 0).x, _484) * room.probe_eye_gain.w), _704 * vec4(0).z), _692, _528));
    float _722 = fma((-_712) + vec4(1).y, vec4(0).x, _712);
    float _724 = fma((-_716) + vec4(1).x, vec4(0).x, _716);
    float _726 = fma((-_720) + vec4(1).z, vec4(0).x, _720);
    color.x = _724 * vec4(room.reflection_controls.x, 1, 1, 0).z;
    color.y = _722 * vec4(room.reflection_controls.x, 1, 1, 0).z;
    color.z = _726 * vec4(room.reflection_controls.x, 1, 1, 0).z;
    color.w = vec4(1).x;
}
