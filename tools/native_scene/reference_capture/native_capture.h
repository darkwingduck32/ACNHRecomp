#pragma once
#include <nx/runtime.h>
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace native_capture {
using U = uint64_t;
struct Row {
    uint32_t type=0, subtype=0;
    U frame=0,a=0,b=0,c=0,d=0,e=0,f=0;
    std::array<uint32_t,32> words{};
};
static_assert(sizeof(Row)==192);

struct Sink {
    const char* path=std::getenv("NX_NATIVE_TERRAIN_CAPTURE");
    U start=[] { const char* e=std::getenv("NX_NATIVE_TERRAIN_FRAME"); return e ? std::strtoull(e,nullptr,10) : 1680ull; }();
    std::mutex lock;
    std::vector<Row> rows;
    std::unordered_set<U> metadata;
    std::atomic<bool> done{false};
    U dropped=0;
    bool range(U f) const {return path && *path && f+1>=start && f<=start+1 && !done.load(std::memory_order_relaxed);}
    void write(const char* out_path) {
        FILE* out=std::fopen(out_path,"wb"); if(!out) return;
        const U header[]{0x31574152534eull,sizeof(Row),start,U(rows.size()),dropped};
        std::fwrite(header,sizeof header,1,out);
        std::fwrite(rows.data(),sizeof(Row),rows.size(),out);
        std::fclose(out);
    }
    void add_locked(const Row& r) {
        if(rows.size()<240000 && !done.load(std::memory_order_relaxed)) rows.push_back(r);
        else ++dropped;
        if(rows.size()==256) {
            char checkpoint[2048]{};
            std::snprintf(checkpoint,sizeof checkpoint,"%s.partial",path);
            write(checkpoint);
        }
    }
    void add(const Row& r) {std::lock_guard guard(lock);add_locked(r);}
    void end(U f) {
        if(!path || !*path || f<=start+1 || done.load(std::memory_order_relaxed)) return;
        std::lock_guard guard(lock);
        if(done.exchange(true,std::memory_order_relaxed)) return;
        write(path);
    }
};
inline Sink& sink(){static Sink s;return s;}
inline U frame(){return nx::g_frame.load(std::memory_order_relaxed);}
inline thread_local unsigned pass=0;
inline bool read_metadata(void* dst,U addr,size_t size) {
    SIZE_T got=0;
    return addr && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(addr),dst,size,&got) &&
           got==size;
}
inline void copy(void* dst,U addr,size_t size){std::memcpy(dst,reinterpret_cast<const void*>(addr),size);}

struct Pass {
    bool active;
    explicit Pass(const nx::CPU& cpu,U base):active(sink().range(frame())){
        const U f=frame();
        if(!active){sink().end(f);return;}
        ++pass;
        Row r{7,uint32_t(cpu.x[2]),f,cpu.x[0],cpu.x[1],cpu.x[3],cpu.x[4],cpu.x[5],cpu.x[30]-base};
        sink().add(r);
    }
    ~Pass(){if(active)--pass;}
};

inline void enqueue(U manager,U node,U model,U matrix,uint32_t selector,U caller,bool record_thread=false) {
    const U f=frame();
    if(!sink().range(f)||!matrix||!model)return;
    const U resource=nx::ld<U>(model+0x18);
    Row r{1,selector,f,manager,node,model,resource,matrix,caller};
    copy(r.words.data(),matrix,48);
    if(record_thread)r.words[30]=GetCurrentThreadId();
    auto& s=sink();std::lock_guard guard(s.lock);s.add_locked(r);
    if(resource && s.metadata.size()<4096 && s.metadata.insert(resource).second) {
        Row m{6,0,f,manager,node,model,resource};
        if(read_metadata(m.words.data(),resource,96))s.add_locked(m);
        Row o{6,1,f,manager,node,model,resource};
        if(read_metadata(o.words.data(),model,80))s.add_locked(o);
    }
}

inline void accepted(U manager,U node,U site,uint32_t shader_pass,U state,U selector,U caller,bool record_thread=false) {
    const U f=frame();if(!sink().range(f))return;
    Row r{2,shader_pass,f,manager,node,site,state,selector,caller};
    r.words[31]=pass;
    if(record_thread)r.words[30]=GetCurrentThreadId();
    copy(r.words.data(),node,0x38);sink().add(r);
}

inline void worker_event(uint32_t phase,U scheduler,U scene,U job,U name,U site) {
    const U f=frame();
    if(!sink().range(f))return;
    sink().add(Row{30,phase,f,scheduler,scene,job,name,site,GetCurrentThreadId()});
}

inline void look(U object,U dest,U caller) {
    const U f=frame();if(!sink().range(f))return;
    Row r{3,0,f,object,dest,caller};
    copy(r.words.data(),dest,48);
    copy(r.words.data()+12,object+0x38,36);
    sink().add(r);
}
inline void project(U object,U dest,U caller) {
    const U f=frame();if(!sink().range(f))return;
    Row r{4,0,f,object,dest,caller};
    copy(r.words.data(),dest,64);
    copy(r.words.data()+16,object+0x98,36);
    sink().add(r);
}
inline void context(U pointer,U caller) {
    const U f=frame();if(!sink().range(f))return;
    Row r{5,0,f,pointer,caller};
    copy(r.words.data(),pointer+0x6db0,48);copy(r.words.data()+12,pointer+0x6e70,64);
    sink().add(r);
}
}
