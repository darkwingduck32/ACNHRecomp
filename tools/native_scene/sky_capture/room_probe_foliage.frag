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

layout(set = 0, binding = 6) uniform sampler2D opacity_map;

const vec4 original_constants[5] = vec4[] (
    vec4(1.0, -0.1111111119389534, 0.8999999761581421, 0.3499999940395355),
    vec4(0.949999988079071, 1.0000000116860974e-07, -0.018729299306869507, -0.2121143937110901),
    vec4(1.5707287788391113, 3.1415927410125732, 0.5866109728813171, 0.11447799950838089),
    vec4(-0.699999988079071, 0.31830987334251404, -3.1415927410125732, 0.9523809552192688),
    vec4(-1.899999976158142, 0.050387609750032425, 0.0, 0.0)
);

void main()
{
    vec4 _52 = vec4(uv, 0, 0);
    vec4 _54 = vec4(world_tangent, 0);
    vec4 _60 = vec4(world_normal, 0);
    vec4 _62 = vec4(world_bitangent, 0);
    vec4 _64 = vec4(eye_to_vertex, 0);
    vec4 _66 = vec4(world_position, 0);
    vec4 _74 = vec4(0);
    vec4 _76 = vec4(0);
    float _88 = _52.x;
    float _90 = _52.y;
    vec2 _94 = texture(normal_map, vec2(_88, _90)).xy;
    float _96 = _94.x;
    float _98 = _94.y;
    float _100 = texture(opacity_map, vec2(_88, _90)).x;
    vec2 _102 = texture(mix_map, vec2(_88, _90)).xy;
    float _104 = _102.y;
    vec3 _108 = texture(albedo_map, vec2(_88, _90)).xyz;
    float _110 = _108.x;
    float _112 = _108.y;
    float _114 = _108.z;
    float _116 = _54.x;
    float _118 = _54.y;
    float _120 = _60.x;
    float _122 = _62.x;
    float _124 = _54.z;
    float _126 = _60.y;
    float _128 = _64.x;
    float _130 = _62.y;
    float _132 = _64.y;
    float _134 = _62.z;
    float _136 = _64.z;
    float _138 = _60.z;
    float _140 = _66.z;
    float _142 = inversesqrt(fma(_124, _124, fma(_118, _118, _116 * _116)));
    float _144 = inversesqrt(fma(_138, _138, fma(_126, _126, _120 * _120)));
    bool _147 = floatBitsToInt(fma(float(gl_FrontFacing ? (-1) : 0), -2.0, -1.0)) <= 0;
    float _149 = inversesqrt(fma(_134, _134, fma(_130, _130, _122 * _122)));
    float _151 = inversesqrt(fma(_136, _136, fma(_132, _132, _128 * _128)));
    float _153 = _120 * _144;
    float _155 = _126 * _144;
    float _157 = _138 * _144;
    float _159 = _153;
    float _161 = _155;
    float _163 = _157;
    if (_147)
    {
        _159 = (-_153) + (-0.0);
    }
    if (_147)
    {
        _161 = (-_155) + (-0.0);
    }
    if (_147)
    {
        _163 = (-_157) + (-0.0);
    }
    float _165 = _128 * _151;
    float _167 = _132 * _151;
    float _169 = _136 * _151;
    float _171 = sqrt(clamp((-fma(_96, _96, _98 * _98)) + 1.0, 0.0, 1.0));
    float _173 = fma(_171, _159, fma(_116 * _142, _96, (_122 * _149) * _98));
    float _175 = fma(_171, _161, fma(_118 * _142, _96, (_130 * _149) * _98));
    float _177 = fma(_171, _163, fma(_124 * _142, _96, (_134 * _149) * _98));
    float _179 = inversesqrt(fma(_177, _177, fma(_175, _175, _173 * _173)));
    float _181 = _175 * _179;
    float _183 = _173 * _179;
    float _185 = _177 * _179;
    float _187 = (((fma(env.atlas_rotation.y, -env.atlas_rotation.z, _140) + env.atlas_rotation.y) * 0.0062500000931322574615478515625) * env.atlas_rotation.x) * 0.01745329238474369049072265625;
    float _189 = clamp(fma(_169, -_185, fma(_165, -_183, _167 * (-_181))), 0.0, 1.0);
    float _191 = _171;
    if (clamp(_100 + (-0.0), 0.0, 1.0) < vec4(0, 0, material.cutout.xy).w)
    {
        discard;
    }
    float _193 = fma(_185 * _189, 2.0, _169);
    float _195 = fma(_181 * _189, 2.0, _167);
    float _197 = _100 * (vec4(material.fill_and_alpha.y, 0, 0, 0).x * vec4(0, 0, material.cutout.xy).z);
    float _199 = fma(_183 * _189, 2.0, _165);
    float _201 = sin(_187);
    float _203 = cos(_187);
    float _205 = _199;
    if (_197 <= 0.0)
    {
        discard;
    }
    float _207 = fma((-_193) + fma(_195, -sin(_187), cos(_187) * _193), env.atlas_rotation.z, _193);
    float _209 = fma(_207, _207, _199 * _199);
    float _211 = fma(_102.x, original_constants[0].z, 0.100000001490116119384765625);
    float _213 = fma((-_195) + fma(cos(_187), _195, _193 * sin(_187)), env.atlas_rotation.z, _195);
    bool _215 = sqrt(_209) > original_constants[1].y;
    bool _217 = sqrt(_209) > original_constants[1].y;
    float _219 = abs(_213) + (-0.0);
    if (_215)
    {
        _201 = inversesqrt(_209);
    }
    if (!_215)
    {
        _191 = 0.0;
    }
    float _221 = _191;
    if (_217)
    {
        _203 = inversesqrt(_209);
    }
    if (_215)
    {
        _221 = _199 * _201;
    }
    float _225 = _221;
    if (!_217)
    {
        _205 = 0.0;
    }
    float _227 = _205;
    float _229 = _227;
    if (_217)
    {
        _229 = _227 * _203;
    }
    float _231 = _229;
    bool _233 = 0.0 <= vec4(0, 0, 0, material.material_response.z).w;
    float _237 = abs(_225) + (-0.0);
    float _239 = abs(_231) + (-0.0);
    float _241 = fma(fma(fma(_219, original_constants[1].z, 0.074261002242565155029296875), _219, original_constants[1].w), _219, original_constants[2].x) * sqrt((-abs(_213)) + 1.0);
    float _243 = float(_231 < 0.0);
    float _245 = 0.0;
    if (_233)
    {
        _245 = vec4(env.probe_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.material_response.z).w;
    }
    float _247 = _245;
    if (!_233)
    {
        _247 = vec4(env.probe_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.material_response.z).w);
    }
    bool _249 = _207 > 0.0;
    float _255 = float(_213 < 0.0);
    float _257 = fma(fma(fma(_237, original_constants[1].z, 0.074261002242565155029296875), _237, original_constants[1].w), _237, original_constants[2].x) * sqrt((-abs(_225)) + 1.0);
    float _259 = clamp(_247 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    float _261 = float(_225 < 0.0);
    float _263 = fma(fma(fma(_239, original_constants[1].z, 0.074261002242565155029296875), _239, original_constants[1].w), _239, original_constants[2].x) * sqrt((-abs(_231)) + 1.0);
    float _267 = (-_211) + env.diffuse_controls.z;
    float _269 = fma(_267, clamp(_259 + (-0.0), 0.0, 1.0), _211);
    float _273 = fma(_261, original_constants[2].y, fma(_261 * _257, -2.0, _257));
    float _275 = fma(_243, original_constants[2].y, fma(_243 * _263, -2.0, _263));
    float _287 = _261;
    float _289 = _267;
    if (_249)
    {
        _287 = _275 * 0.15915493667125701904296875;
    }
    float _293 = _287;
    if (!_249)
    {
        _293 = _275 * (-0.15915493667125701904296875);
    }
    if (_249)
    {
        _289 = _273 * 0.15915493667125701904296875;
    }
    float _297 = _289;
    if (!_249)
    {
        _297 = _273 * (-0.15915493667125701904296875);
    }
    float _301 = fma(_255, original_constants[2].y, fma(_255 * _241, -2.0, _241)) * 0.3183098733425140380859375;
    vec3 _303 = textureLod(prior_probe, vec2(_293, _301), 4.0).xyz;
    float _305 = _303.x;
    float _307 = _303.y;
    float _309 = _303.z;
    vec3 _311 = textureLod(prior_probe, vec2(_297, _301), _269 * 3.0).xyz;
    float _313 = _311.x;
    float _315 = _311.y;
    float _317 = _311.z;
    float _321 = (-_167) + (-env.light_travel.y);
    float _323 = (-_169) + (-env.light_travel.z);
    float _325 = fma(_110 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(material.cutout.z, 0, 0, 0).x, vec4(0, 0, 0, material.material_response.x).w);
    float _329 = (-_165) + (-env.light_travel.x);
    float _336 = fma(_114 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(material.cutout.z, 0, 0, 0).x, vec4(0, 0, 0, material.material_response.x).w);
    float _340 = inversesqrt(fma(_323, _323, fma(_321, _321, _329 * _329)));
    float _348 = _259 * env.diffuse_controls.x;
    float _350 = fma(_112 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(material.cutout.z, 0, 0, 0).x, vec4(0, 0, 0, material.material_response.x).w);
    float _352 = fma(fma(_126, _144, -_181), _348, _181);
    float _354 = fma(fma(_120, _144, -_183), _348, _183);
    float _356 = fma(fma(_138, _144, -_185), _348, _185);
    float _358 = _329 * _340;
    float _360 = _321 * _340;
    float _362 = _323 * _340;
    float _364 = clamp(min(_259, 0.5) + (-0.0), 0.0, 1.0);
    float _366 = (-_104) + 1.0;
    float _368 = fma((-_325) + env.diffuse_controls.y, _364, _325);
    float _370 = fma((-_350) + env.diffuse_controls.y, _364, _350);
    float _372 = clamp(min(_259 * vec4(env.response_controls.x, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _374 = fma((-_336) + env.diffuse_controls.y, _364, _336);
    float _376 = fma(fma(_110, _110, -_110), _372, _110);
    float _378 = fma(fma(_112, _112, -_112), _372, _112);
    float _380 = clamp(min(_259, original_constants[1].x) + (-0.0), 0.0, 1.0) * env.diffuse_controls.w;
    float _382 = fma(fma(_114, _114, -_114), _372, _114);
    float _384 = _269 * _269;
    float _386 = _384 * _384;
    float _388 = clamp(fma(_356, _362, fma(_354, _358, _352 * _360)), 0.0, 1.0) * clamp(fma(_356, _362, fma(_354, _358, _352 * _360)), 0.0, 1.0);
    float _390 = fma(_356, -env.light_travel.z, fma(_354, -env.light_travel.x, _352 * (-env.light_travel.y)));
    float _392 = _384 * 0.5;
    float _394 = clamp(_390 + (-0.0), 0.0, 1.0);
    float _396 = abs(_390) + (-0.0);
    float _398 = clamp(max(_380, _366) + (-0.0), 0.0, 1.0);
    float _400 = fma(_352, 0.5, 0.5);
    float _404 = fma(_400, (-env.hemi_lower.y) + env.hemi_upper.y, env.hemi_lower.y);
    float _406 = fma(_400, (-env.hemi_lower.z) + env.hemi_upper.z, env.hemi_lower.z);
    float _408 = fma(_400, (-env.hemi_lower.x) + env.hemi_upper.x, env.hemi_lower.x);
    float _410 = fma(_396, 0.5, _396 * 0.25) + 0.5;
    float _412 = (-clamp((-_104) + 1.0, 0.0, 1.0)) + 1.0;
    float _416 = _104 * (_378 * _378);
    float _418 = _104 * (_382 * _382);
    float _420 = 1.0 / vec4(0, material.cutout.w, 0, 0).y;
    float _422 = (-clamp(fma((_380 + max(0.0, _366)) + (-_398), vec4(material.material_response.w, 0, 0, 0).x, _398), 0.0, 1.0)) + 1.0;
    float _424 = (-_189) + 1.0;
    float _426 = _394 * ((_386 * (1.0 / ((fma(_386, _388, -_388) + 1.0) * (fma(_386, _388, -_388) + 1.0)))) * (((1.0 / (_392 + fma(_189, -_392, _189))) * 0.25) * (1.0 / (_392 + fma(_392, -_394, _394)))));
    float _428 = fma(_422 + (-_412), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).z, 1.0);
    float _430 = _104 * (_376 * _376);
    float _432 = exp2(log2((-clamp(fma(_362, -env.light_travel.z, fma(_358, -env.light_travel.x, _360 * (-env.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _441 = 0.0;
    float _443 = fma(_441, -_428, _428);
    float _445 = _441 * fma(fma(fma(_410, original_constants[3].x, 0.85000002384185791015625), vec4(material.cutout.z, 0, 0, 0).x, _410 * 0.699999988079071044921875), -vec4(1, 0, 0, 0).x, fma(fma(_410, original_constants[3].x, 0.85000002384185791015625), vec4(material.cutout.z, 0, 0, 0).x, _410 * 0.699999988079071044921875));
    float _447 = (max(0.0, (_390 + 0.300000011920928955078125) * 0.769230782985687255859375) * max(0.0, (_390 + 0.300000011920928955078125) * 0.769230782985687255859375)) * 1.10253584384918212890625;
    float _449 = clamp(_432 + fma(_368, -_432, _368), 0.0, 1.0);
    float _451 = (_430 + fma(_430, -_412, _412)) * ((_420 * env.direct_radiance.x) * _443);
    float _453 = (_416 + fma(_416, -_412, _412)) * ((_420 * env.direct_radiance.y) * _443);
    float _455 = clamp(_432 + fma(_370, -_432, _370), 0.0, 1.0);
    float _457 = (_418 + fma(_418, -_412, _412)) * ((_420 * env.direct_radiance.z) * _443);
    float _459 = fma(_449, -_447, _447) * _451;
    float _461 = clamp(_432 + fma(_374, -_432, _374), 0.0, 1.0);
    float _463 = clamp((-_352) + (-0.0), 0.0, 1.0);
    float _465 = fma(_455, -_447, _447) * _453;
    float _467 = _463 * ((-_305) + _74.x);
    float _469 = _463 * ((-_309) + _74.z);
    float _471 = _463 * ((-_307) + _74.y);
    float _473 = fma(_461, -_447, _447) * _457;
    float _475 = fma(_467, -vec4(1, 0, 0, 0).x, _305 + _467);
    float _477 = exp2(log2(_424) * 5.0);
    float _479 = fma(_471, -vec4(1, 0, 0, 0).x, _307 + _471);
    float _481 = fma(_317, original_constants[2].w, fma(_315, original_constants[2].z, _313 * 0.298911988735198974609375));
    float _483 = _418 + fma(_418, -_422, _422);
    float _485 = ((_449 * _451) * _426) * 0.3183098733425140380859375;
    float _487 = fma(_469, -vec4(1, 0, 0, 0).x, _309 + _469);
    float _489 = _430 + fma(_430, -_422, _422);
    float _491 = _416 + fma(_416, -_422, _422);
    float _493 = fma(_487, original_constants[2].w, fma(_479, original_constants[2].z, _475 * 0.298911988735198974609375));
    float _495 = ((_455 * _453) * _426) * 0.3183098733425140380859375;
    float _497 = ((_461 * _457) * _426) * 0.3183098733425140380859375;
    float _511 = _459;
    float _513 = _465;
    float _515 = _473;
    float _517 = _485;
    float _519 = _495;
    float _521 = _497;
    float _665 = _511;
    float _667 = _513;
    float _669 = _515;
    float _671 = (_269 * 0.5) * _269;
    float _673 = _76.w;
    float _675 = 1.0 / vec4(0, 1, 0, 0).y;
    float _677 = (1.0 / (_671 + fma(_189, -_671, _189))) * (1.0 / (_671 + fma(_189, -_671, _189)));
    float _3172 = 0.0;
    float _681 = _3172;
    float _689 = fma(clamp(fma(_669, original_constants[2].w, fma(_667, original_constants[2].z, _665 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(0, 1, env.probe_controls.z, 0).x, vec4(0, 1, env.probe_controls.z, 0).x);
    float _693 = _489 * fma(fma((fma(_475 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_368, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_368, -_408, _408)), _689, fma((fma(_475 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_368, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_368, -_408, _408)));
    float _695 = _491 * fma(fma((fma(_479 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_370, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_370, -_404, _404)), _689, fma((fma(_479 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_370, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_370, -_404, _404)));
    float _697 = _483 * fma(fma((fma(_487 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_374, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_374, -_406, _406)), _689, fma((fma(_487 + (-_493), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _493) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_374, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_374, -_406, _406)));
    float _699 = 0.0;
    float _701 = 0.0;
    float _703 = 0.0;
    float _705 = fma(_376 * fma(fma(_376 * _693, vec4(0, material.cutout.w, 0, 0).y, _693) + _665, -vec4(material.cutout.z, 0, 0, 0).x, fma(_376 * _693, vec4(0, material.cutout.w, 0, 0).y, _693) + _665), original_constants[3].y, fma(_489, fma(_189 * fma(fma(_313 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w, -_445, fma(_313 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w), _189 * (clamp(_477 + fma(_368, -_477, _368), 0.0, 1.0) * _677), _681 * vec4(0).x), _517));
    float _707 = fma(_378 * fma(fma(_378 * _695, vec4(0, material.cutout.w, 0, 0).y, _695) + _667, -vec4(material.cutout.z, 0, 0, 0).x, fma(_378 * _695, vec4(0, material.cutout.w, 0, 0).y, _695) + _667), original_constants[3].y, fma(_491, fma(_189 * fma(fma(_315 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w, -_445, fma(_315 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w), _189 * (clamp(_477 + fma(_370, -_477, _370), 0.0, 1.0) * _677), _681 * vec4(0).y), _519));
    float _709 = fma(_382 * fma(fma(_382 * _697, vec4(0, material.cutout.w, 0, 0).y, _697) + _669, -vec4(material.cutout.z, 0, 0, 0).x, fma(_382 * _697, vec4(0, material.cutout.w, 0, 0).y, _697) + _669), original_constants[3].y, fma(_483, fma(_189 * fma(fma(_317 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w, -_445, fma(_317 + (-_481), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _481) * vec4(0, 0, 0, env.probe_controls.x).w), _189 * (clamp(_477 + fma(_374, -_477, _374), 0.0, 1.0) * _677), _681 * vec4(0).z), _521));
    float _711 = fma((-_705) + material.fill_color.x, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _705);
    float _713 = fma((-_707) + material.fill_color.y, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _707);
    float _715 = fma((-_709) + material.fill_color.z, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _709);
    float _717 = clamp(fma(_703, original_constants[2].w, fma(_701, original_constants[2].z, _699 * 0.298911988735198974609375)), 0.0, 1.0);
    color.x = fma(_699 * _675, _717, fma((-_711) + _76.x, _673, _711)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.y = fma(_701 * _675, _717, fma((-_713) + _76.y, _673, _713)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.z = fma(_703 * _675, _717, fma((-_715) + _76.z, _673, _715)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.w = _197;
}
