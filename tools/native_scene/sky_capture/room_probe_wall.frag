#version 450

// Stock Park material equations with direct scene inputs. The pass gate requires
// neutral AO, disabled projected/depth shadowing, black vertex ground lighting,
// zero local-light radiance, zero fog/scatter and no optional rim contribution.
layout(set = 0, binding = 0) uniform sampler2D albedo_map;
layout(set = 0, binding = 1) uniform sampler2D normal_map;
layout(set = 0, binding = 2) uniform sampler2D mix_map;
layout(set = 0, binding = 3) uniform sampler2D prior_probe;
layout(set = 0, binding = 4, std140) uniform ProbeEnvironment {
    vec4 hemi_upper, hemi_lower, direct_radiance, light_travel;
    vec4 probe_controls, diffuse_controls, response_controls, atlas_rotation;
} env;
layout(set = 0, binding = 5, std140) uniform ProbeMaterial {
    vec4 material_response, fill_color, fill_and_alpha, cutout;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 world_tangent;
layout(location = 3) in vec3 world_bitangent;
layout(location = 4) in vec3 eye_to_vertex;
layout(location = 5) in vec3 world_position;
layout(location = 0) out vec4 color;

layout(location = 6) in vec4 vertex_color;

const vec4 original_constants[5] = vec4[] (
    vec4(-0.1111111119389534, 1.0, 0.8999999761581421, 0.3499999940395355),
    vec4(0.949999988079071, 1.0000000116860974e-07, -0.018729299306869507, -0.2121143937110901),
    vec4(1.5707287788391113, 3.1415927410125732, 0.5866109728813171, 0.11447799950838089),
    vec4(-0.699999988079071, 0.31830987334251404, -3.1415927410125732, 0.9523809552192688),
    vec4(-1.899999976158142, 0.050387609750032425, 0.0, 0.0)
);

void main()
{
    vec4 _52 = vec4(uv, 0, 0);
    vec4 _54 = vec4(world_tangent, 0);
    vec4 _56 = vec4(world_bitangent, 0);
    vec4 _60 = vec4(eye_to_vertex, 0);
    vec4 _62 = vec4(world_normal, 0);
    vec4 _64 = vec4(world_position, 0);
    vec4 _70 = vec4(0);
    vec4 _72 = vertex_color;
    vec4 _76 = vec4(0);
    bool _87 = 0.0 <= vec4(0, 0, 0, material.material_response.z).w;
    float _90 = _52.x;
    float _92 = _52.y;
    vec2 _96 = texture(normal_map, vec2(_90, _92)).xy;
    float _98 = _96.x;
    float _100 = _96.y;
    vec3 _104 = texture(mix_map, vec2(_90, _92)).xyz;
    float _106 = _104.x;
    float _108 = _104.y;
    float _110 = _54.x;
    float _112 = _56.x;
    float _114 = _54.y;
    float _116 = _56.y;
    float _118 = _54.z;
    float _120 = _56.z;
    float _128 = _60.x;
    float _130 = _62.x;
    float _132 = _60.y;
    float _134 = _62.y;
    float _136 = _60.z;
    float _138 = _62.z;
    float _140 = _64.z;
    float _144 = inversesqrt(fma(_118, _118, fma(_114, _114, _110 * _110)));
    float _148 = inversesqrt(fma(_120, _120, fma(_116, _116, _112 * _112)));
    float _162 = inversesqrt(fma(_136, _136, fma(_132, _132, _128 * _128)));
    float _164 = inversesqrt(fma(_138, _138, fma(_134, _134, _130 * _130)));
    float _166 = _128 * _162;
    float _168 = _132 * _162;
    float _170 = _136 * _162;
    float _172 = sqrt(clamp((-fma(_98, _98, _100 * _100)) + 1.0, 0.0, 1.0));
    float _174 = fma(_130 * _164, _172, fma(_98, _110 * _144, (_112 * _148) * _100));
    float _176 = fma(_134 * _164, _172, fma(_98, _114 * _144, (_116 * _148) * _100));
    float _178 = fma(_138 * _164, _172, fma(_98, _118 * _144, (_120 * _148) * _100));
    float _180 = (((fma(env.atlas_rotation.y, -env.atlas_rotation.z, _140) + env.atlas_rotation.y) * 0.0062500000931322574615478515625) * env.atlas_rotation.x) * 0.01745329238474369049072265625;
    float _182 = inversesqrt(fma(_178, _178, fma(_176, _176, _174 * _174)));
    float _184 = _176 * _182;
    float _186 = _174 * _182;
    float _188 = _178 * _182;
    float _190 = abs(_184) + (-0.0);
    float _192 = clamp(fma(_188, -_170, fma(_186, -_166, _184 * (-_168))), 0.0, 1.0);
    float _194 = _188 * _192;
    float _196 = fma(_194, 2.0, _170);
    float _198 = fma(_184 * _192, 2.0, _168);
    float _200 = _194;
    if (_87)
    {
        _200 = vec4(env.probe_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.material_response.z).w;
    }
    float _202 = _200;
    if (!_87)
    {
        _202 = vec4(env.probe_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.material_response.z).w);
    }
    float _204 = fma(_188, _188, _186 * _186);
    float _206 = fma(_186 * _192, 2.0, _166);
    float _208 = clamp(_202 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    float _210 = (-_196) + fma(_198, -sin(_180), cos(_180) * _196);
    float _212 = fma(_210, env.atlas_rotation.z, _196);
    bool _214 = sqrt(_204) > original_constants[1].y;
    float _216 = fma(_212, _212, _206 * _206);
    float _218 = _210;
    float _220 = sqrt(_204);
    float _222 = _206;
    if (_214)
    {
        _218 = inversesqrt(_204);
    }
    float _224 = _218;
    if (!_214)
    {
        _224 = 0.0;
    }
    float _226 = _224;
    float _228 = fma((-_198) + fma(cos(_180), _198, _196 * sin(_180)), env.atlas_rotation.z, _198);
    float _230 = abs(_228) + (-0.0);
    float _232 = _226;
    if (_214)
    {
        _232 = _186 * _226;
    }
    float _234 = _232;
    bool _236 = (-_188) > 0.0;
    bool _238 = sqrt(_216) > original_constants[1].y;
    float _240 = abs(_234) + (-0.0);
    if (_238)
    {
        _220 = inversesqrt(_216);
    }
    if (!_238)
    {
        _222 = 0.0;
    }
    float _242 = _222;
    float _244 = _242;
    if (_238)
    {
        _244 = _242 * _220;
    }
    float _246 = _244;
    bool _248 = _212 > 0.0;
    float _250 = float(_184 < 0.0);
    float _252 = abs(_246) + (-0.0);
    float _254 = fma(fma(fma(_240, original_constants[1].z, 0.074261002242565155029296875), _240, original_constants[1].w), _240, original_constants[2].x) * sqrt((-abs(_234)) + 1.0);
    float _256 = float(_234 < 0.0);
    float _260 = float(_228 < 0.0);
    float _262 = fma(fma(fma(_252, original_constants[1].z, 0.074261002242565155029296875), _252, original_constants[1].w), _252, original_constants[2].x) * sqrt((-abs(_246)) + 1.0);
    float _264 = float(_246 < 0.0);
    float _266 = fma(_104.z, original_constants[0].z, 0.100000001490116119384765625);
    float _268 = fma(fma(fma(_190, original_constants[1].z, 0.074261002242565155029296875), _190, original_constants[1].w), _190, original_constants[2].x) * sqrt((-abs(_184)) + 1.0);
    float _270 = fma(fma(fma(_230, original_constants[1].z, 0.074261002242565155029296875), _230, original_constants[1].w), _230, original_constants[2].x) * sqrt((-abs(_228)) + 1.0);
    float _274 = _250 * _268;
    float _276 = _260 * _270;
    float _278 = fma(_264, original_constants[2].y, fma(_264 * _262, -2.0, _262));
    float _280 = fma(_256, original_constants[2].y, fma(_256 * _254, -2.0, _254));
    float _282 = _274;
    float _284 = _276;
    if (_248)
    {
        _282 = _278 * 0.15915493667125701904296875;
    }
    float _286 = fma((-_266) + env.diffuse_controls.z, clamp(_208 + (-0.0), 0.0, 1.0), _266);
    float _288 = _282;
    if (!_248)
    {
        _288 = _278 * (-0.15915493667125701904296875);
    }
    if (_236)
    {
        _284 = _280 * 0.15915493667125701904296875;
    }
    float _294 = _284;
    if (!_236)
    {
        _294 = _280 * (-0.15915493667125701904296875);
    }
    vec3 _296 = textureLod(prior_probe, vec2(_294, fma(_250, original_constants[2].y, fma(_274, -2.0, _268)) * 0.3183098733425140380859375), 4.0).xyz;
    float _298 = _296.x;
    float _300 = _296.y;
    float _302 = _296.z;
    vec3 _304 = texture(albedo_map, vec2(_90, _92)).xyz;
    vec3 _306 = textureLod(prior_probe, vec2(_288, fma(_260, original_constants[2].y, fma(_276, -2.0, _270)) * 0.3183098733425140380859375), _286 * 3.0).xyz;
    float _308 = _306.x;
    float _310 = _306.y;
    float _312 = _306.z;
    float _316 = _208 * env.diffuse_controls.x;
    float _318 = (-_168) + (-env.light_travel.y);
    float _320 = (-_170) + (-env.light_travel.z);
    float _333 = (-_166) + (-env.light_travel.x);
    float _346 = inversesqrt(fma(_320, _320, fma(_318, _318, _333 * _333)));
    float _348 = _318 * _346;
    float _350 = _320 * _346;
    float _352 = _333 * _346;
    float _366 = fma(fma(_134, _164, -_184), _316, _184);
    float _368 = clamp((-_366) + (-0.0), 0.0, 1.0);
    float _370 = clamp(min(_208, 0.5) + (-0.0), 0.0, 1.0);
    float _372 = _368 * ((-_300) + _70.y);
    float _374 = fma(fma(_130, _164, -_186), _316, _186);
    float _376 = fma(fma(_138, _164, -_188), _316, _188);
    float _378 = _368 * ((-_298) + _70.x);
    float _380 = fma(_374, -env.light_travel.x, _366 * (-env.light_travel.y));
    float _382 = _286 * _286;
    float _384 = _368 * ((-_302) + _70.z);
    float _386 = _382 * _382;
    float _388 = _382 * 0.5;
    float _390 = _72.x;
    float _392 = clamp(fma(_376, _350, fma(_374, _352, _366 * _348)), 0.0, 1.0) * clamp(fma(_376, _350, fma(_374, _352, _366 * _348)), 0.0, 1.0);
    float _394 = fma(_378, -vec4(1, 0, 0, 0).x, _298 + _378);
    float _396 = abs(fma(_376, -env.light_travel.z, _380)) + (-0.0);
    float _398 = clamp(fma(_376, -env.light_travel.z, _380), 0.0, 1.0);
    float _400 = fma(_372, -vec4(1, 0, 0, 0).x, _300 + _372);
    float _402 = fma(_384, -vec4(1, 0, 0, 0).x, _302 + _384);
    float _404 = fma(_396, 0.5, _396 * 0.25) + 0.5;
    float _406 = fma(_402, original_constants[2].w, fma(_400, original_constants[2].z, _394 * 0.298911988735198974609375));
    float _408 = clamp(min(_208 * vec4(env.response_controls.x, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _410 = clamp(_304.x * _390, 0.0, 1.0);
    float _412 = clamp(_304.y * _72.y, 0.0, 1.0);
    float _414 = clamp(_304.z * _72.z, 0.0, 1.0);
    float _416 = fma(_106, _410 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _418 = fma(fma(_410, _410, -_410), _408, _410);
    float _420 = (-clamp((-_108) + 1.0, 0.0, 1.0)) + 1.0;
    float _422 = fma(fma(_412, _412, -_412), _408, _412);
    float _424 = fma(fma(_414, _414, -_414), _408, _414);
    float _426 = fma((-_416) + env.diffuse_controls.y, _370, _416);
    float _428 = (-clamp(max((-_108) + 1.0, clamp(fma(clamp(min(_208, original_constants[1].x) + (-0.0), 0.0, 1.0), env.diffuse_controls.w, -vec4(1).x) + 1.0, 0.0, 1.0)) + (-0.0), 0.0, 1.0)) + 1.0;
    float _430 = exp2(log2((-clamp(fma(_350, -env.light_travel.z, fma(_352, -env.light_travel.x, _348 * (-env.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _432 = fma(_106, _412 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _434 = _108 * (_418 * _418);
    float _436 = 0.0;
    float _438 = _108 * (_422 * _422);
    float _440 = _398 * ((((1.0 / (_388 + fma(_192, -_388, _192))) * 0.25) * (1.0 / (_388 + fma(_388, -_398, _398)))) * (_386 * (1.0 / ((fma(_392, _386, -_392) + 1.0) * (fma(_392, _386, -_392) + 1.0)))));
    float _442 = fma(_428 + (-_420), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).z, 1.0);
    float _444 = fma(_106, _414 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _446 = _108 * (_424 * _424);
    float _448 = fma((-_432) + env.diffuse_controls.y, _370, _432);
    float _450 = fma(_436, -_442, _442);
    float _452 = fma((-_444) + env.diffuse_controls.y, _370, _444);
    float _454 = (_434 + fma(_420, -_434, _420)) * (_450 * env.direct_radiance.x);
    float _456 = (_438 + fma(_420, -_438, _420)) * (_450 * env.direct_radiance.y);
    float _458 = _454 * _398;
    float _460 = _456 * _398;
    float _462 = (_446 + fma(_420, -_446, _420)) * (_450 * env.direct_radiance.z);
    float _464 = fma(_312, original_constants[2].w, fma(_310, original_constants[2].z, _308 * 0.298911988735198974609375));
    float _466 = _390 * clamp(_430 + fma(_448, -_430, _448), 0.0, 1.0);
    float _468 = _390 * clamp(_430 + fma(_426, -_430, _426), 0.0, 1.0);
    float _470 = _436 * fma(fma(_106, fma(_404, original_constants[3].x, 0.85000002384185791015625), _404 * 0.699999988079071044921875), -vec4(1, 0, 0, 0).x, fma(_106, fma(_404, original_constants[3].x, 0.85000002384185791015625), _404 * 0.699999988079071044921875));
    float _472 = _390 * clamp(_430 + fma(_452, -_430, _452), 0.0, 1.0);
    float _474 = _462 * _398;
    float _476 = fma(_466, -_460, _460);
    float _478 = fma(_468, -_458, _458);
    float _480 = fma(_472, -_474, _474);
    float _482 = ((_466 * _456) * _440) * 0.3183098733425140380859375;
    float _484 = ((_468 * _454) * _440) * 0.3183098733425140380859375;
    float _486 = ((_472 * _462) * _440) * 0.3183098733425140380859375;
    float _500 = _478;
    float _502 = _476;
    float _504 = _480;
    float _506 = _484;
    float _508 = _482;
    float _510 = _486;
    float _648 = _500;
    float _650 = _502;
    float _652 = _504;
    float _654 = (_286 * 0.5) * _286;
    float _658 = (1.0 / (_654 + fma(_192, -_654, _192))) * (1.0 / (_654 + fma(_192, -_654, _192)));
    float _660 = (-_192) + 1.0;
    float _662 = exp2(log2(_660) * 5.0);
    float _666 = 0.0;
    float _668 = 0.0;
    float _670 = fma(_366, 0.5, 0.5);
    float _672 = fma(clamp(fma(_652, original_constants[2].w, fma(_650, original_constants[2].z, _648 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(0, 1, env.probe_controls.z, 0).x, vec4(0, 1, env.probe_controls.z, 0).x);
    float _674 = _438 + fma(_428, -_438, _428);
    float _676 = _434 + fma(_428, -_434, _428);
    float _3221 = 0.0;
    float _678 = _390 * _3221;
    float _680 = _446 + fma(_428, -_446, _428);
    float _3323 = fma(_676, fma(fma((fma(_394 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_426, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.x) + env.hemi_upper.x, _670, env.hemi_lower.x), -(_390 * _426), fma((-env.hemi_lower.x) + env.hemi_upper.x, _670, env.hemi_lower.x))), _672, fma((fma(_394 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_426, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.x) + env.hemi_upper.x, _670, env.hemi_lower.x), -(_390 * _426), fma((-env.hemi_lower.x) + env.hemi_upper.x, _670, env.hemi_lower.x)))), _648);
    float _682 = _3323;
    float _3416 = fma(_674, fma(fma((fma(_400 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_448, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.y) + env.hemi_upper.y, _670, env.hemi_lower.y), -(_390 * _448), fma((-env.hemi_lower.y) + env.hemi_upper.y, _670, env.hemi_lower.y))), _672, fma((fma(_400 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_448, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.y) + env.hemi_upper.y, _670, env.hemi_lower.y), -(_390 * _448), fma((-env.hemi_lower.y) + env.hemi_upper.y, _670, env.hemi_lower.y)))), _650);
    float _684 = _3416;
    float _3509 = fma(_680, fma(fma((fma(_402 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_452, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.z) + env.hemi_upper.z, _670, env.hemi_lower.z), -(_390 * _452), fma((-env.hemi_lower.z) + env.hemi_upper.z, _670, env.hemi_lower.z))), _672, fma((fma(_402 + (-_406), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _406) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_452, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(fma((-env.hemi_lower.z) + env.hemi_upper.z, _670, env.hemi_lower.z), -(_390 * _452), fma((-env.hemi_lower.z) + env.hemi_upper.z, _670, env.hemi_lower.z)))), _652);
    float _686 = _3509;
    float _688 = _76.w;
    float _690 = 0.0;
    float _692 = fma(_418 * fma(_106, -_682, _682), original_constants[3].y, fma(_676, fma(_192 * (_658 * (_390 * clamp(_662 + fma(_426, -_662, _426), 0.0, 1.0))), _192 * fma(fma(_308 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w, -_470, fma(_308 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w), _678 * vec4(0).x), _506));
    float _694 = 1.0 / vec4(0, 1, 0, 0).y;
    float _696 = fma(_422 * fma(_106, -_684, _684), original_constants[3].y, fma(_674, fma(_192 * (_658 * (_390 * clamp(_662 + fma(_448, -_662, _448), 0.0, 1.0))), _192 * fma(fma(_310 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w, -_470, fma(_310 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w), _678 * vec4(0).y), _508));
    float _698 = fma(_424 * fma(_106, -_686, _686), original_constants[3].y, fma(_680, fma(_192 * (_658 * (_390 * clamp(_662 + fma(_452, -_662, _452), 0.0, 1.0))), _192 * fma(fma(_312 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w, -_470, fma(_312 + (-_464), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _464) * vec4(0, 0, 0, env.probe_controls.x).w), _678 * vec4(0).z), _510));
    float _700 = fma((-_692) + material.fill_color.x, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _692);
    float _702 = fma((-_696) + material.fill_color.y, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _696);
    float _704 = fma((-_698) + material.fill_color.z, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _698);
    float _706 = clamp(fma(_668, original_constants[2].w, fma(_666, original_constants[2].z, _690 * 0.298911988735198974609375)), 0.0, 1.0);
    color.x = fma(_690 * _694, _706, fma((-_700) + _76.x, _688, _700)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.y = fma(_666 * _694, _706, fma((-_702) + _76.y, _688, _702)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.z = fma(_668 * _694, _706, fma((-_704) + _76.z, _688, _704)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.w = vec4(material.fill_and_alpha.y, 0, 0, 0).x;
}
