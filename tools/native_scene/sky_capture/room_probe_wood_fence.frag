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
    vec4 material_response, fill_color, fill_and_alpha;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 world_tangent;
layout(location = 3) in vec3 world_bitangent;
layout(location = 4) in vec3 eye_to_vertex;
layout(location = 5) in vec3 world_position;
layout(location = 0) out vec4 color;

layout(location = 6) in vec2 secondary_uv;

const vec4 original_constants[5] = vec4[] (
    vec4(-0.1111111119389534, 1.0, 0.8999999761581421, 0.3499999940395355),
    vec4(0.949999988079071, 1.0000000116860974e-07, -0.018729299306869507, -0.2121143937110901),
    vec4(1.5707287788391113, 3.1415927410125732, 0.5866109728813171, 0.11447799950838089),
    vec4(-0.699999988079071, 0.31830987334251404, -3.1415927410125732, 0.9523809552192688),
    vec4(-1.899999976158142, 0.050387609750032425, 0.0, 0.0)
);

uint _34[16];

void main()
{
    vec4 _59 = vec4(uv, 0, 0);
    vec4 _61 = vec4(world_bitangent, 0);
    vec4 _63 = vec4(world_tangent, 0);
    vec4 _67 = vec4(eye_to_vertex, 0);
    vec4 _69 = vec4(world_normal, 0);
    vec4 _71 = vec4(world_position, 0);
    vec4 _77 = vec4(secondary_uv, 0, 0);
    vec4 _79 = vec4(0);
    vec4 _81 = vec4(0);
    bool _94 = 0.0 <= vec4(0, 0, 0, material.material_response.z).w;
    float _97 = _59.x;
    float _99 = _59.y;
    vec2 _103 = texture(normal_map, vec2(_97, _99)).xy;
    float _105 = _103.x;
    float _107 = _103.y;
    vec2 _109 = texture(mix_map, vec2(_97, _99)).xz;
    float _111 = _109.x;
    float _113 = _61.x;
    float _115 = _63.x;
    float _117 = _61.y;
    float _119 = _63.y;
    float _121 = _61.z;
    float _123 = _63.z;
    float _127 = _67.x;
    float _131 = _69.x;
    float _133 = _67.y;
    float _137 = _69.y;
    float _139 = _69.z;
    float _141 = _67.z;
    float _143 = _71.z;
    float _147 = inversesqrt(fma(_121, _121, fma(_117, _117, _113 * _113)));
    float _151 = inversesqrt(fma(_123, _123, fma(_119, _119, _115 * _115)));
    float _157 = _117 * _147;
    float _167 = inversesqrt(fma(_141, _141, fma(_133, _133, _127 * _127)));
    float _169 = inversesqrt(fma(_139, _139, fma(_137, _137, _131 * _131)));
    float _171 = _133 * _167;
    float _173 = _127 * _167;
    float _175 = _141 * _167;
    float _177 = sqrt(clamp((-fma(_105, _105, _107 * _107)) + 1.0, 0.0, 1.0));
    float _179 = fma(_131 * _169, _177, fma(_115 * _151, _105, (_113 * _147) * _107));
    float _181 = fma(_137 * _169, _177, fma(_119 * _151, _105, _157 * _107));
    float _183 = fma(_139 * _169, _177, fma(_123 * _151, _105, (_121 * _147) * _107));
    float _185 = inversesqrt(fma(_183, _183, fma(_181, _181, _179 * _179)));
    float _187 = _181 * _185;
    float _189 = _179 * _185;
    float _191 = _183 * _185;
    float _193 = (((fma(env.atlas_rotation.y, -env.atlas_rotation.z, _143) + env.atlas_rotation.y) * 0.0062500000931322574615478515625) * env.atlas_rotation.x) * 0.01745329238474369049072265625;
    float _195 = abs(_187) + (-0.0);
    float _197 = clamp(fma(_191, -_175, fma(_189, -_173, _187 * (-_171))), 0.0, 1.0);
    float _199 = _185;
    float _201 = _157;
    if (_94)
    {
        _199 = vec4(env.probe_controls.w, 0, 0, 0).x * vec4(0, 0, 0, material.material_response.z).w;
    }
    float _203 = _199;
    if (!_94)
    {
        _203 = vec4(env.probe_controls.w, 0, 0, 0).x + (-vec4(0, 0, 0, material.material_response.z).w);
    }
    float _205 = fma(_191, _191, _189 * _189);
    float _207 = fma(_191 * _197, 2.0, _175);
    float _209 = fma(_187 * _197, 2.0, _171);
    float _211 = fma(_189 * _197, 2.0, _173);
    float _213 = clamp(_203 + (-0.0), 0.0, 1.0) * 0.60000002384185791015625;
    float _215 = fma(_109.y, original_constants[0].z, 0.100000001490116119384765625);
    bool _217 = sqrt(_205) > original_constants[1].y;
    float _219 = sqrt(_205);
    float _221 = _211;
    if (_217)
    {
        _219 = inversesqrt(_205);
    }
    float _223 = fma((-_207) + fma(_209, -sin(_193), _207 * cos(_193)), env.atlas_rotation.z, _207);
    float _225 = fma(_223, _223, _211 * _211);
    bool _227 = sqrt(_225) > original_constants[1].y;
    float _229 = sqrt(_225);
    if (_217)
    {
        _229 = _189 * _219;
    }
    float _231 = _229;
    if (!_217)
    {
        _231 = 0.0;
    }
    float _233 = _231;
    bool _235 = (-_191) > 0.0;
    if (_227)
    {
        _201 = inversesqrt(_225);
    }
    float _237 = abs(_233) + (-0.0);
    if (!_227)
    {
        _221 = 0.0;
    }
    float _239 = _221;
    float _241 = _239;
    if (_227)
    {
        _241 = _239 * _201;
    }
    float _243 = _241;
    bool _245 = _223 > 0.0;
    float _247 = abs(_243) + (-0.0);
    float _249 = fma((-_209) + fma(_209, cos(_193), _207 * sin(_193)), env.atlas_rotation.z, _209);
    float _251 = fma(fma(fma(_237, original_constants[1].z, 0.074261002242565155029296875), _237, original_constants[1].w), _237, original_constants[2].x) * sqrt((-abs(_233)) + 1.0);
    float _253 = abs(_249) + (-0.0);
    float _255 = float(_233 < 0.0);
    float _257 = float(_243 < 0.0);
    float _259 = float(_187 < 0.0);
    float _261 = float(_249 < 0.0);
    float _263 = fma(fma(fma(_247, original_constants[1].z, 0.074261002242565155029296875), _247, original_constants[1].w), _247, original_constants[2].x) * sqrt((-abs(_243)) + 1.0);
    float _265 = sqrt((-abs(_187)) + 1.0) * fma(fma(fma(_195, original_constants[1].z, 0.074261002242565155029296875), _195, original_constants[1].w), _195, original_constants[2].x);
    float _271 = sqrt((-abs(_249)) + 1.0) * fma(fma(fma(_253, original_constants[1].z, 0.074261002242565155029296875), _253, original_constants[1].w), _253, original_constants[2].x);
    float _273 = fma(_255, original_constants[2].y, fma(_251 * _255, -2.0, _251));
    float _275 = _271 * _261;
    float _277 = fma(_257, original_constants[2].y, fma(_263 * _257, -2.0, _263));
    float _279 = fma((-_215) + env.diffuse_controls.z, clamp(_213 + (-0.0), 0.0, 1.0), _215);
    float _281 = _265;
    float _283 = _275;
    if (_245)
    {
        _281 = _277 * 0.15915493667125701904296875;
    }
    float _285 = _281;
    if (!_245)
    {
        _285 = _277 * (-0.15915493667125701904296875);
    }
    if (_235)
    {
        _283 = _273 * 0.15915493667125701904296875;
    }
    float _287 = _283;
    if (!_235)
    {
        _287 = _273 * (-0.15915493667125701904296875);
    }
    vec3 _291 = textureLod(prior_probe, vec2(_287, fma(_259, original_constants[2].y, fma(_265 * _259, -2.0, _265)) * 0.3183098733425140380859375), 4.0).xyz;
    float _293 = _291.x;
    float _295 = _291.y;
    float _297 = _291.z;
    vec3 _299 = texture(albedo_map, vec2(_97, _99)).xyz;
    float _301 = _299.x;
    float _303 = _299.y;
    float _305 = _299.z;
    float _307 = texture(mix_map, vec2(_77.x, _77.y)).y;
    vec3 _309 = textureLod(prior_probe, vec2(_285, fma(_261, original_constants[2].y, fma(_275, -2.0, _271)) * 0.3183098733425140380859375), _279 * 3.0).xyz;
    float _311 = _309.x;
    float _313 = _309.y;
    float _315 = _309.z;
    float _319 = _213 * env.diffuse_controls.x;
    float _321 = clamp(min(_213 * vec4(env.response_controls.x, 0, 0, 0).x, original_constants[0].w) + (-0.0), 0.0, 1.0);
    float _334 = (-_173) + (-env.light_travel.x);
    float _338 = (-_171) + (-env.light_travel.y);
    float _348 = (-_175) + (-env.light_travel.z);
    float _350 = fma(fma(_131, _169, -_189), _319, _189);
    float _352 = fma(fma(_137, _169, -_187), _319, _187);
    float _356 = inversesqrt(fma(_348, _348, fma(_338, _338, _334 * _334)));
    float _358 = fma(fma(_139, _169, -_191), _319, _191);
    float _360 = _338 * _356;
    float _362 = _348 * _356;
    float _364 = _334 * _356;
    float _368 = (-_197) + 1.0;
    float _370 = fma(_352, 0.5, 0.5);
    float _372 = fma(_350, -env.light_travel.x, _352 * (-env.light_travel.y));
    _34[1] = floatBitsToUint(fma(_370, (-env.hemi_lower.x) + env.hemi_upper.x, env.hemi_lower.x));
    float _376 = clamp(fma(_358, -env.light_travel.z, _372), 0.0, 1.0);
    float _378 = clamp(min(_213, 0.5) + (-0.0), 0.0, 1.0);
    _34[0] = floatBitsToUint(fma(_370, (-env.hemi_lower.y) + env.hemi_upper.y, env.hemi_lower.y));
    float _380 = clamp((-_352) + (-0.0), 0.0, 1.0);
    float _382 = abs(fma(_358, -env.light_travel.z, _372)) + (-0.0);
    float _386 = fma(_370, (-env.hemi_lower.z) + env.hemi_upper.z, env.hemi_lower.z);
    float _388 = clamp(fma(_358, _362, fma(_350, _364, _352 * _360)), 0.0, 1.0) * clamp(fma(_358, _362, fma(_350, _364, _352 * _360)), 0.0, 1.0);
    float _390 = _380 * ((-_293) + _79.x);
    float _392 = _380 * ((-_295) + _79.y);
    float _394 = _279 * _279;
    float _396 = _380 * ((-_297) + _79.z);
    float _398 = _394 * 0.5;
    float _400 = _394 * _394;
    float _402 = fma(_390, -vec4(1, 0, 0, 0).x, _293 + _390);
    float _404 = fma(_392, -vec4(1, 0, 0, 0).x, _295 + _392);
    float _406 = fma(_382, 0.5, _382 * 0.25) + 0.5;
    float _408 = fma(_396, -vec4(1, 0, 0, 0).x, _297 + _396);
    float _410 = fma(_408, original_constants[2].w, fma(_404, original_constants[2].z, _402 * 0.298911988735198974609375));
    float _412 = fma(_111, _301 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _414 = fma(fma(_301, _301, -_301), _321, _301);
    float _416 = (-clamp((-_307) + 1.0, 0.0, 1.0)) + 1.0;
    float _418 = (-clamp(max((-_307) + 1.0, clamp(fma(clamp(min(_213, original_constants[1].x) + (-0.0), 0.0, 1.0), env.diffuse_controls.w, -vec4(1).x) + 1.0, 0.0, 1.0)) + (-0.0), 0.0, 1.0)) + 1.0;
    float _420 = fma(fma(_303, _303, -_303), _321, _303);
    float _422 = fma((-_412) + env.diffuse_controls.y, _378, _412);
    float _431 = fma(fma(_305, _305, -_305), _321, _305);
    float _433 = fma(_111, _303 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _435 = fma(_111, _305 + (-vec4(0, 0, 0, material.material_response.x).w), vec4(0, 0, 0, material.material_response.x).w);
    float _437 = _307 * (_414 * _414);
    float _439 = 0.0;
    float _441 = fma(_418 + (-_416), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).z, 1.0);
    float _443 = exp2(log2((-clamp(fma(_362, -env.light_travel.z, fma(_364, -env.light_travel.x, _360 * (-env.light_travel.y))), 0.0, 1.0)) + 1.0) * 5.0);
    float _445 = _307 * (_420 * _420);
    float _447 = _307 * (_431 * _431);
    float _449 = fma(_439, -_441, _441);
    float _451 = fma((-_433) + env.diffuse_controls.y, _378, _433);
    float _453 = fma((-_435) + env.diffuse_controls.y, _378, _435);
    float _455 = _439 * fma(fma(_111, fma(_406, original_constants[3].x, 0.85000002384185791015625), _406 * 0.699999988079071044921875), -vec4(1, 0, 0, 0).x, fma(_111, fma(_406, original_constants[3].x, 0.85000002384185791015625), _406 * 0.699999988079071044921875));
    float _457 = (_437 + fma(_437, -_416, _416)) * (_449 * env.direct_radiance.x);
    float _459 = (_445 + fma(_445, -_416, _416)) * (_449 * env.direct_radiance.y);
    float _461 = clamp(_443 + fma(_451, -_443, _451), 0.0, 1.0);
    float _463 = clamp(_443 + fma(_422, -_443, _422), 0.0, 1.0);
    float _465 = _376 * _457;
    float _467 = clamp(_443 + fma(_453, -_443, _453), 0.0, 1.0);
    float _469 = (_447 + fma(_447, -_416, _416)) * (_449 * env.direct_radiance.z);
    float _471 = fma(_315, original_constants[2].w, fma(_313, original_constants[2].z, _311 * 0.298911988735198974609375));
    float _473 = _376 * _459;
    float _475 = _376 * ((((1.0 / (_398 + fma(_197, -_398, _197))) * 0.25) * (1.0 / (_398 + fma(_398, -_376, _376)))) * (_400 * (1.0 / ((fma(_400, _388, -_388) + 1.0) * (fma(_400, _388, -_388) + 1.0)))));
    float _477 = fma(_463, -_465, _465);
    float _479 = _376 * _469;
    float _481 = fma(_461, -_473, _473);
    float _483 = fma(_467, -_479, _479);
    float _485 = (_475 * (_463 * _457)) * 0.3183098733425140380859375;
    float _487 = (_475 * (_461 * _459)) * 0.3183098733425140380859375;
    float _489 = (_475 * (_467 * _469)) * 0.3183098733425140380859375;
    float _503 = _477;
    float _505 = _481;
    float _507 = _483;
    float _509 = _485;
    float _511 = _487;
    float _513 = _489;
    float _657 = _503;
    float _659 = _505;
    float _661 = _507;
    float _663 = uintBitsToFloat(_34[1]);
    float _665 = uintBitsToFloat(_34[0]);
    float _667 = (_279 * 0.5) * _279;
    float _3130 = 0.0;
    float _671 = _3130;
    float _673 = exp2(log2(_368) * 5.0);
    float _677 = 0.0;
    float _679 = 0.0;
    float _681 = (1.0 / (_667 + fma(_197, -_667, _197))) * (1.0 / (_667 + fma(_197, -_667, _197)));
    float _683 = fma(clamp(fma(_661, original_constants[2].w, fma(_659, original_constants[2].z, _657 * 0.298911988735198974609375)), 0.0, 1.0), -vec4(0, 1, env.probe_controls.z, 0).x, vec4(0, 1, env.probe_controls.z, 0).x);
    float _685 = _437 + fma(_437, -_418, _418);
    float _687 = _445 + fma(_445, -_418, _418);
    float _689 = _447 + fma(_447, -_418, _418);
    float _691 = fma(fma(fma((fma(_402 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_422, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_422, -_663, _663)), _683, fma((fma(_402 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_422, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_422, -_663, _663))), _685, _657);
    float _693 = fma(fma(fma((fma(_404 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_451, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_451, -_665, _665)), _683, fma((fma(_404 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_451, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_451, -_665, _665))), _687, _659);
    float _695 = fma(fma(fma((fma(_408 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_453, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_453, -_386, _386)), _683, fma((fma(_408 + (-_410), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _410) * vec4(0, 0, 0, env.probe_controls.x).w) * fma(_453, original_constants[3].z, 3.1415927410125732421875), original_constants[3].w, fma(_453, -_386, _386))), _689, _661);
    float _697 = _81.w;
    float _699 = 0.0;
    float _701 = fma(_414 * fma(_111, -_691, _691), original_constants[3].y, fma(_685, fma(_197 * (clamp(_673 + fma(_422, -_673, _422), 0.0, 1.0) * _681), _197 * fma(fma(_311 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w, -_455, fma(_311 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w), _671 * vec4(0).x), _509));
    float _703 = 1.0 / vec4(0, 1, 0, 0).y;
    float _705 = fma(_420 * fma(_111, -_693, _693), original_constants[3].y, fma(_687, fma(_197 * (clamp(_673 + fma(_451, -_673, _451), 0.0, 1.0) * _681), _197 * fma(fma(_313 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w, -_455, fma(_313 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w), _671 * vec4(0).y), _511));
    float _707 = fma(_431 * fma(_111, -_695, _695), original_constants[3].y, fma(_689, fma(_197 * (clamp(_673 + fma(_453, -_673, _453), 0.0, 1.0) * _681), _197 * fma(fma(_315 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w, -_455, fma(_315 + (-_471), vec4(env.probe_controls.y, 0, env.response_controls.y, 0).x, _471) * vec4(0, 0, 0, env.probe_controls.x).w), _671 * vec4(0).z), _513));
    float _709 = fma((-_701) + material.fill_color.x, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _701);
    float _711 = fma((-_705) + material.fill_color.y, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _705);
    float _713 = fma((-_707) + material.fill_color.z, vec4(material.fill_and_alpha.x, 0, 0, 0).x, _707);
    float _715 = clamp(fma(_679, original_constants[2].w, fma(_677, original_constants[2].z, _699 * 0.298911988735198974609375)), 0.0, 1.0);
    color.x = fma(_699 * _703, _715, fma((-_709) + _81.x, _697, _709)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.y = fma(_677 * _703, _715, fma((-_711) + _81.y, _697, _711)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.z = fma(_679 * _703, _715, fma((-_713) + _81.z, _697, _713)) * vec4(0, 1, env.probe_controls.z, 0).z;
    color.w = vec4(material.fill_and_alpha.y, 0, 0, 0).x;
}
