#include "orc_ped_ref.h"
#include "orc_path.h"
#include "orc_material_texture_override.h"
#include "orc_cursor_patches.h"
#include "orc_skin_ini_path_cache.h"
#include "orc_weapon_audio_cache_policy.h"
#include "orc_weapon_audio_decode_queue.h"
#include "orc_random_pick.h"
#include "orc_weapon_metadata_cache.h"
#include "orc_weapon_render_policy.h"
#include "orc_weapon_gunflash_state.h"
#include "orc_silentpatch_compat_policy.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <set>

using namespace std::chrono_literals;

static std::atomic<bool> started{false}, releaseDecode{false};
static bool DecodeFake(const char* path, OrcAudioPcm& out, std::string* error) {
    if (std::string(path) == "old") {
        started = true;
        while (!releaseDecode.load()) std::this_thread::sleep_for(1ms);
    }
    if (std::string(path) == "bad") { *error = "bad sample"; return false; }
    out.samples = {1.f, 0.f}; out.sampleRate = 44100; out.channels = 1;
    return true;
}

template<class Pred> static void WaitFor(Pred predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 4s;
    while (!predicate()) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

static void TestAudioQueue() {
    OrcAudioDecodeQueue queue(&DecodeFake);
    assert(queue.Enqueue("old"));
    WaitFor([] { return started.load(); });
    assert(!queue.Enqueue("old"));
    for (int i=0; i<64; ++i) assert(queue.Enqueue("pending" + std::to_string(i)));
    assert(!queue.Enqueue("overflow"));
    queue.Invalidate(); // Reject both stale work and the in-flight result.
    assert(queue.Enqueue("new"));
    assert(!queue.Enqueue("new"));
    releaseDecode = true;
    OrcAudioDecodeQueue::Result result;
    WaitFor([&] { return queue.TryPop(result); });
    assert(result.path == "new" && result.ok && result.pcm.samples.size() == 2);
    assert(queue.Enqueue("bad"));
    WaitFor([&] { return queue.TryPop(result); });
    assert(result.path == "bad" && !result.ok && result.error == "bad sample");
    queue.Shutdown();
    assert(!queue.Enqueue("after shutdown"));
    assert(!queue.TryPop(result));
}

static void TestMissingPresetRetry() {
    OrcWeaponSkinIniPathState state;
    bool present = false; int calls = 0;
    const auto probe = [&] { ++calls; return present ? std::string("player.ini") : std::string{}; };
    assert(state.Resolve(100, 750, probe).empty() && calls == 1);
    present = true;
    assert(state.Resolve(849, 750, probe).empty() && calls == 1);
    assert(state.Resolve(850, 750, probe) == "player.ini" && calls == 2);
    assert(state.Resolve(2000, 750, probe) == "player.ini" && calls == 2);
    OrcWeaponSkinIniPathState wrap;
    present = false;
    assert(wrap.Resolve(0xffffff00u, 750, probe).empty());
    present = true;
    assert(wrap.Resolve(0x1eeu, 750, probe) == "player.ini");
}

static void TestAudioEviction() {
    struct Entry { unsigned id; unsigned lastUse; };
    std::unordered_map<std::string, Entry> cache{{"active",{1,1}}, {"old",{2,2}}, {"new",{3,3}}};
    const auto pinned = [](unsigned id) { return id == 1; };
    auto oldest = OrcOldestUnpinnedAudioBuffer(cache.begin(), cache.end(), pinned);
    assert(oldest != cache.end() && oldest->first == "old");
    cache.erase(oldest);
    oldest = OrcOldestUnpinnedAudioBuffer(cache.begin(), cache.end(), pinned);
    assert(oldest != cache.end() && oldest->first == "new");
    cache.erase(oldest);
    assert(OrcOldestUnpinnedAudioBuffer(cache.begin(), cache.end(), pinned) == cache.end());
}

static void TestExistingPolicies() {
    assert(OrcIsSafeWindowsFileStem("male_01"));
    assert(OrcIsSafeWindowsFileStem("some.model"));
    assert(!OrcIsSafeWindowsFileStem("../outside"));
    assert(!OrcIsSafeWindowsFileStem("foo:stream"));
    assert(!OrcIsSafeWindowsFileStem("CON"));
    assert(!OrcIsSafeWindowsFileStem("com1.ext"));
    assert(!OrcIsSafeWindowsFileStem("file."));
    assert(!OrcIsSafeWindowsFileStem(""));
    assert(!OrcIsSafeWindowsFileStem("CON .txt"));
    assert(OrcSameAvailableFileSnapshot({OrcFilePresence::Missing, 0}, {OrcFilePresence::Missing, 0}));
    assert(!OrcSameAvailableFileSnapshot({OrcFilePresence::Missing, 0}, {OrcFilePresence::Present, 10}));
    assert(!OrcSameAvailableFileSnapshot({OrcFilePresence::Unavailable, 0}, {OrcFilePresence::Unavailable, 0}));
    assert(!OrcSameAvailableFileSnapshot({OrcFilePresence::Present, 1}, {OrcFilePresence::Present, 2}));
    int value=2;
    assert(OrcRestoreOwnedDrawValue(value, 2, 1) && value == 1);
    value=3; // A different callback changed the temporary value.
    assert(!OrcRestoreOwnedDrawValue(value, 2, 1) && value == 3);
    const std::vector<int> pool{0,1,2,3};
    for(int seed=0; seed<1000; ++seed) {
        std::srand(seed);
        OrcRandomNoRepeatPickState state;
        std::unordered_map<std::string,int> a;
        std::set<int> seen;
        for(int i=0;i<4;i++) {
            auto k=std::to_string(i); auto v=OrcRandomNoRepeatPickSticky(state,a,k,pool);
            assert(v>=0 && v<4); assert(seen.insert(v).second);
            assert(OrcRandomNoRepeatPickSticky(state,a,k,pool)==v);
        }
        auto free=a.at("1"); OrcRandomNoRepeatEraseChoice(state,a,"1");
        assert(OrcRandomNoRepeatPickSticky(state,a,"replacement",pool)==free);
        auto v=OrcRandomNoRepeatPickSticky(state,a,"new",{8,9}); assert(v==8 || v==9);
        OrcSequentialPickState seq; a.clear(); for(int i=0;i<4;i++) assert(OrcSequentialPickSticky(seq,a,std::to_string(i),pool)==i);
        OrcSequentialEraseChoice(seq,a,"2"); assert(OrcSequentialPickSticky(seq,a,"replacement",pool)==2);
        assert(OrcSequentialPickSticky(seq,a,"",pool)==-2); assert(OrcRandomNoRepeatPickSticky(state,a,"new",{})==-2);
    }
    OrcWeaponModelTypeCache metadata; metadata.Rebuild({1,2,3},{0,10,10,30},{0,40,30,50});
    assert(metadata.FindType(10)==1 && metadata.FindType(30)==3 && metadata.FindType(50)==3 && metadata.FindType(999)==0);
    OrcHeldStockDrawPass pass; int calls=0;
    assert(!pass.TryReplace([&]{++calls;return false;})); assert(!pass.TryReplace([&]{++calls;return true;})); assert(calls==1);
    static_assert(OrcSelectSilentPatchFrontEndBindingAction(0xE8,kOrcGtaFrontEndOperandAddress)==OrcSilentPatchFrontEndBindingAction::Stabilize);
    static_assert(OrcSelectSilentPatchFrontEndBindingAction(0x00,kOrcGtaFrontEndOperandAddress)==OrcSilentPatchFrontEndBindingAction::Reject);
    static_assert(OrcSelectWeaponCloneRenderContract(OrcWeaponCloneUsage::HeldReplacement)==OrcWeaponCloneRenderContract::DefaultAtomicCallback);
    static_assert(OrcGunflashAlphaForProgress(10,10,255)==255);
    struct Frame { Frame* parent; bool gunflash; } root{nullptr,false}, child{&root,true}, leaf{&child,false};
    auto valid=[](Frame*){return true;}; auto gun=[](Frame* f){return f->gunflash;}; auto parent=[](Frame* f){return f->parent;};
    assert(OrcClassifyBodyAttachmentFramePath(&leaf,valid,gun,parent)==OrcBodyAttachmentFrameClass::Gunflash);
    root.parent=&leaf; assert(OrcClassifyBodyAttachmentFramePath(&leaf,valid,gun,parent)==OrcBodyAttachmentFrameClass::Invalid);
}

static void TestCursorPatches() {
    using Patches = OrcCursorPatches;
    Patches patches;
    std::array<Patches::Bytes, Patches::Sites.size()> memory{};
    auto index = [](std::uintptr_t address) {
        for (std::size_t i = 0; i < Patches::Sites.size(); ++i)
            if (Patches::Sites[i].address == address) return i;
        assert(false); return std::size_t{0};
    };
    for (std::size_t i = 0; i < memory.size(); ++i) memory[i] = Patches::Sites[i].original;
    auto read = [&](std::uintptr_t addr, Patches::Bytes& bytes, std::size_t) {
        bytes = memory[index(addr)]; return true;
    };
    auto validMouseCall = [](std::uintptr_t, const Patches::Bytes&) { return false; };
    auto replace = [&](std::uintptr_t addr, const Patches::Bytes& expected,
                       const Patches::Bytes& desired, std::size_t count) {
        auto& current = memory[index(addr)];
        assert(current == expected);
        for (std::size_t i = 0; i < count; ++i) current[i] = desired[i];
        return count;
    };
    auto partial = [&](std::uintptr_t addr, const Patches::Bytes& expected,
                       const Patches::Bytes& desired, std::size_t count) {
        return replace(addr, expected, desired, index(addr) == 1 ? 2 : count);
    };
    assert(patches.Acquire(read, partial, validMouseCall) == Patches::AcquireResult::WriteFailed);
    assert(patches.HasWrites());
    auto restored = patches.Release(read, replace);
    assert(!restored.pending && !restored.changedByOther && !patches.HasWrites());
    for (std::size_t i = 0; i < memory.size(); ++i) assert(memory[i] == Patches::Sites[i].original);
    assert(patches.Acquire(read, replace, validMouseCall) == Patches::AcquireResult::Acquired);
    memory[1][0] = 0xCC; // Foreign hook must not be overwritten on release.
    restored = patches.Release(read, replace);
    assert(!restored.pending && restored.changedByOther && memory[1][0] == 0xCC);
    memory[1] = Patches::Sites[1].original;
    auto overreported = [&](std::uintptr_t addr, const Patches::Bytes& expected,
                           const Patches::Bytes& desired, std::size_t count) {
        replace(addr, expected, desired, count);
        return count + 1;
    };
    assert(patches.Acquire(read, overreported, validMouseCall) == Patches::AcquireResult::WriteFailed);
    restored = patches.Release(read, replace);
    assert(!restored.pending && !restored.changedByOther && !patches.HasWrites());
}

// Model RenderWare's setter: retain new texture, release former texture.
struct TestTexture { int refs = 1; };
struct TestMaterial { TestTexture* texture; int refs = 1; };
struct TestTextureOps {
    using Material = TestMaterial;
    using Texture = TestTexture;
    static inline TestTexture* failPin = nullptr;
    static bool PinMaterial(Material* m) { ++m->refs; return true; }
    static bool PinTexture(Texture* t) {
        if (t == failPin) return false;
        ++t->refs; return true;
    }
    static Texture* Current(Material* m) { return m->texture; }
    static bool Set(Material* m, Texture* t) {
        if (t) ++t->refs;
        if (m->texture) --m->texture->refs;
        m->texture = t; return true;
    }
    static void UnpinTexture(Texture* t) { assert(t->refs > 0); --t->refs; }
    static void UnpinMaterial(Material* m) {
        assert(m->refs > 0);
        if (--m->refs == 0 && m->texture) UnpinTexture(m->texture);
    }
};
static void TestMaterialTextureOverride() {
    TestTexture stock, outerTex, innerTex, foreign;
    TestMaterial m{&stock}; ++stock.refs; // Dictionary + material.
    using Entry = OrcMaterialTextureOverride<TestTextureOps>;
    Entry outer;
    assert(outer.Begin(&m, &outerTex));
    assert(m.texture == &outerTex && m.refs == 2 && stock.refs == 2 && outerTex.refs == 3);
    Entry moved(std::move(outer));
    outer.End(); // A vector relocation must transfer, not duplicate ownership.
    assert(m.texture == &outerTex && m.refs == 2);
    outer = std::move(moved);
    moved.End();
    outer.SetActive(false);
    assert(m.texture == &stock);
    Entry inner;
    assert(inner.Begin(&m, &innerTex));
    assert(m.texture == &innerTex);
    inner.End();
    assert(m.texture == &stock && innerTex.refs == 1);
    outer.SetActive(true);
    assert(m.texture == &outerTex);
    // A real setter from another renderer must not be overwritten on cleanup.
    TestTextureOps::Set(&m, &foreign);
    outer.End();
    assert(m.texture == &foreign && m.refs == 1 && stock.refs == 1 && outerTex.refs == 1 && foreign.refs == 2);
    outer.End(); // Idempotent.
    assert(foreign.refs == 2);
    TestTextureOps::failPin = &outerTex;
    assert(!outer.Begin(&m, &outerTex));
    assert(m.texture == &foreign && m.refs == 1 && foreign.refs == 2 && outerTex.refs == 1);
    TestTextureOps::failPin = nullptr;
    assert(outer.Begin(&m, &outerTex));
    TestTextureOps::UnpinMaterial(&m); // Game drops geometry's material while drawing.
    assert(m.refs == 1);
    outer.End();
    assert(m.refs == 0 && foreign.refs == 1 && outerTex.refs == 1);
}

int main() {
    static_assert(OrcPedRefMayBeLive(0) && OrcPedRefMayBeLive(0x100));
    static_assert(OrcPedPoolIndex(0x1000, 0x1000, 0x7c4, 3) == 0);
    static_assert(OrcPedPoolIndex(0x17c4, 0x1000, 0x7c4, 3) == 1);
    static_assert(OrcPedPoolIndex(0x1f88, 0x1000, 0x7c4, 3) == 2);
    static_assert(OrcPedPoolIndex(0x1001, 0x1000, 0x7c4, 3) == -1);
    static_assert(OrcPedPoolIndex(0x0fff, 0x1000, 0x7c4, 3) == -1);
    static_assert(OrcPedPoolIndex(0x274c, 0x1000, 0x7c4, 3) == -1);
    static_assert(OrcPedPoolIndex(UINTPTR_MAX, 0x1000, 1, 3) == -1);
    static_assert(OrcPedPoolIndex(0x1000, 0x1000, 0, 3) == -1);
    static_assert(OrcPedPoolIndex(0x1000, 0x1000, 0x7c4, 0) == -1);
    static_assert(OrcLivePedRefFromSlot(0, 0) == 0);
    static_assert(OrcLivePedRefFromSlot(2, 3) == 0x203);
    static_assert(OrcLivePedRefFromSlot(1, 0x81) == -1);
    static_assert(OrcLivePedRefFromSlot(-1, 0) == -1);
    static_assert(OrcLivePedRefFromSlot(INT_MAX, 0) == -1);
    static_assert(!OrcPedRefMayBeLive(kOrcInvalidPedRef) && !OrcPedRefMayBeLive(0x80) && !OrcPedRefMayBeLive(0x180));
    static_assert(OrcAudioCacheHasRoom(0,0,kOrcAudioBufferMaxBytes));
    static_assert(!OrcAudioCacheHasRoom(kOrcAudioBufferMaxBytes,1,1));
    static_assert(!OrcAudioCacheHasRoom(0,kOrcAudioBufferMaxEntries,0));
    static_assert(!OrcAudioCacheHasRoom(0,0,kOrcAudioBufferMaxBytes+1));
    TestMaterialTextureOverride(); TestCursorPatches(); TestMissingPresetRetry(); TestAudioQueue(); TestAudioEviction(); TestExistingPolicies();
    std::cout << "OrcOutFit runtime policy tests passed\n";
}
