#include "pass_source.h"

#include <cassert>
#include <map>
#include <utility>

int main() {
    using Entity = std::pair<uint64_t, uint64_t>;
    using Resources = std::map<Entity, uint64_t>;
    const Entity node{9, 27};
    native_bypass::RetainedSources<Resources, 3> sources;
    const native_bypass::PassStamp pass{41, 1380};

    uint64_t host = 1380;
    sources.record(host)->emplace(node, 0x8100);
    assert(pass.recording_frame(host) == host);

    ++host;
    sources.record(host)->emplace(node, 0x9200);
    assert(pass.sequence == 41);
    assert(pass.recording_frame(host) == 1380);
    assert(sources.find(pass.recording_frame(host))->at(node) == 0x8100);
    assert(sources.find(host)->at(node) == 0x9200);
    assert(native_bypass::PassStamp{}.recording_frame(host) == 1381);

    const Entity late{9, 28};
    sources.record(1380)->emplace(late, 0x8300);
    assert(sources.find(pass.recording_frame(host))->at(late) == 0x8300);
    assert(!sources.find(host)->contains(late));

    const uint64_t next = 1383;
    sources.record(next)->emplace(node, 0x9400);
    assert(sources.find(pass.recording_frame(host)) == nullptr);
    assert(sources.record(1380) == nullptr);
    assert(sources.find(next)->at(node) == 0x9400);
}
