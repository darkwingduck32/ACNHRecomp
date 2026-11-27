#include "features/module_hooks.h"
#include "freecamera_sky.h"
#include "native.h"
#include "preferences.h"
#include "version_303.h"
#include "freecamera.h"
#include "freecamera_math.h"
#include "freecamera_visibility.h"
#include "foreground_303.h"
#include "freecamera_fruit.h"
#include "freecamera_fog.h"
#include "freecamera_ao.h"
#include "config.h"
#include "kernel.h"
#include "platform.h"
#include "ui/ui.h"
#include <nx/game.h>
#include <nx/runtime.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <array>
#include <vector>
#include <unordered_map>

namespace nx {
namespace {
std::mutex lock;
const freecamera::Preferences &preferences();
freecamera::Orbit orbit;
freecamera::Controls controls;
freecamera::Orbit::PitchLimits pitch_limits;
Fn original_lookat = nullptr;
Fn original_float_storage = nullptr, original_terrain = nullptr;
Fn original_projection = nullptr;
thread_local bool wrapped_lookat = false;
// Direct compiled calls bypass lookat_scoped's dispatch wrapper. The leaf
// LookAt routine's return hook restores their inputs after writing its matrix.
thread_local uint64_t direct_lookat_camera = 0;
thread_local std::array<float,9> direct_lookat_source{};
std::atomic<uint64_t> field_frame{~uint64_t(0)};
std::atomic<bool> field_enabled{false};
std::atomic<bool> field_view_enabled{false};
std::atomic<float> zoom_depth_offset{0};
std::atomic<float> view_ray[3]{{0},{-1},{0}};
// The look-at call sites are shared with interiors. Only the island's
// populated terrain window supplies this heartbeat; it stops inside rooms.
// Resource loads cannot substitute for this: island models remain cached
// across room transitions, so a file-open gate fails to re-enable on exit.
std::atomic<uint64_t> terrain_frame{~uint64_t(0)};
bool terrain_active() {
    const auto seen=terrain_frame.load(std::memory_order_relaxed), now=g_frame.load(std::memory_order_relaxed);
    return seen!=~uint64_t(0) && now>=seen && now-seen<=2;
}
std::atomic<uint64_t> ui_frame{~uint64_t(0)};
float field_x = 0, field_z = 0;
std::array<float,3> field_eye{}, field_target{};
bool field_view_valid = false;
struct Projection {
    float tan_half, aspect, offset_x, offset_y;
    uint64_t frame, updates;
};
std::unordered_map<uint64_t,Projection> projections;
bool perspective_bounds(float reach, freecamera::Bounds& bounds) {
    if (!field_view_valid) return false;
    const uint64_t now=g_frame.load(std::memory_order_relaxed);
    const Projection* best=nullptr;
    for (const auto& [address,p]:projections)
        if (p.frame<=now && now-p.frame<=2 && (!best || p.updates>best->updates)) best=&p;
    if (!best) return false;
    const bool valid=freecamera::view_bounds(field_eye.data(),field_target.data(),best->tan_half,best->aspect,
        best->offset_x,best->offset_y,reach,field_target[1]-48,field_target[1]+72,20,bounds);
    static const bool trace=std::getenv("NX_FREECAMERA_TRACE")!=nullptr;
    static uint64_t next_trace=0;
    if (valid && trace && now>=next_trace) {
        next_trace=now+120;
        log("freecamera: perspective tan/aspect %.3f %.3f reach %.1f eye %.1f %.1f %.1f target %.1f %.1f %.1f bounds %.1f %.1f %.1f %.1f",
            double(best->tan_half),double(best->aspect),double(reach),double(field_eye[0]),double(field_eye[1]),double(field_eye[2]),
            double(field_target[0]),double(field_target[1]),double(field_target[2]),double(bounds.left),double(bounds.right),double(bounds.near),double(bounds.far));
    }
    return valid;
}
void projection_update(CPU& cpu) {
    const uint64_t object=cpu.x[0], caller=cpu.x[30]-kModuleBase;
    original_projection(cpu); // includes aspect and temporal jitter hooks
    if (caller == camera303::offset_376d214 || caller == camera303::offset_376d224)
        return;
    const VmInfo vm=vm_query(object);
    if (!(vm.perm & 1) || object < vm.addr || vm.size < 0xbc || object - vm.addr > vm.size - 0xbc)
        return;
    if (!freecamera::outdoor_projection(ld<float>(object + 0x98), ld<float>(object + 0x9c), ld<float>(object + 0xa0)))
        return;
    std::lock_guard guard(lock);
    const uint64_t now=g_frame.load(std::memory_order_relaxed);
    if (projections.size()>32) projections.clear();
    auto& p=projections[object];
    const uint64_t updates=(p.frame<=now && now-p.frame<=2)?p.updates+1:1;
    p={ld<float>(object+0xac),ld<float>(object+0xb0),ld<float>(object+0xb4),ld<float>(object+0xb8),now,updates};
}
struct Visibility {
    uint64_t group;
    int family;
    std::array<uint64_t, 4> cells{};
    std::array<float, 4> base{}, last{};
    bool initialized = false;
    std::array<int,4> refresh_bounds{};
};
std::vector<Visibility> visibility;
uint64_t visibility_revision=0;
std::unordered_map<uint64_t,uint64_t> foreground_revision;
void foreground_refresh(CPU& cpu) {
    static const bool requested=[] {
        const char* e=std::getenv("NX_FREECAMERA_FOREGROUND_REFRESH");
        return !e || std::strcmp(e,"0")!=0;
    }();
    if (!requested || !camera_view_active()) return;
    std::lock_guard guard(lock);
    if (!visibility_revision) return;
    if (foreground_revision.size()>16) foreground_revision.clear();
    auto& seen=foreground_revision[cpu.x[19]];
    if (seen==visibility_revision) return;
    seen=visibility_revision;
    // Native selection otherwise refreshes only when the player changes a
    // five-unit cell. Set the local force-refresh bit before its mask/test;
    // retain the native update and do not alter persistent gameplay flags.
    cpu.x[8]|=1;
    static const bool trace=std::getenv("NX_FREECAMERA_TRACE")!=nullptr;
    if (trace) log("freecamera: foreground refresh revision %llu at frame %llu",
        (unsigned long long)seen,(unsigned long long)g_frame.load(std::memory_order_relaxed));
}
NX_HOOK(camera303::offset_10d660c, foreground_refresh);

Fn register_foreground = nullptr;

bool rooted_foreground(uint64_t record) {
    // Planted scenery is anchored at the centre of its field footprint.
    // Flying insects and attached fruit have independent moving transforms.
    return ld<float>(record + 0x28) == (float(ld<int>(record + 0x18)) + 1) * 5 &&
           ld<float>(record + 0x30) == (float(ld<int>(record + 0x1c)) + 1) * 5;
}
void foreground_reconcile(CPU& cpu) {
    if (!register_foreground || !cpu.x[19] || !camera_view_active()) return;
    const uint64_t owner = cpu.x[25], pool = ld<uint64_t>(cpu.x[31] + 0x318);
    const int count = std::min(ld<int>(owner + 0x24f78), camera303::foreground_capacity);
    // Spread the audit and retries over the native updates, including when
    // a dense field temporarily fills the pool.
    const int slice = int(g_frame.load(std::memory_order_relaxed) % 8);
    for (int i = slice; i < count; i += 8) {
        const uint64_t record = owner + 0x278 + 0x78 * i;
        if (ld<uint32_t>(record + 0x60) != 1 || ld<uint16_t>(record + 0x68) != 8) continue;
        const unsigned index = ld<unsigned>(record + 0x58);
        if (index < camera303::foreground_capacity && camera303::owns_foreground_slot(record, pool, index)) continue;
        if (!rooted_foreground(record)) continue;
        const int existing = camera303::find_foreground_slot(record, pool);
        if (existing >= 0) {
            st<uint32_t>(record + 0x58, existing);
        } else {
            // Native registration rebuilds the model and writes its new index
            // on success. Keep the caller's live guest registers intact.
            CPU call = cpu;
            call.x[0] = owner;
            call.x[1] = record;
            register_foreground(call);
            static const bool trace = std::getenv("NX_FREECAMERA_TRACE") != nullptr;
            if (trace && call.x[0])
                log("freecamera: restored foreground item %04x at cell %d,%d in slot %u",
                    unsigned(ld<uint16_t>(record)), ld<int>(record + 0x18), ld<int>(record + 0x1c),
                    ld<unsigned>(record + 0x58));
        }
    }
}
NX_HOOK(camera303::foreground_update, foreground_reconcile);

void foreground_release(CPU& cpu) {
    if (!register_foreground || cpu.zf) return;
    const uint64_t record = cpu.x[20], pool = cpu.x[0];
    if (ld<uint32_t>(record + 0x60) != 1 || !rooted_foreground(record)) return;
    const unsigned index = ld<unsigned>(record + 0x58);
    if (index < camera303::foreground_capacity && camera303::owns_foreground_slot(record, pool, index)) return;
    const int existing = camera303::find_foreground_slot(record, pool);
    if (existing >= 0) st<uint32_t>(record + 0x58, existing);
    // The lookup has already succeeded in w21. Take the native exit if
    // this instance is gone, so retiring it cannot erase another tree.
    else cpu.zf = 1;
}
NX_HOOK(camera303::foreground_release, foreground_release);

struct Terrain { std::array<int32_t, 4> base, last, native; };
std::unordered_map<uint64_t, Terrain> terrain;
bool enabled() { return camera_enabled(); }

const freecamera::Preferences &preferences() {
    // Install runs before input starts; later reads hold the camera lock.
    static freecamera::Preferences p;
    static uint64_t generation = ~uint64_t(0);
    const uint64_t current = config_generation();
    if (generation == current) return p;
    p = freecamera::preferences(
        config_get_int("camera.fov_degrees", 31), config_get_int("camera.reset_zoom_pct", 100),
        config_get_int("camera.orbit_speed_pct", 100), config_get_int("camera.zoom_speed_pct", 100),
        config_get_bool("camera.invert_vertical", false));
    generation = current;
    return p;
}
float axis(int32_t v) {
    float x = std::clamp(float(v) / plat::kStickMax, -1.0f, 1.0f);
    return std::fabs(x) < 0.15f ? 0 : std::copysign((std::fabs(x) - 0.15f) / 0.85f, x);
}
void float_storage(CPU& cpu) {
    const uint64_t node = cpu.x[0];
    original_float_storage(cpu);
    if (node < kHeapBase || node + 0x30 > kHeapBase + heap_size()) return;
    const uint64_t name = ld<uint64_t>(node + 8);
    if (name < kModuleBase || name >= kModuleBase + camera303::offset_4b57930 - 64) return;
    const char* text = reinterpret_cast<const char*>(name);
    static constexpr const char* names[5][4] = {
        {"mAreaLeft", "mAreaRight", "mAreaNear", "mAreaFar"},
        {"mTreeAreaLeft", "mTreeAreaRight", "mTreeAreaNear", "mTreeAreaFar"},
        {"mCameraRangeLeft", "mCameraRangeRight", "mCameraRangeNear", "mCameraRangeFar"},
        {"mCreateRangeLeft", "mCreateRangeRight", "mCreateRangeNear", "mCreateRangeFar"},
        {"mCreateRangeLeftExtension", "mCreateRangeRightExtension", "mCreateRangeNearExtension", "mCreateRangeFarExtension"},
    };
    int family = -1, side = -1;
    for (int f = 0; f < 5; f++) for (int s = 0; s < 4; s++)
        if (!std::strcmp(text, names[f][s])) family = f, side = s;
    if (family < 0) return;
    const uint64_t group = ld<uint64_t>(node + 0x18);
    std::lock_guard guard(lock);
    auto it = std::find_if(visibility.begin(), visibility.end(), [&](const Visibility& v) { return v.group == group && v.family == family; });
    if (it == visibility.end()) {
        visibility.push_back(Visibility{group, family});
        it = visibility.end()-1;
    }
    it->cells[side] = cpu.x[0]; // verified getter returns the live value at node+0x24
}
void update_visibility(bool on) {
    for (Visibility& v : visibility) {
        if (std::any_of(v.cells.begin(), v.cells.end(), [](uint64_t a) { return a == 0; })) continue;
        bool valid = true;
        for (int i = 0; i < 4; i++) {
            const uint64_t cell = v.cells[i], node = cell-0x24;
            if (node < kHeapBase || cell+4 > kHeapBase+heap_size() || ld<uint64_t>(node+0x18) != v.group) { valid = false; break; }
            float value = ld<float>(v.cells[i]);
            if (!std::isfinite(value) || value < 0 || value > 10000) { valid = false; break; }
            // BYML reloads or another mod's changes replace our last value.
            // Use those as the new source rather than compounding rotations.
            if (!v.initialized || value != v.last[i]) v.base[i] = value;
        }
        if (!valid) continue;
        freecamera::Bounds b{v.base[0], v.base[1], v.base[2], v.base[3]};
        if (on) {
            const float reach=std::max({b.left,b.right,b.near,b.far});
            // Extensions are padding, not an independently visible region.
            if (v.family==4 || !perspective_bounds(reach,b)) b = freecamera::rotate_bounds(b, orbit.yaw);
        }
        const float values[] = {b.left, b.right, b.near, b.far};
        if (v.family<=1) {
            // Sub-unit projection jitter need not rebuild the loading lists.
            // The footprint already includes twenty units of edge padding.
            std::array<int,4> rounded;
            for (int i=0;i<4;++i) rounded[i]=int(std::ceil(values[i]));
            if (!v.initialized || rounded!=v.refresh_bounds) ++visibility_revision;
            v.refresh_bounds=rounded;
        }
        if (!v.initialized) log("freecamera: visibility family %d registered: L/R/N/F %.1f %.1f %.1f %.1f", v.family,
            double(v.base[0]), double(v.base[1]), double(v.base[2]), double(v.base[3]));
        for (int i = 0; i < 4; i++) {
            if (ld<float>(v.cells[i]) != values[i]) st<float>(v.cells[i], values[i]);
            v.last[i] = values[i];
        }
        v.initialized = true;
    }
}
void terrain_update(CPU& cpu) {
    const uint64_t object = cpu.x[0];
    const auto unscaled = update_terrain_with_native_bounds(cpu, original_terrain);
    const VmInfo vm = vm_query(object);
    if (!(vm.perm & 2) || object < vm.addr || vm.size < 0x1a40 || object-vm.addr > vm.size-0x1a40) return;
    std::lock_guard guard(lock);
    auto* lo = reinterpret_cast<int32_t*>(object+0x1a28);
    auto* hi = reinterpret_cast<int32_t*>(object+0x1a38);
    std::array<int32_t, 4> current{lo[0], lo[1], hi[0], hi[1]};
    auto found = terrain.find(object);
    auto native = unscaled.value_or(current);
    if (!unscaled && found != terrain.end() && current == found->second.last) {
        current = found->second.base;
        native = found->second.native;
    }
    const int64_t w = int64_t(current[2])-current[0]+1, d = int64_t(current[3])-current[1]+1;
    if (w < 18 || w > 76 || d < 6 || d > 28) return;
    const uint64_t frame=g_frame.load(std::memory_order_relaxed);
    terrain_frame.store(frame,std::memory_order_relaxed);
    static const bool trace=std::getenv("NX_FREECAMERA_TRACE")!=nullptr;
    static uint64_t next_trace=0;
    if (trace && frame>=next_trace) {
        next_trace=frame+120;
        log("freecamera: active terrain %lldx%lld at frame %llu",(long long)w,(long long)d,(unsigned long long)frame);
    }
    if (field_frame.load() == ~uint64_t(0)) return;
    // Cover the same height-band footprint as foreground/furniture. This uses
    // camera pitch, zoom, aspect and yaw, not a scaled stock terrain rectangle.
    float reach=0;
    for (const Visibility& v:visibility) if (v.initialized)
        reach=std::max(reach,*std::max_element(v.base.begin(),v.base.end()));
    freecamera::Bounds footprint;
    if (reach>=20 && perspective_bounds(reach,footprint)) {
        if (terrain.size()>16) terrain.clear();
        // The 2x rectangle is a fallback for a missing projection. When the
        // actual frustum is known, cover it and all native streaming dependencies.
        const auto result=freecamera::expand_surface_tiles(native,field_x,field_z,footprint);
        terrain[object] = Terrain{current, result, native};
        lo[0]=result[0];lo[1]=result[1];hi[0]=result[2];hi[1]=result[3];
        return;
    }
    if (std::abs(orbit.yaw) < .00001f) {
        lo[0] = current[0]; lo[1] = current[1]; hi[0] = current[2]; hi[1] = current[3];
        terrain[object] = Terrain{current, current, native};
        return;
    }
    // Field terrain tiles are 10 world units. Rotate around the field target,
    // retaining the source rectangle's forward offset, not just its center.
    const double px = field_x/10.0, pz = field_z/10.0;
    const double c = freecamera::snap_axis(std::cos(orbit.yaw)), s = freecamera::snap_axis(std::sin(orbit.yaw));
    double xmin = 1e30, xmax = -1e30, zmin = 1e30, zmax = -1e30;
    for (double x : {double(current[0]), double(current[2])+1}) for (double z : {double(current[1]), double(current[3])+1}) {
        const double rx = px+c*(x-px)+s*(z-pz), rz = pz-s*(x-px)+c*(z-pz);
        xmin = std::min(xmin, rx); xmax = std::max(xmax, rx);
        zmin = std::min(zmin, rz); zmax = std::max(zmax, rz);
    }
    if (xmin < INT32_MIN || xmax > INT32_MAX || zmin < INT32_MIN || zmax > INT32_MAX) return;
    const std::array<int32_t, 4> result{int32_t(std::floor(xmin+1e-6)), int32_t(std::floor(zmin+1e-6)), int32_t(std::ceil(xmax-1e-6))-1, int32_t(std::ceil(zmax-1e-6))-1};
    if (terrain.size() > 16) terrain.clear();
    terrain[object] = Terrain{current, result, native};
    static bool logged = false;
    if (!logged) {
        log("freecamera: terrain footprint %lldx%lld -> %lldx%lld at yaw %.1f", (long long)w, (long long)d,
            (long long)result[2]-result[0]+1, (long long)result[3]-result[1]+1, double(orbit.yaw*180/freecamera::pi));
        logged = true;
    }
    lo[0] = result[0]; lo[1] = result[1]; hi[0] = result[2]; hi[1] = result[3];
}
// This precedes both the CPU instance array and GPU buffer allocations.
// Increasing only the live capacity would write beyond those buffers.
void terrain_instance_capacity(CPU& cpu) {
    if (cpu.x[8]!=10000 || std::strcmp(game::kInfo.id,"acnh")) return;
    cpu.x[8]=40000;
    log("freecamera: terrain instance capacity 10000 -> 40000 before allocation");
}
NX_HOOK(camera303::offset_1462bb8, terrain_instance_capacity);
uint64_t land_default_tile_address = 0;
bool readable_land_data(uint64_t address, uint64_t size) {
    if (!address) return false;
    const auto vm=vm_query(address);
    return (vm.perm&1) && address>=vm.addr && vm.size>=size && address-vm.addr<=vm.size-size;
}
bool include_land_region(std::array<int32_t,4>& domain, uint64_t origin, uint64_t extent) {
    for (int axis=0; axis<2; ++axis) {
        const int32_t first=ld<int32_t>(origin+4*axis);
        const uint32_t count=ld<uint32_t>(extent+4*axis);
        const int64_t last=int64_t(first)+count-1;
        if (!count || last>INT32_MAX) return false;
        domain[axis]=std::min(domain[axis],first);
        domain[axis+2]=std::max(domain[axis+2],int32_t(last));
    }
    return true;
}
std::array<int32_t,4> mapped_land_tiles(uint64_t job, const std::array<int32_t,4>& requested) {
    if (!readable_land_data(land_default_tile_address,0x10) ||
        ld<uint32_t>(land_default_tile_address+0xc)!=0 || !readable_land_data(job,0x110))
        return requested;
    const auto map=ld<uint64_t>(job+0x100), aux=ld<uint64_t>(job+0x108);
    if (!readable_land_data(map,0x30)) return requested;
    std::array<int32_t,4> domain{ld<int32_t>(map+0x18),ld<int32_t>(map+0x1c),
                                 ld<int32_t>(map+0x28),ld<int32_t>(map+0x2c)};
    if (domain[0]>domain[2] || domain[1]>domain[3]) return requested;
    if (aux && (!readable_land_data(aux,0xa8) ||
                !include_land_region(domain,aux+0x28,aux+0x18) ||
                (ld<uint8_t>(aux+0x88) && !include_land_region(domain,aux+0x98,aux+0xa0))))
        return requested;
    return freecamera::land_work_tiles(requested,domain);
}
void land_bounds_update(CPU& cpu) {
    if (!camera_view_active()) return;
    const uint64_t object=cpu.x[19];
    const VmInfo vm=vm_query(object);
    if ((vm.perm&3)!=3 || object<vm.addr || vm.size<0xf8 || object-vm.addr>vm.size-0xf8) return;
    auto* lo=reinterpret_cast<int32_t*>(object+0xe0);
    auto* hi=reinterpret_cast<int32_t*>(object+0xf0);
    const int64_t w=int64_t(hi[0])-lo[0]+1, d=int64_t(hi[1])-lo[1]+1;
    if (w<20 || w>50 || d<20 || d>70) return;
    std::lock_guard guard(lock);
    // The camera303 default/title view is already wider and shallower than
    // stock. It needs surface coverage even before the user moves the camera.
    float reach=0;
    for (const Visibility& v:visibility) if (v.initialized)
        reach=std::max(reach,*std::max_element(v.base.begin(),v.base.end()));
    freecamera::Bounds bounds;
    if (!perspective_bounds(reach,bounds)) return;
    const auto result=mapped_land_tiles(object,freecamera::expand_surface_tiles(
        {lo[0],lo[1],hi[0],hi[1]},field_x,field_z,bounds));
    static const bool trace=std::getenv("NX_FREECAMERA_TRACE")!=nullptr;
    static uint64_t next_log=0;
    const uint64_t frame=g_frame.load(std::memory_order_relaxed);
    if (trace && frame>=next_log) {
        next_log=frame+120;
        log("freecamera: land bounds old %d %d %d %d new %d %d %d %d at frame %llu",
            lo[0],lo[1],hi[0],hi[1],result[0],result[1],result[2],result[3],(unsigned long long)frame);
        const uint64_t map=readable_land_data(object,0x108) ? ld<uint64_t>(object+0x100) : 0;
        if (readable_land_data(map,0x30))
            log("freecamera: land map %llx job %llx covers %d %d %d %d",
                (unsigned long long)map,(unsigned long long)object,ld<int32_t>(map+0x18),
                ld<int32_t>(map+0x1c),ld<int32_t>(map+0x28),ld<int32_t>(map+0x2c));
    }
    lo[0]=result[0];lo[1]=result[1];hi[0]=result[2];hi[1]=result[3];
    static bool logged=false;
    if (!logged) { logged=true; log("freecamera: land tile footprint updated before submission (%lldx%lld)",
        (long long)w,(long long)d); }
}
NX_HOOK(camera303::offset_11fe020, land_bounds_update);
void water_bounds_update(CPU& cpu) {
    static const bool requested=[] {
        const char* value=std::getenv("NX_FREECAMERA_WATER_BOUNDS");
        return !value || std::strcmp(value,"0")!=0;
    }();
    if (!requested || !camera_view_active()) return;
    // Diagnostic paired comparison; normal play always uses the view footprint.
    static const bool ab=std::getenv("NX_FREECAMERA_WATER_AB")!=nullptr;
    if (ab && (g_frame.load(std::memory_order_relaxed)/600)%2==0) return;
    // The surface worker has its own inclusive 10-unit tile rectangle. Changing
    // the terrain manager's rectangle does not update this separately queued job.
    // Retain the native worker's per-tile frustum tests and allocation limits.
    const uint64_t job=cpu.x[24];
    const VmInfo vm=vm_query(job);
    if ((vm.perm&3)!=3 || job<vm.addr || vm.size<0x2a0 || job-vm.addr>vm.size-0x2a0) return;
    auto* lo=reinterpret_cast<int32_t*>(job+0x288);
    auto* hi=reinterpret_cast<int32_t*>(job+0x298);
    const int64_t width=int64_t(hi[0])-lo[0]+1, depth=int64_t(hi[1])-lo[1]+1;
    if (width<10 || width>100 || depth<10 || depth>100) return;
    std::lock_guard guard(lock);
    float reach=0;
    for (const Visibility& v:visibility) if(v.initialized)
        reach=std::max(reach,*std::max_element(v.base.begin(),v.base.end()));
    freecamera::Bounds bounds;
    if (!perspective_bounds(reach,bounds)) return;
    const std::array<int32_t,4> old{lo[0],lo[1],hi[0],hi[1]};
    const auto result=freecamera::expand_surface_tiles(old,field_x,field_z,bounds);
    lo[0]=result[0];lo[1]=result[1];hi[0]=result[2];hi[1]=result[3];
    static uint64_t next_log=0;
    const uint64_t frame=g_frame.load(std::memory_order_relaxed);
    if (std::getenv("NX_FREECAMERA_TRACE") && frame>=next_log) {
        next_log=frame+120;
        log("freecamera: water bounds %d %d %d %d -> %d %d %d %d at frame %llu",
            old[0],old[1],old[2],old[3],lo[0],lo[1],hi[0],hi[1],(unsigned long long)frame);
    }
}
NX_HOOK(camera303::offset_14b76e8, water_bounds_update);
void lookat_return(CPU& cpu) {
    if (direct_lookat_camera && cpu.x[0]==direct_lookat_camera) {
        std::memcpy(reinterpret_cast<void*>(direct_lookat_camera+0x38),
                    direct_lookat_source.data(),sizeof direct_lookat_source);
        direct_lookat_camera=0;
        static std::atomic<bool> logged{false};
        if (std::getenv("NX_FREECAMERA_TRACE") && !logged.exchange(true))
            log("freecamera: direct LookAt inputs restored after matrix update");
    }
}
NX_HOOK(camera303::offset_37e4724, lookat_return);
void lookat_scoped(CPU& cpu) {
    const uint64_t camera = cpu.x[0];
    bool readable = camera >= kHeapBase && camera <= kHeapBase + heap_size() - 0x5c;
    // One field-camera branch passes a temporary object on the guest stack.
    // Verify its complete writable span instead of excluding it as non-heap.
    if (!readable && cpu.x[30]-kModuleBase==camera303::offset_7a88a4) {
        const VmInfo vm=vm_query(camera);
        readable=(vm.perm&3)==3 && camera>=vm.addr && vm.size>=0x5c && camera-vm.addr<=vm.size-0x5c;
    }
    if (!readable) {
        original_lookat(cpu);
        return;
    }
    // The engine copies these fields into other cameras and reads them on its next
    // simulation update. Persisting the orbit here feeds it back into those updates.
    float source[9];
    std::memcpy(source, reinterpret_cast<void*>(camera + 0x38), sizeof source);
    struct Restore {
        uint64_t camera;
        const float* source;
        bool previous;
        ~Restore() {
            std::memcpy(reinterpret_cast<void*>(camera + 0x38), source, 9 * sizeof(float));
            wrapped_lookat = previous;
        }
    } restore{camera, source, wrapped_lookat};
    wrapped_lookat = true;
    original_lookat(cpu); // entry hook applies orbit and records the temporal snapshot
}
}
void freecamera_install(const ModuleInfo* module, FuncEntry* functions) {
    if (std::strcmp(game::kInfo.id, "acnh") || std::strcmp(module->name, "main")) return;
    // Verify the beginning of the 3.0.3 implementation before replacing its dispatch.
    constexpr uint64_t entry = camera303::offset_37e4634;
    if (entry + 16 > module->text_size) return;
    const uint32_t words[] = {camera303::instruction_2d470801, camera303::instruction_2d480c00, camera303::instruction_1e232020, camera303::instruction_2d491404};
    if (std::memcmp(reinterpret_cast<void*>(module->base + entry), words, sizeof words)) return;
    if (camera303::land_default_check+sizeof(camera303::land_default_check_words)<=module->text_size &&
        !std::memcmp(reinterpret_cast<void*>(module->base+camera303::land_default_check),
                     camera303::land_default_check_words,sizeof(camera303::land_default_check_words)))
        land_default_tile_address=module->base+camera303::land_default_tile;
    orbit.zoom = preferences().reset_zoom;
    freecamera_fruit_install(module, camera_models_active());
    // Install validated adapters once; live state gates their execution.
    freecamera_fog_install(true);
    freecamera_ao_install(module, true);
    constexpr features::InstructionWord foreground_words[] = {
        {camera303::foreground_update, 0xb9400308}, {camera303::foreground_release, 0x540000c0},
        {camera303::foreground_register, 0xd10283ff}};
    if (features::instructions_match(*module, foreground_words)) {
        for (size_t i = 0; i < module->func_count; ++i)
            if (functions[i].offset == camera303::foreground_register) register_foreground = functions[i].fn;
    }
    for (size_t i = 0; i < module->func_count; i++) {
        if (functions[i].offset != entry) continue;
        if (!features::wrap_function({functions,module->func_count}, entry, lookat_scoped, original_lookat)) break;
        log("freecamera: scoped camera matrix update installed (3.0.3)");
        if (const char* initial = std::getenv("NX_FREECAMERA_YAW")) {
            char* end = nullptr;
            float degrees = std::strtof(initial, &end);
            if (end != initial && *end == '\0' && std::isfinite(degrees)) {
                orbit.yaw = std::remainder(degrees, 360.0f) * freecamera::pi / 180.0f;
                log("freecamera: diagnostic initial yaw %.1f degrees", double(degrees));
            }
        }
        if (const char* initial=std::getenv("NX_FREECAMERA_PITCH")) {
            char* end=nullptr;
            const float degrees=std::strtof(initial,&end);
            if (end!=initial && *end=='\0' && std::isfinite(degrees) && std::abs(degrees)<=90) {
                orbit.pitch=degrees*freecamera::pi/180;
                log("freecamera: diagnostic initial pitch %.1f degrees",double(degrees));
            }
        }
        if (const char* initial=std::getenv("NX_FREECAMERA_ZOOM")) {
            char* end=nullptr;
            const float zoom=std::strtof(initial,&end);
            if (end!=initial && *end=='\0' && std::isfinite(zoom) && zoom>=.25f) {
                orbit.zoom=std::min(zoom,freecamera::max_zoom);
                log("freecamera: diagnostic initial zoom %.2f",double(orbit.zoom));
            }
        }
        break;
    }
    for (size_t i = 0; i < module->func_count; i++) {
        if (functions[i].offset == camera303::offset_37e5968 && ld<uint32_t>(module->base+camera303::offset_37e5968)==camera303::instruction_bd409800 &&
            ld<uint32_t>(module->base+camera303::offset_37e596c)==camera303::instruction_1e2c1003) {
            features::wrap_function({functions,module->func_count}, camera303::offset_37e5968, projection_update, original_projection);
            log("freecamera: perspective visibility projection capture installed");
        }
        if (functions[i].offset == camera303::offset_60cba4 && ld<uint32_t>(module->base+camera303::offset_60cba4) == camera303::instruction_91009000 && ld<uint32_t>(module->base+camera303::offset_60cba8) == camera303::instruction_d65f03c0) {
            features::wrap_function({functions,module->func_count}, camera303::offset_60cba4, float_storage, original_float_storage);
            log("freecamera: yaw-aware foreground/furniture bounds installed");
        }
        if (functions[i].offset == camera303::offset_14681fc && ld<uint32_t>(module->base+camera303::offset_14681fc) == camera303::instruction_d10383ff && ld<uint32_t>(module->base+camera303::offset_14688b8) == camera303::instruction_b91a3e69) {
            features::wrap_function({functions,module->func_count}, camera303::offset_14681fc, terrain_update, original_terrain);
            log("freecamera: yaw-aware terrain footprint installed");
        }
    }
}
void freecamera_ui_input() {
    ui_frame.store(g_frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
}
bool freecamera_field_active() {
    const uint64_t seen=field_frame.load(std::memory_order_relaxed), now=g_frame.load(std::memory_order_relaxed);
    return terrain_active() && field_enabled.load(std::memory_order_relaxed) && seen!=~uint64_t(0) && now>=seen && now-seen<=2;
}
bool camera_view_active() {
    const uint64_t seen=field_frame.load(std::memory_order_relaxed), now=g_frame.load(std::memory_order_relaxed);
    return terrain_active() && field_view_enabled.load(std::memory_order_relaxed) && seen!=~uint64_t(0) && now>=seen && now-seen<=2;
}
bool freecamera_world_projection(float near_plane, float far_plane, float fov) {
    return camera_view_active() && freecamera::outdoor_projection(near_plane, far_plane, fov);
}
bool camera_sky_active() {
    return freecamera::sky_correction_required(camera_view_active(), camera_enabled(),
                                              camera_lens_degrees(), freecamera_zoom_depth_offset());
}
float freecamera_zoom_depth_offset() {
    return zoom_depth_offset.load(std::memory_order_relaxed);
}
float freecamera_directional_glare_scale(const float* direction, float exponent) {
    float ray[3];
    for (int i=0;i<3;++i) ray[i]=view_ray[i].load(std::memory_order_relaxed);
    return freecamera::directional_glare_scale(ray,direction,exponent);
}
void freecamera_input(plat::PadState& p) {
    using namespace plat;
    using Clock = std::chrono::steady_clock;
    std::lock_guard guard(lock);
    static auto last = Clock::now();
    auto now = Clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.05f);
    last = now;
    const bool on = enabled();
    const bool zoom_key = (p.buttons & kFreeCameraZoom) != 0;
    const bool reset = (p.buttons & kFreeCameraReset) != 0;
    const bool stick_button = (p.buttons & kStickR) != 0;
    p.buttons &= ~(kFreeCameraZoom | kFreeCameraReset);
    const auto trace_input = [&](bool active) {
        static const bool trace = std::getenv("NX_FREECAMERA_TRACE") != nullptr;
        static uint64_t next = 0;
        const uint64_t frame = g_frame.load(std::memory_order_relaxed);
        if (trace && frame >= next) {
            next = frame + 30;
            log("freecamera: input frame %llu enabled %d active %d yaw %.5f pitch %.5f zoom %.5f",
                (unsigned long long)frame, int(on), int(active), double(orbit.yaw), double(orbit.pitch), double(orbit.zoom));
        }
    };
    if (!on) { orbit = {}; orbit.zoom = preferences().reset_zoom; controls.cancel(); trace_input(false); return; }
    const uint64_t seen = field_frame.load(std::memory_order_relaxed);
    const uint64_t now_frame = g_frame.load(std::memory_order_relaxed);
    const uint64_t ui_seen = ui_frame.load(std::memory_order_relaxed);
    const bool ui_active = ui_seen != ~uint64_t(0) && now_frame >= ui_seen && now_frame-ui_seen <= 2;
    const bool active = terrain_active() && seen != ~uint64_t(0) && now_frame >= seen && now_frame-seen <= 2 &&
                        !ui_active && !ui::ui_visible() && !plat::keyboard_typing();
    controls.update(orbit, active, reset, zoom_key, stick_button, axis(p.rx), axis(p.ry), dt, preferences().reset_zoom,
                    preferences().orbit_speed, preferences().zoom_speed, preferences().invert_vertical,pitch_limits);
    trace_input(active);
    if (active) {
        float x, y;
        freecamera::movement(orbit.yaw, float(p.lx), float(p.ly), x, y);
        p.lx = std::clamp(int32_t(std::lround(x)), -kStickMax, kStickMax);
        p.ly = std::clamp(int32_t(std::lround(y)), -kStickMax, kStickMax);
        p.buttons &= ~(kStickLLeft | kStickLRight | kStickLUp | kStickLDown);
    }
    if (!active) return;
    p.rx = p.ry = 0;
    p.buttons &= ~(kStickR | kStickRLeft | kStickRRight | kStickRUp | kStickRDown);
}
void freecamera_lookat(uint64_t cam, uint64_t caller) {
    static const bool trace = std::getenv("NX_FREECAMERA_TRACE") != nullptr;
    static std::atomic<int> traces{0};
    if (trace && traces++ < 24) log("freecamera: lookat %llx caller %llx", (unsigned long long)cam, (unsigned long long)caller);
    // Known island camera call sites in 3.0.2/3.0.3. Leave UI, rooms and photo cameras alone.
    const auto space=freecamera::camera_space(caller);
    if (space==freecamera::CameraSpace::other) return;
    field_frame.store(g_frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (caller==camera303::offset_7a88a4) {
        const VmInfo vm=vm_query(cam);
        if ((vm.perm&3)!=3 || cam<vm.addr || vm.size<0x5c || cam-vm.addr>vm.size-0x5c) return;
    } else if (cam < kHeapBase || cam + 0x5c > kHeapBase + heap_size()) return;
    std::lock_guard guard(lock);
    const bool on = terrain_active();
    field_view_enabled.store(on,std::memory_order_relaxed);
    field_enabled.store(enabled() && on,std::memory_order_relaxed);
    if (space==freecamera::CameraSpace::world) {
        field_x = ld<float>(cam+0x44);
        field_z = ld<float>(cam+0x4c);
    }
    float pos[3], at[3];
    std::memcpy(pos, reinterpret_cast<void*>(cam + 0x38), sizeof pos);
    std::memcpy(at, reinterpret_cast<void*>(cam + 0x44), sizeof at);
    for (int i = 0; i < 3; i++) if (!std::isfinite(pos[i]) || !std::isfinite(at[i])) return;
    if(on && space==freecamera::CameraSpace::world && freecamera::Orbit::view_pitch_limits(pos,at,pitch_limits)) {
        // Keep input state within the same visible range as the native view.
        // Excess stick input at a pole must never accumulate behind the clamp.
        orbit.pitch=std::clamp(orbit.pitch,pitch_limits.min,pitch_limits.max);
    }
    float result[3];
    std::memcpy(result,pos,sizeof result);
    // Both direct and dispatched world cameras feed terrain selection. Record
    // the same orbit that their native matrix routine will consume below.
    if (on && !orbit.identity() && !orbit.apply(pos, at, result)) return;
    if (space==freecamera::CameraSpace::world) {
        std::copy_n(result,3,field_eye.begin());
        std::copy_n(at,3,field_target.begin());
        field_view_valid=true;
        float before=0, after=0;
        for (int i=0;i<3;++i) {
            before+=(pos[i]-at[i])*(pos[i]-at[i]);
            after+=(result[i]-at[i])*(result[i]-at[i]);
        }
        zoom_depth_offset.store(on ? std::sqrt(after)-std::sqrt(before) : 0,std::memory_order_relaxed);
        for (int i=0;i<3;++i)
            view_ray[i].store(on && after>1 ? (at[i]-result[i])/std::sqrt(after) : (i==1 ? -1.f : 0.f),
                              std::memory_order_relaxed);
    }
    update_visibility(on);
    if (!on || orbit.identity()) return;
    if (!wrapped_lookat) {
        static const bool direct_on=[] {
            const char* value=std::getenv("NX_FREECAMERA_DIRECT_LOOKAT");
            return !value || std::strcmp(value,"0");
        }();
        if (!direct_on) return;
        // There are no calls between the entry and sole return of this leaf
        // routine, so one per-thread saved input suffices for direct calls.
        if (direct_lookat_camera) return;
        direct_lookat_camera=cam;
        std::memcpy(direct_lookat_source.data(),reinterpret_cast<void*>(cam+0x38),sizeof direct_lookat_source);
    }
    std::memcpy(reinterpret_cast<void*>(cam + 0x38), result, sizeof result);
    // Orbit about the world's vertical axis. The stock camera's tilted up vector
    // produces roll as the yaw passes the sides of the island.
    const float up[] = {0, 1, 0};
    std::memcpy(reinterpret_cast<void*>(cam + 0x50), up, sizeof up);
}
}

namespace nx {
bool camera_background_depth(std::string_view hash) {
    return camera_sky_active() && (hash==camera303::shader_fce7966c1f0b7193 ||
        hash==camera303::shader_3ebba4ffae3ffdd3 || hash==camera303::shader_0f62b0e3657eeab0 || hash==camera303::shader_cabdc233d975169b);
}
}
