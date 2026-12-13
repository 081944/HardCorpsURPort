// HCU D3D interception. Originals still allocate UP buffers and flush state;
// native mode submits their state to Vulkan and disables Xenos rasterization.
// The design follows RaymanOriginsRecomp's D3D capture; offsets and ABI below
// are verified against HCU's generated PPC, not copied from Rayman's device.
#include "d3d_capture.h"
#include "guest_memory.h"
#include "hcu_paths.h"
#include "native_backend.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <vector>

REXCVAR_DEFINE_BOOL(hcu_d3d_capture, false, "HCU", "Observe D3D calls; touch captures/dump_now for one frame");

namespace hcu::d3d {
namespace {
constexpr uint32_t kStateBegin = 0x480, kStateEnd = 0x3700;
constexpr uint32_t kVS = 12872, kPS = 12868, kIB = 12612, kDecl = 11992;
constexpr uint64_t kFileLimit = 512ull << 20;
constexpr uint32_t kResourceLimit = 32u << 20;
rex::memory::Memory* memory = nullptr;
std::mutex mutex;
std::atomic<bool> enabled{false};
FILE* dump = nullptr;
uint64_t frame = 0, bytesWritten = 0;
uint32_t sequence = 0, rejected = 0;
bool failed = false;
std::filesystem::path partialPath, finalPath;
std::filesystem::file_time_type lastTrigger{};

struct Shader {
  uint64_t hash;
  bool vertex;
  std::vector<uint8_t> container;
};
std::map<uint32_t, Shader> shaders;
std::map<std::pair<uint64_t, bool>, std::vector<uint8_t>> containers;
std::map<std::pair<uint32_t, uint32_t>, uint64_t> memoryVersions;
std::array<uint32_t, 7> calls{};
uint32_t unknown = 0;

bool Readable(uint32_t address, uint32_t size, bool physical = false) {
  if (!memory || !size || uint64_t(address) + size > (physical ? 0x20000000ull : 0x100000000ull)) return false;
  auto* heap = physical ? memory->GetPhysicalHeap() : memory->LookupHeap(address);
  if (!heap || uint64_t(address) + size > uint64_t(heap->heap_base()) + heap->heap_size()) return false;
  return (int(heap->QueryRangeAccess(address, address + size - 1)) & int(rex::memory::PageAccess::kReadOnly)) != 0;
}

const uint8_t* Virtual(uint32_t address, uint32_t size) {
  return Readable(address, size) ? memory->TranslateVirtual<const uint8_t*>(address) : nullptr;
}
uint32_t Word(uint32_t address) {
  auto* p = Virtual(address, 4);
  return p ? LoadBE32(p, 0) : 0;
}
uint32_t Physical(uint32_t address) {
  return address < 0x20000000 ? address : memory->GetPhysicalAddress(address);
}

using Bytes = std::vector<uint8_t>;
template <typename T> void Put(Bytes& out, T v) {
  static_assert(std::endian::native == std::endian::little);
  const auto* p = reinterpret_cast<const uint8_t*>(&v);
  out.insert(out.end(), p, p + sizeof(v));
}
void Append(Bytes& out, const uint8_t* p, size_t count) {
  out.insert(out.end(), p, p + count);
}
void Write(const char tag[5], const Bytes& data) {
  if (!dump || failed) return;
  if (bytesWritten + 8 + data.size() > kFileLimit) { failed = true; return; }
  uint32_t size = uint32_t(data.size());
  if (std::fwrite(tag, 1, 4, dump) != 4 || std::fwrite(&size, 4, 1, dump) != 1 ||
      (!data.empty() && std::fwrite(data.data(), 1, size, dump) != size)) failed = true;
  bytesWritten += 8 + size;
}

void RecordContainer(uint32_t object, bool vertex, Bytes container) {
  if (!object || container.empty()) return;
  uint64_t hash = XXH3_64bits(container.data(), container.size());
  std::lock_guard lock(mutex);
  if(hcu::native_backend::Enabled() && !containers.contains({hash,vertex})) {
    char name[64];std::snprintf(name,sizeof(name),"%016llX_%s.bin",(unsigned long long)hash,vertex?"vs":"ps");
    auto path=hcu::android::kRoot/"cache/native_renderer/containers"/name;
    if(auto* file=std::fopen(path.c_str(),"wb")) {std::fwrite(container.data(),1,container.size(),file);std::fclose(file);}
  }
  containers[{hash, vertex}] = container;
  shaders[object] = {hash, vertex, std::move(container)};
}
Bytes Container(uint32_t function, bool vertex) {
  const auto* h = Virtual(function, 16);
  if (!h || (LoadBE32(h, 0) & 0xFFFFFF01u) != (0x102A1100u | uint32_t(vertex))) return {};
  const uint32_t vs = LoadBE32(h, 4), ps = LoadBE32(h, 8);
  if (vs < 16 || vs > 0x10000 || !ps || ps > 0x100000) return {};
  const auto* p = Virtual(function, vs + ps);
  return p ? Bytes(p, p + vs + ps) : Bytes{};
}
Bytes RegisteredContainer(uint32_t object, uint32_t physical, bool vertex) {
  auto* h = Virtual(object + (vertex ? 872 : 40), 16);
  if (!h || (LoadBE32(h, 0) & 0xFFFFFF01u) != (0x102A1100u | uint32_t(vertex))) return {};
  uint32_t vs = LoadBE32(h, 4), ps = LoadBE32(h, 8);
  if (vs < 16 || vs > 0x10000 || !ps || ps > 0x100000) return {};
  auto* v = Virtual(object + (vertex ? 872 : 40), vs);
  uint32_t pa = Physical(physical);
  if (!v || !Readable(pa, ps, true)) return {};
  Bytes out(v, v + vs);
  Append(out, memory->physical_membase() + pa, ps);
  return out;
}

void SaveMemory(uint32_t pa, uint32_t size) {
  if(!dump) return;
  if (!size) return;
  if (size > kResourceLimit || !Readable(pa, size, true)) { ++rejected; return; }
  auto* p = memory->physical_membase() + pa;
  uint64_t hash = XXH3_64bits(p, size);
  auto key = std::make_pair(pa, size);
  auto it = memoryVersions.find(key);
  if (it != memoryVersions.end() && it->second == hash) return;
  memoryVersions[key] = hash;
  Bytes data;
  data.reserve(8 + size);
  Put(data, pa); Put(data, size); Append(data, p, size);
  Write("MEM ", data);
}

void SaveFetches(const uint8_t* state, bool vertices = true) {
  // All 32 texture slots and all 16 vertex streams, not Rayman's 16 samplers.
  for (uint32_t v = 80; v < 96; ++v) {
    uint32_t d0 = LoadBE32(state, v * 8), d1 = LoadBE32(state, v * 8 + 4);
    if (vertices && (d0 & 3) == 3) SaveMemory(d0 & 0x1FFFFFFC, ((d1 >> 2) & 0xFFFFFF) * 4);
  }
  for (uint32_t t = 0; t < 32; ++t) {
    auto* p = state + t * 24;
    uint32_t d0 = LoadBE32(p, 0), d1 = LoadBE32(p, 4), d2 = LoadBE32(p, 8), d5 = LoadBE32(p, 20);
    if ((d0 & 3) != 2) continue;
    uint32_t width = (d2 & 0x1FFF) + 1, height = ((d2 >> 13) & 0x1FFF) + 1;
    uint32_t format = d1 & 63;
    if (format == 2 && !(d0 >> 31)) {
      // WMV chroma is 640 pixels wide but each row occupies 768 bytes.
      uint32_t pitch = std::max(((d0 >> 22) & 511) * 32, (width + 31) & ~31u);
      SaveMemory(d1 & 0xFFFFF000, (height - 1) * pitch + width);
      continue;
    }
    // Conservative base-level size, rounded to complete Xenos 32x32-block tiles.
    // Unsupported dimensions/formats remain in state for explicit coverage checks.
    uint32_t block = format == 18 ? 8 : (format == 19 || format == 20) ? 16 :
                     format == 2 ? 16 : (format == 4 || format == 5) ? 32 : 64;
    uint64_t size = uint64_t((width + 127) / 128 * 32) * ((height + 127) / 128 * 32) * block;
    if (size <= kResourceLimit) {
      SaveMemory(d1 & 0xFFFFF000, uint32_t(size));
      if (d5 & 0xFFFFF000) SaveMemory(d5 & 0xFFFFF000, uint32_t(size));
    } else ++rejected;
  }
}

struct Arguments {
  uint32_t source, entry, device;
  std::array<uint32_t, 8> regs;
  std::array<uint32_t, 9> stack;
  double f1, f2;
};
Arguments Args(uint32_t source, uint32_t entry, const PPCContext& ctx) {
  Arguments args{source, entry, ctx.r3.u32,
          {ctx.r3.u32,ctx.r4.u32,ctx.r5.u32,ctx.r6.u32,ctx.r7.u32,ctx.r8.u32,ctx.r9.u32,ctx.r10.u32},
          {}, ctx.f1.f64, ctx.f2.f64};
  if (const auto* stack = Virtual(ctx.r1.u32 + 84, sizeof(args.stack))) {
    for (size_t i = 0; i < args.stack.size(); ++i) args.stack[i] = LoadBE32(stack, i * 4);
  } else {
    for (size_t i = 0; i < args.stack.size(); ++i) args.stack[i] = Word(ctx.r1.u32 + 84 + i * 4);
  }
  return args;
}

Bytes Snapshot(const Arguments& a) {
  ++calls[a.entry];
  if ((!dump || failed) && !hcu::native_backend::Enabled()) return {};
  const auto* state = Virtual(a.device + kStateBegin, kStateEnd-kStateBegin);
  if (!state) { ++rejected; return {}; }
  if (!dump && (a.entry==4 || a.entry==5)) {
    // As in the capture record, f1 occupies r7 and stencil follows in r8.
    const uint8_t* rect = a.entry==5 ? Virtual(a.regs[2],64) : nullptr;
    hcu::native_backend::SubmitTarget(state,a.entry,a.regs[1],rect,Virtual(a.regs[3],64),a.f1,a.regs[5]);
    return {};
  }
  const uint32_t vs = LoadBE32(state,kVS-kStateBegin), ps = LoadBE32(state,kPS-kStateBegin);
  const uint32_t ib = LoadBE32(state,kIB-kStateBegin);
  auto hashOf = [](uint32_t object) { auto it=shaders.find(object); return it==shaders.end()?0ull:it->second.hash; };
  uint64_t vh=hashOf(vs), ph=hashOf(ps);
  if (a.entry < 4 && (!vh || !ph)) ++unknown;
  const bool readIB = ib && (dump || a.entry == 0);
  uint32_t ibFlags=readIB?Word(ib):0, ibAddress=readIB?Word(ib+24):0;
  uint32_t decl=LoadBE32(state,kDecl-kStateBegin), count=decl?Word(decl+24):0;
  uint32_t declSize=count>0&&count<=64?52+count*12:0;
  auto* declData=declSize?Virtual(decl,declSize):nullptr;
  if(!declData) declSize=0;
  // Draw consumes the borrowed state synchronously. UP must retain its Begin
  // snapshot until the guest has filled the returned vertex/index buffers.
  if (!dump && a.entry < 2) {
    hcu::native_backend::SubmitDraw({state, a.entry, a.regs[1], a.regs[2], a.regs[3], a.regs[4],
                                     vh, ph, ibFlags, ibAddress, nullptr, declData, declSize});
    return {};
  }
  if (dump && a.entry == 0 && ibAddress) {
    uint32_t size=(ibFlags&0x80000000)?4:2;
    uint64_t start=uint64_t(Physical(ibAddress))+uint64_t(a.regs[3])*size;
    uint64_t bytes=uint64_t(a.regs[4])*size;
    if(start<0x20000000 && bytes<=kResourceLimit) SaveMemory(uint32_t(start),uint32_t(bytes));
  }
  if (dump && a.entry < 4) SaveFetches(state,a.entry<2);
  Bytes data;
  data.reserve(140 + kStateEnd - kStateBegin + declSize + 6 * 68);
  Put(data, uint32_t(0)); Put(data,a.source); Put(data,a.entry); Put(data,a.device);
  for(auto r:a.regs) Put(data,r);
  for(auto r:a.stack) Put(data,r);
  Put(data,a.f1); Put(data,a.f2); Put(data,vh); Put(data,ph);
  Put(data,ib); Put(data,ibFlags); Put(data,ibAddress);
  Put(data,decl); Put(data,declSize); Put(data,kStateEnd-kStateBegin);
  Append(data,state,kStateEnd-kStateBegin);
  if(declSize) Append(data,declData,declSize);
  // Clear/resolve pointer arguments copied before the guest mutates them.
  // UP wrappers are mapped separately; raw arguments and begin/end are retained.
  for(uint32_t r=2;r<8;++r) {
    auto* p=dump?Virtual(a.regs[r],64):nullptr;
    Put(data,uint32_t(p?64:0));
    if(p) Append(data,p,64);
  }
  return data;
}
void Commit(Bytes data, uint32_t entry) {
  if(data.empty()) return;
  if(hcu::native_backend::Enabled()) hcu::native_backend::Submit(data.data(),uint32_t(data.size()));
  std::memcpy(data.data(), &sequence, 4); ++sequence;
  Write(entry==4?"CLER":entry==5?"RSLV":entry==6?"FLUS":"DRAW",data);
}
struct Deferred {
  Bytes record;
  uint32_t entry, vertexAddress, vertexBytes, indexAddress, indexBytes;
};
std::map<uint32_t, Deferred> deferred;
void FlushDeferredUnlocked(uint32_t device = 0) {
  for(auto it=deferred.begin();it!=deferred.end();) {
    if(device && it->first!=device) { ++it; continue; }
    auto& d=it->second;
    SaveMemory(Physical(d.vertexAddress),d.vertexBytes);
    if(d.indexBytes) SaveMemory(Physical(d.indexAddress),d.indexBytes);
    Commit(std::move(d.record),d.entry);
    it=deferred.erase(it);
  }
}
void FlushDeferred(uint32_t device) {
  if(!enabled.load(std::memory_order_relaxed)) return;
  std::lock_guard lock(mutex);
  FlushDeferredUnlocked(device);
}
void Record(const Arguments& a) {
  if(!enabled.load(std::memory_order_relaxed)) return;
  std::lock_guard lock(mutex);
  FlushDeferredUnlocked(a.device);
  Commit(Snapshot(a),a.entry);
}
void BeginDeferred(const Arguments& a, uint32_t vertices, uint32_t indices) {
  std::lock_guard lock(mutex);
  if((!dump || failed) && !hcu::native_backend::Enabled()) return;
  uint32_t count=a.entry==2?a.regs[2]:a.regs[3];
  uint32_t stride=a.entry==2?a.regs[3]:a.regs[6];
  uint64_t vertexBytes=uint64_t(count)*stride;
  uint64_t indexBytes=a.entry==3?uint64_t(a.regs[4])*((a.regs[5]&4)?4:2):0;
  if(!vertices || !vertexBytes || vertexBytes>kResourceLimit || indexBytes>kResourceLimit ||
     !stride || stride>1020 || stride%4 || (indexBytes&&!indices)) { ++rejected; return; }
  auto data=Snapshot(a);
  if(data.empty()) return;
  // Begin* temporarily substitutes stream 0 only in its emitted packets. Its
  // device shadow is restored before returning, so reconstruct that fetch.
  auto be=[&](size_t offset,uint32_t value) {
    for(uint32_t i=0;i<4;++i) data[offset+i]=uint8_t(value>>(24-i*8));
  };
  be(140+95*8,Physical(vertices)|3);
  be(140+95*8+4,(uint32_t(vertexBytes)/4)<<2);
  data[140+12704-kStateBegin]=uint8_t(stride/4);
  uint32_t flags=(a.regs[5]&4)?0x80000000:0;
  if(a.entry==3) { std::memcpy(data.data()+120,&flags,4); std::memcpy(data.data()+124,&indices,4); }
  deferred[a.device]={std::move(data),a.entry,vertices,uint32_t(vertexBytes),indices,uint32_t(indexBytes)};
}

void Finish() {
  for(const auto& [key,container]:containers) {
    Bytes data; Put(data,key.first); Put(data,uint32_t(key.second));
    Put(data,uint32_t(container.size())); Append(data,container.data(),container.size()); Write("SHDR",data);
  }
  Bytes footer; Put(footer,sequence); Put(footer,rejected); Put(footer,unknown); Write("END ",footer);
  if(std::fclose(dump)!=0) failed=true;
  dump=nullptr;
  std::error_code ec;
  if(!failed) std::filesystem::rename(partialPath,finalPath,ec);
  REXLOG_INFO("HCU D3D capture {}: {} records, {} MiB, {} rejected ranges, {} unknown-shader draws; {}",
              failed||ec?"FAILED":"saved",sequence,bytesWritten>>20,rejected,unknown,finalPath.string());
}
} // namespace

void InitializeCapture(rex::memory::Memory* value) {
  memory=value;
  enabled.store(REXCVAR_GET(hcu_d3d_capture)||hcu::native_backend::Enabled(),std::memory_order_relaxed);
  std::error_code ec;
  std::filesystem::create_directories(hcu::android::kRoot/"captures",ec);
  std::filesystem::create_directories(hcu::android::kRoot/"cache/native_renderer/containers",ec);
  REXLOG_INFO("HCU D3D interception {} ({})",enabled.load()?"enabled":"disabled",hcu::native_backend::Enabled()?"native Vulkan":"Xenos passthrough");
}
void CaptureFrameBoundary() {
  if(!enabled.load(std::memory_order_relaxed)) return;
  std::lock_guard lock(mutex);
  FlushDeferredUnlocked();
  if(hcu::native_backend::Enabled()) hcu::native_backend::Present();
  ++frame;
  if(dump) Finish();
  if(frame%30==0) {
    std::error_code ec;
    auto dir=hcu::android::kRoot/"captures";
    auto when=std::filesystem::last_write_time(dir/"dump_now",ec);
    if(!ec && when!=lastTrigger) {
      lastTrigger=when;
      finalPath=dir/("frame-"+std::to_string(frame+1)+".hcf");
      partialPath=finalPath.string()+".partial";
      dump=std::fopen(partialPath.c_str(),"wb");
      failed=false; sequence=rejected=unknown=0; bytesWritten=0; memoryVersions.clear();
      if(dump) {
        std::fwrite("HCF2",1,4,dump); bytesWritten=4;
        Bytes header; Put(header,uint32_t(2)); Put(header,kStateBegin); Put(header,kStateEnd);
        Put(header,frame+1); Write("HEAD",header);
        REXLOG_INFO("HCU D3D capture starting frame {}",frame+1);
      } else REXLOG_ERROR("HCU D3D capture could not open {}",partialPath.string());
      std::filesystem::remove(dir/"dump_now",ec);
    }
  }
  if(frame%300==0) REXLOG_INFO("HCU D3D frame {}: indexed={}, draw={}, UP={}, indexedUP={}, clear={}, resolve={}, flush={}, shaders={}",
      frame,calls[0],calls[1],calls[2],calls[3],calls[4],calls[5],calls[6],shaders.size());
  calls.fill(0);
}
} // namespace hcu::d3d

using namespace hcu::d3d;
REX_EXTERN(__imp__sub_8254E558);
REX_EXTERN(__imp__sub_8254E370);
REX_EXTERN(__imp__sub_8254E460);
REX_EXTERN(__imp__sub_8254C8B0);
REX_HOOK_RAW(sub_8254E558) {
  auto bytes=enabled.load()?Container(ctx.r3.u32,true):Bytes{};
  __imp__sub_8254E558(ctx,base);
  if(!bytes.empty()) RecordContainer(ctx.r3.u32,true,std::move(bytes));
}
REX_HOOK_RAW(sub_8254E370) {
  auto bytes=enabled.load()?Container(ctx.r3.u32,false):Bytes{};
  __imp__sub_8254E370(ctx,base);
  if(!bytes.empty()) RecordContainer(ctx.r3.u32,false,std::move(bytes));
}
REX_HOOK_RAW(sub_8254E460) {
  uint32_t object=ctx.r3.u32;
  auto bytes=enabled.load()?RegisteredContainer(object,ctx.r4.u32,true):Bytes{};
  __imp__sub_8254E460(ctx,base);
  if(!bytes.empty()) RecordContainer(object,true,std::move(bytes));
}
REX_HOOK_RAW(sub_8254C8B0) {
  uint32_t object=ctx.r3.u32;
  auto bytes=enabled.load()?RegisteredContainer(object,ctx.r4.u32,false):Bytes{};
  __imp__sub_8254C8B0(ctx,base);
  if(!bytes.empty()) RecordContainer(object,false,std::move(bytes));
}

// Capture after the draw's own dirty-state flush, while its buffers still live.
#define HCU_CAPTURE_DRAW(address,kind) \
  REX_EXTERN(__imp__sub_##address); \
  REX_HOOK_RAW(sub_##address) { \
    if(!enabled.load(std::memory_order_relaxed)) { __imp__sub_##address(ctx,base); return; } \
    FlushDeferred(ctx.r3.u32); \
    auto args=Args(0x##address,kind,ctx); \
    __imp__sub_##address(ctx,base); Record(args); \
  }
HCU_CAPTURE_DRAW(82961D68,0)
HCU_CAPTURE_DRAW(82961950,1)

// The caller fills the returned buffers after Begin returns. End is sometimes
// inlined; flush before the next observed D3D operation or frame boundary.
REX_EXTERN(__imp__sub_82960EB0);
REX_HOOK_RAW(sub_82960EB0) {
  if(!enabled.load(std::memory_order_relaxed)) { __imp__sub_82960EB0(ctx,base); return; }
  FlushDeferred(ctx.r3.u32);
  auto args=Args(0x82960EB0,2,ctx);
  __imp__sub_82960EB0(ctx,base);
  BeginDeferred(args,ctx.r3.u32,0);
}
REX_EXTERN(__imp__sub_82961370);
REX_HOOK_RAW(sub_82961370) {
  if(!enabled.load(std::memory_order_relaxed)) { __imp__sub_82961370(ctx,base); return; }
  FlushDeferred(ctx.r3.u32);
  auto args=Args(0x82961370,3,ctx);
  __imp__sub_82961370(ctx,base);
  // BeginIndexedVertices returns the index pointer through r10 and the
  // vertex pointer through the ninth argument (caller stack + 84).
  if(ctx.r3.u32==0) BeginDeferred(args,Word(args.stack[0]),Word(args.regs[7]));
}
REX_EXTERN(__imp__sub_82960EA0);
REX_HOOK_RAW(sub_82960EA0) {
  FlushDeferred(ctx.r3.u32);
  __imp__sub_82960EA0(ctx,base);
}

// These state-changing operations must retain their entry state and pointers.
#define HCU_CAPTURE_BEFORE(address,kind) \
  REX_EXTERN(__imp__sub_##address); \
  REX_HOOK_RAW(sub_##address) { \
    if(enabled.load(std::memory_order_relaxed)) Record(Args(0x##address,kind,ctx)); \
    __imp__sub_##address(ctx,base); \
  }
HCU_CAPTURE_BEFORE(8256C550,4)
HCU_CAPTURE_BEFORE(82569340,5)
HCU_CAPTURE_BEFORE(82567F90,6)

#if defined(HCU_ANIM_DIAGNOSTICS)
// Temporary animation diagnosis: compare the upload bytes with the D3D shadow.
REX_EXTERN(__imp__sub_8254C520);
REX_HOOK_RAW(sub_8254C520) {
  uint32_t device=ctx.r3.u32,first=ctx.r4.u32,count=ctx.r6.u32,source=ctx.r5.u32;
  const auto* p=(first<9 && count>=3 && count<=256)?Virtual(source,count*16):nullptr;
  Bytes upload=p?Bytes(p,p+count*16):Bytes{};
  __imp__sub_8254C520(ctx,base);
  if(!upload.empty()) {
    const auto* shadow=Virtual(device+0x780+first*16,count*16);
    static uint32_t samples=0;
    if(++samples%120==1) {
      bool same=shadow && std::memcmp(upload.data(),shadow,upload.size())==0;
      bool articulated=count>=6 && std::memcmp(upload.data(),upload.data()+48,48)!=0;
      REXLOG_INFO("HCU ANIM upload frame={} first={} count={} src={:08X} matches={} articulated={} words={:08X}/{:08X}/{:08X}",frame,first,count,source,same,articulated,
        hcu::LoadBE32(upload.data(),0),hcu::LoadBE32(upload.data(),16),hcu::LoadBE32(upload.data(),32));
    }
  }
}
REX_EXTERN(__imp__sub_8255F338);
REX_HOOK_RAW(sub_8255F338) {
  static uint32_t samples=0;
  if(enabled.load() && ++samples%120==1)
    REXLOG_INFO("HCU ANIM direct frame={} first={} count={} source={:08X}",frame,ctx.r4.u32,ctx.r6.u32,ctx.r5.u32);
  __imp__sub_8255F338(ctx,base);
}
#endif


