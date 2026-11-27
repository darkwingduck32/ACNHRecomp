// ACNH 3.0.3 adapter. Port addresses, instruction expectations and shader
// identities here.
#pragma once
#include <cstdint>
namespace nx::camera303 {
inline constexpr const char *build_id = "FF1D1C05670DB6021C85B624A710B963";
inline constexpr uint64_t offset_10d660c = 0x10d660c;
inline constexpr uint64_t foreground_update = 0x10d79e0;
inline constexpr uint64_t foreground_release = 0x10e7a2c;
inline constexpr uint64_t foreground_register = 0x10de4ec;
inline constexpr uint64_t offset_10e669c = 0x10e669c;
inline constexpr uint64_t offset_11fe020 = 0x11fe020;
inline constexpr uint64_t offset_1462bb8 = 0x1462bb8;
inline constexpr uint64_t offset_14681fc = 0x14681fc;
inline constexpr uint64_t offset_14688b8 = 0x14688b8;
inline constexpr uint64_t offset_146ac2c = 0x146ac2c;
inline constexpr uint64_t offset_146b1d4 = 0x146b1d4;
inline constexpr uint64_t offset_146b1dc = 0x146b1dc;
inline constexpr uint64_t offset_14b76e8 = 0x14b76e8;
inline constexpr uint64_t offset_1571a70 = 0x1571a70;
inline constexpr uint64_t offset_1571a74 = 0x1571a74;
inline constexpr uint64_t offset_21b7458 = 0x21b7458;
inline constexpr uint64_t offset_21b747c = 0x21b747c;
inline constexpr uint64_t offset_376d214 = 0x376d214;
inline constexpr uint64_t offset_376d224 = 0x376d224;
inline constexpr uint64_t offset_37e4634 = 0x37e4634;
inline constexpr uint64_t offset_37e4724 = 0x37e4724;
inline constexpr uint64_t offset_37e5968 = 0x37e5968;
inline constexpr uint64_t offset_37e596c = 0x37e596c;
inline constexpr uint64_t offset_40746a8 = 0x40746a8;
inline constexpr uint64_t offset_40746c0 = 0x40746c0;
inline constexpr uint64_t offset_4ab2200 = 0x4ab2200;
inline constexpr uint64_t offset_4b57930 = 0x4b57930;
inline constexpr uint64_t offset_60cba4 = 0x60cba4;
inline constexpr uint64_t offset_60cba8 = 0x60cba8;
inline constexpr uint64_t offset_7a88a4 = 0x7a88a4;
inline constexpr const char *shader_0f62b0e3657eeab0 = "0f62b0e3657eeab0";
inline constexpr const char *shader_3ebba4ffae3ffdd3 = "3ebba4ffae3ffdd3";
inline constexpr const char *shader_cabdc233d975169b = "cabdc233d975169b";
inline constexpr const char *shader_fce7966c1f0b7193 = "fce7966c1f0b7193";
inline constexpr uint64_t offset_1468890 = 0x1468890;
inline constexpr uint64_t offset_14688a4 = 0x14688a4;
inline constexpr uint64_t offset_14688a8 = 0x14688a8;
inline constexpr uint64_t offset_14688b4 = 0x14688b4;
inline constexpr uint64_t offset_292cb0c = 0x292cb0c;
inline constexpr uint64_t offset_374b944 = 0x374b944;
inline constexpr uint64_t offset_374b954 = 0x374b954;
inline constexpr uint64_t offset_3f06df0 = 0x3f06df0;
inline constexpr uint64_t offset_7a8830 = 0x7a8830;
inline constexpr uint32_t instruction_1e232020 = 0x1e232020;
inline constexpr uint32_t instruction_1e2c1003 = 0x1e2c1003;
inline constexpr uint32_t instruction_2d470801 = 0x2d470801;
inline constexpr uint32_t instruction_2d480c00 = 0x2d480c00;
inline constexpr uint32_t instruction_2d491404 = 0x2d491404;
inline constexpr uint32_t instruction_34000068 = 0x34000068;
inline constexpr uint32_t instruction_34fffd28 = 0x34fffd28;
inline constexpr uint32_t instruction_3ddb6f04 = 0x3ddb6f04;
inline constexpr uint32_t instruction_6b0b015f = 0x6b0b015f;
inline constexpr uint32_t instruction_91009000 = 0x91009000;
inline constexpr uint32_t instruction_b91a2a6d = 0xb91a2a6d;
inline constexpr uint32_t instruction_b91a2e6a = 0xb91a2e6a;
inline constexpr uint32_t instruction_b91a3a6a = 0xb91a3a6a;
inline constexpr uint32_t instruction_b91a3e69 = 0xb91a3e69;
inline constexpr uint32_t instruction_bd400100 = 0xbd400100;
inline constexpr uint32_t instruction_bd409800 = 0xbd409800;
inline constexpr uint32_t instruction_d10383ff = 0xd10383ff;
inline constexpr uint32_t instruction_d10483ff = 0xd10483ff;
inline constexpr uint32_t instruction_d65f03c0 = 0xd65f03c0;
inline constexpr uint32_t instruction_f90007e8 = 0xf90007e8;
inline constexpr uint64_t land_default_tile = 0x50a50f0;
inline constexpr uint64_t land_default_check = 0x11fccf0;
inline constexpr uint32_t land_default_check_words[] = {
    0xb001f54b, 0x9103c16b, 0xb9400d6a, 0x6a2a01ff, 0x54fff5a1};
// Reviewed mFovy.f32 leaves in Param/Camera/CameraParams.byml. Apply the
// preference before native camera/frustum construction, not at GPU projection
// update time. Room, UI, dialogue and photo presets retain their own lenses.
inline constexpr uint32_t parameter_archive_size = 6800572;
inline constexpr uint32_t parameter_header_size = 109984;
inline constexpr const char* parameter_header_sha256 =
    "a425af135b1a6e72069d5bb79c79cbae1e65d7702f86469bfe6dee3d9d5e83fb";
struct LensField { uint32_t offset; float stock, camera; };
inline constexpr LensField outdoor_lenses[] = {
    {5001752, 22.f, 31.f}, // cSwim
    {5005812, 34.f, 34.f}, // cFirstPersonWherearenOutdoorFar
    {5002032, 22.f, 31.f}, // cSlingShot
    {4994332, 22.f, 31.f}, // cBehind
    {5005252, 34.f, 34.f}, // cFirstPersonOutdoorNormal
    {5007212, 22.f, 22.f}, // cTitleNpcUpgrade
    {5005672, 34.f, 34.f}, // cFirstPersonWherearenOutdoorNormal
    {4993632, 22.f, 31.f}, // cNormal
    {5005532, 34.f, 34.f}, // cFirstPersonWherearenOutdoorNear
    {5005392, 34.f, 34.f}, // cFirstPersonOutdoorFar
    {4993772, 22.f, 31.f}, // cSky
    {5003012, 22.f, 31.f}, // cTitleNpc
    {5001892, 22.f, 31.f}, // cDive
    {5005112, 34.f, 34.f}, // cFirstPersonOutdoorNear
};
} // namespace nx::camera303
