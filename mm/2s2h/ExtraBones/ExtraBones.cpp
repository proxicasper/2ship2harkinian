#include "ExtraBones.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/type/Blob.h>
#include "2s2h/resource/type/Skeleton.h"
#include "2s2h/Enhancements/FrameInterpolation/FrameInterpolation.h"
#include <fast/interpreter.h>

extern "C" {
#include "functions.h"
#include "macros.h"
#include "variables.h"
Gfx* ResourceMgr_LoadGfxByName(const char* path);
int ResourceMgr_OTRSigCheck(char* imgData);
}

namespace {

struct ExtraBone {
    s16 parent;
    Vec3s pos;
    Vec3s rest;
    std::string displayListPath;
    Gfx* displayList = nullptr;
};

struct ExtraSkeleton {
    std::vector<ExtraBone> bones;
};

struct ExtraAnimation {
    u16 boneCount;
    u16 frameCount;
    std::vector<s16> rotations;
};

struct BoneDrawState {
    void** skeleton;
    std::shared_ptr<ExtraSkeleton> extras;
    std::vector<Vec3s> rotations;
    Mtx* matrices;        // the new bones' slots
    Mtx* limbMatrices;    // rigid skeletons: one slot per game limb, filled while drawing
    s32 gameLimbs;
};

// The new bones' rotations that go with one of the game's frame tables (a SkelAnime's joint or
// morph table, or a blend buffer). Every load, copy and blend the game applies to a frame table
// is applied here too, so new bones follow the same morphs, walk/run blends and upper-body
// copies as the body. Without data (an animation with no _extra) the bones are at rest.
struct FrameTable {
    bool hasData = false;
    std::vector<Vec3s> rotations;
};

std::unordered_map<std::string, std::shared_ptr<ExtraSkeleton>> sSkeletons;
std::unordered_map<std::string, std::shared_ptr<ExtraAnimation>> sAnimations;
std::vector<BoneDrawState> sDraws;
std::unordered_map<const Vec3s*, FrameTable> sTables;
// Every live animation player and its skeleton's resource path.
std::unordered_map<SkelAnime*, std::string> sSkelAnimes;

std::string StripOtr(const std::string& path) {
    static const std::string sOtr = "__OTR__";
    return path.starts_with(sOtr) ? path.substr(sOtr.length()) : path;
}

// The blob's bytes, or empty if the archives have no such resource.
std::vector<uint8_t> ReadBlob(const std::string& path) {
    auto manager = Ship::Context::GetRawInstance()->GetResourceManager();
    if (!manager->GetArchiveManager()->HasFile(path)) {
        return {};
    }
    auto blob = std::dynamic_pointer_cast<Ship::Blob>(manager->LoadResource(path));
    return blob != nullptr ? blob->Data : std::vector<uint8_t>{};
}

class Reader {
  public:
    explicit Reader(const std::vector<uint8_t>& data) : mData(data) {
    }
    bool Has(size_t count) const {
        return mOffset + count <= mData.size();
    }
    template <typename T> T Read() {
        T value{};
        if (Has(sizeof(T))) {
            std::memcpy(&value, mData.data() + mOffset, sizeof(T));
        }
        mOffset += sizeof(T);
        return value;
    }
    std::string ReadString() {
        uint32_t length = Read<uint32_t>();
        if (!Has(length)) {
            mOffset = mData.size() + 1;
            return {};
        }
        std::string text(reinterpret_cast<const char*>(mData.data() + mOffset), length);
        mOffset += length;
        return text;
    }
    bool Ok() const {
        return mOffset <= mData.size();
    }

  private:
    const std::vector<uint8_t>& mData;
    size_t mOffset = 0;
};

std::shared_ptr<ExtraSkeleton> LoadSkeleton(const std::string& skeletonPath) {
    auto found = sSkeletons.find(skeletonPath);
    if (found != sSkeletons.end()) {
        return found->second;
    }
    std::shared_ptr<ExtraSkeleton> result;
    auto data = ReadBlob(skeletonPath + "_extra");
    Reader reader(data);
    if (data.size() >= 8 && std::memcmp(data.data(), "XBN1", 4) == 0) {
        reader.Read<uint32_t>();
        uint32_t count = reader.Read<uint32_t>();
        auto extras = std::make_shared<ExtraSkeleton>();
        for (uint32_t i = 0; i < count && reader.Ok() && count <= 256; i++) {
            ExtraBone bone;
            bone.parent = reader.Read<s16>();
            bone.pos.x = reader.Read<s16>();
            bone.pos.y = reader.Read<s16>();
            bone.pos.z = reader.Read<s16>();
            bone.rest.x = reader.Read<s16>();
            bone.rest.y = reader.Read<s16>();
            bone.rest.z = reader.Read<s16>();
            bone.displayListPath = StripOtr(reader.ReadString());
            // An extra parent must be listed earlier, so the draw can't loop.
            if (bone.parent < 0 && -(bone.parent + 1) >= (s32)i) {
                break;
            }
            extras->bones.push_back(bone);
        }
        if (reader.Ok() && extras->bones.size() == count) {
            for (auto& bone : extras->bones) {
                if (!bone.displayListPath.empty() &&
                    Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->HasFile(
                        bone.displayListPath)) {
                    bone.displayList = ResourceMgr_LoadGfxByName(bone.displayListPath.c_str());
                }
            }
            result = extras;
        }
    }
    sSkeletons[skeletonPath] = result;
    return result;
}

std::shared_ptr<ExtraAnimation> LoadAnimation(const std::string& animationPath, size_t boneCount) {
    auto found = sAnimations.find(animationPath);
    if (found == sAnimations.end()) {
        std::shared_ptr<ExtraAnimation> result;
        auto data = ReadBlob(animationPath + "_extra");
        Reader reader(data);
        if (data.size() >= 8 && std::memcmp(data.data(), "XBA1", 4) == 0) {
            reader.Read<uint32_t>();
            auto animation = std::make_shared<ExtraAnimation>();
            animation->boneCount = reader.Read<u16>();
            animation->frameCount = reader.Read<u16>();
            size_t values = (size_t)animation->boneCount * animation->frameCount * 3;
            if (animation->frameCount > 0 && reader.Has(values * sizeof(s16))) {
                animation->rotations.resize(values);
                for (size_t i = 0; i < values; i++) {
                    animation->rotations[i] = reader.Read<s16>();
                }
                result = animation;
            }
        }
        found = sAnimations.emplace(animationPath, result).first;
    }
    // Animation data made for a different set of extra bones is ignored (0 = any).
    if (found->second != nullptr && boneCount != 0 && found->second->boneCount != boneCount) {
        return nullptr;
    }
    return found->second;
}

// The skeleton's animation players inside `actor`, lowest address first (Player: the main
// body, then the upper body).
std::vector<SkelAnime*> FindSkelAnimes(void** skeleton, Actor* actor, std::string* path) {
    std::vector<SkelAnime*> found;
    if (actor == nullptr) {
        return found;
    }
    for (const auto& [skelAnime, skeletonPath] : sSkelAnimes) {
        uintptr_t address = (uintptr_t)skelAnime;
        if (address < (uintptr_t)actor || address >= (uintptr_t)actor + 0x4000 ||
            skelAnime->skeleton != skeleton) {
            continue;
        }
        if (found.empty() || address < (uintptr_t)found.front()) {
            *path = skeletonPath;
        }
        found.push_back(skelAnime);
    }
    std::sort(found.begin(), found.end());
    return found;
}

s16 LerpAngle(s16 from, s16 to, f32 weight) {
    return (s16)(from + (s16)(to - from) * weight);
}

// The new bones of the skeleton a frame table belongs to (via its SkelAnime), if known.
std::shared_ptr<ExtraSkeleton> TableSkeleton(const Vec3s* table) {
    for (const auto& [skelAnime, skeletonPath] : sSkelAnimes) {
        if (skelAnime->jointTable == table || skelAnime->morphTable == table) {
            return LoadSkeleton(skeletonPath);
        }
    }
    return nullptr;
}

// A bone's resting rotation (zero when the skeleton is unknown).
Vec3s Rest(const std::shared_ptr<ExtraSkeleton>& extras, size_t bone) {
    if (extras == nullptr || bone >= extras->bones.size()) {
        return Vec3s{ 0, 0, 0 };
    }
    return extras->bones[bone].rest;
}

// The game limb an extra bone ultimately hangs from.
s32 GameAncestor(const ExtraSkeleton& extras, size_t bone) {
    s16 parent = extras.bones[bone].parent;
    while (parent < 0) {
        parent = extras.bones[-(parent + 1)].parent;
    }
    return parent;
}

void DrawBone(PlayState* play, const BoneDrawState& state, size_t bone, Gfx** gfx) {
    const ExtraBone& extra = state.extras->bones[bone];
    Vec3f pos = { (f32)extra.pos.x, (f32)extra.pos.y, (f32)extra.pos.z };
    Vec3s rot = state.rotations[bone];

    Matrix_Push();
    Matrix_TranslateRotateZYX(&pos, &rot);
    // Every extra bone gets its matrix slot, so new meshes can use any of them.
    Mtx* matrix = &state.matrices[bone];
    Matrix_ToMtx(matrix);
    if (extra.displayList != nullptr) {
        gSPMatrix((*gfx)++, matrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList((*gfx)++, extra.displayList);
    }
    for (size_t child = bone + 1; child < state.extras->bones.size(); child++) {
        if (state.extras->bones[child].parent == -(s16)(bone + 1)) {
            DrawBone(play, state, child, gfx);
        }
    }
    Matrix_Pop();
}

} // namespace

extern "C" s32 ExtraBones_Begin(void** skeleton, Vec3s* jointTable, Actor* actor) {
    BoneDrawState state = { skeleton, nullptr, {}, nullptr, nullptr, 0 };
    std::string path;
    std::vector<SkelAnime*> players = FindSkelAnimes(skeleton, actor, &path);
    if (!players.empty()) {
        state.extras = LoadSkeleton(path);
        state.gameLimbs = players.front()->limbCount - 1;
    }
    if (state.extras != nullptr) {
        size_t count = state.extras->bones.size();
        state.rotations.resize(count);
        // The table being drawn (actors may draw a copy of their joint table), else the main one.
        auto table = sTables.find(jointTable);
        if (table == sTables.end()) {
            table = sTables.find(players.front()->jointTable);
        }
        bool hasData = table != sTables.end() && table->second.hasData;
        for (size_t bone = 0; bone < count; bone++) {
            state.rotations[bone] = hasData && bone < table->second.rotations.size()
                                        ? table->second.rotations[bone]
                                        : state.extras->bones[bone].rest;
        }
    }
    sDraws.push_back(state);
    return state.extras != nullptr ? (s32)state.extras->bones.size() : 0;
}

extern "C" void ExtraBones_BeginRigid(PlayState* play, Gfx** gfx) {
    if (sDraws.empty() || sDraws.back().extras == nullptr || sDraws.back().gameLimbs <= 0) {
        return;
    }
    BoneDrawState& state = sDraws.back();
    size_t slots = (size_t)state.gameLimbs + state.extras->bones.size();
    state.limbMatrices = (Mtx*)GRAPH_ALLOC(play->state.gfxCtx, slots * sizeof(Mtx));
    state.matrices = state.limbMatrices + state.gameLimbs;
    gSPSegment((*gfx)++, 0x0D, (uintptr_t)state.limbMatrices);
}

extern "C" void ExtraBones_OnLoadFrame(const char* animationPath, s32 frame, Vec3s* table) {
    std::shared_ptr<ExtraAnimation> animation;
    if (animationPath != nullptr) {
        animation = LoadAnimation(StripOtr(animationPath), 0);
    }
    if (animation == nullptr) {
        sTables.erase(table);
        return;
    }
    FrameTable& target = sTables[table];
    s32 index = frame < 0 ? 0 : (frame >= animation->frameCount ? animation->frameCount - 1 : frame);
    target.hasData = true;
    target.rotations.resize(animation->boneCount);
    for (size_t bone = 0; bone < animation->boneCount; bone++) {
        const s16* r = &animation->rotations[((size_t)index * animation->boneCount + bone) * 3];
        target.rotations[bone] = { r[0], r[1], r[2] };
    }
}

extern "C" void ExtraBones_OnCopy(Vec3s* dest, Vec3s* src) {
    auto found = sTables.find(src);
    if (found == sTables.end()) {
        sTables.erase(dest);
        return;
    }
    sTables[dest] = found->second;
}

extern "C" void ExtraBones_OnInterp(Vec3s* dest, Vec3s* base, Vec3s* mod, f32 weight) {
    auto baseFound = sTables.find(base);
    auto modFound = sTables.find(mod);
    bool baseData = baseFound != sTables.end() && baseFound->second.hasData;
    bool modData = modFound != sTables.end() && modFound->second.hasData;
    if (!baseData && !modData) {
        sTables.erase(dest);
        return;
    }
    // A side without data holds the bones' resting pose.
    std::shared_ptr<ExtraSkeleton> extras = TableSkeleton(dest);
    if (extras == nullptr) {
        extras = TableSkeleton(base);
    }
    if (extras == nullptr) {
        extras = TableSkeleton(mod);
    }
    const std::vector<Vec3s> none;
    const std::vector<Vec3s>& a = baseData ? baseFound->second.rotations : none;
    const std::vector<Vec3s>& b = modData ? modFound->second.rotations : none;
    size_t count = std::max(a.size(), b.size());
    std::vector<Vec3s> result(count);
    for (size_t bone = 0; bone < count; bone++) {
        Vec3s from = bone < a.size() ? a[bone] : Rest(extras, bone);
        Vec3s to = bone < b.size() ? b[bone] : Rest(extras, bone);
        result[bone] = { LerpAngle(from.x, to.x, weight), LerpAngle(from.y, to.y, weight),
                         LerpAngle(from.z, to.z, weight) };
    }
    FrameTable& target = sTables[dest];
    target.hasData = true;
    target.rotations = std::move(result);
}

extern "C" void ExtraBones_OnCopyUsingMap(Vec3s* dest, Vec3s* src, u8* limbCopyMap, s32 vecCount,
                                          s32 inverted) {
    auto srcFound = sTables.find(src);
    std::shared_ptr<ExtraSkeleton> extras = TableSkeleton(dest);
    if (extras == nullptr) {
        extras = TableSkeleton(src);
    }
    if (extras == nullptr) {
        return;
    }
    FrameTable& target = sTables[dest];
    size_t count = extras->bones.size();
    const FrameTable* from = srcFound != sTables.end() ? &srcFound->second : nullptr;
    if (!target.hasData) {
        target.rotations.clear();
    }
    for (size_t bone = target.rotations.size(); bone < count; bone++) {
        target.rotations.push_back(extras->bones[bone].rest);
    }
    bool any = target.hasData;
    for (size_t bone = 0; bone < count; bone++) {
        s32 entry = GameAncestor(*extras, bone) + 1; // the map is indexed like the joint table
        bool copy = entry < vecCount && (limbCopyMap[entry] != 0) != (inverted != 0);
        if (!copy) {
            continue;
        }
        bool srcData = from != nullptr && from->hasData && bone < from->rotations.size();
        target.rotations[bone] = srcData ? from->rotations[bone] : extras->bones[bone].rest;
        any = any || srcData;
    }
    target.hasData = any;
}

extern "C" void ExtraBones_SetMatrices(Mtx* extraMatrices) {
    if (!sDraws.empty()) {
        sDraws.back().matrices = extraMatrices;
    }
}

extern "C" void ExtraBones_DrawChildren(PlayState* play, void** skeleton, s32 limb, Gfx** gfx) {
    if (sDraws.empty()) {
        return;
    }
    const BoneDrawState& state = sDraws.back();
    if (state.skeleton != skeleton || state.extras == nullptr || state.matrices == nullptr) {
        return;
    }
    // Rigid skeletons have no slot table of their own: record each limb's matrix in ours.
    if (state.limbMatrices != nullptr && limb >= 0 && limb < state.gameLimbs) {
        Matrix_ToMtx(&state.limbMatrices[limb]);
    }
    for (size_t bone = 0; bone < state.extras->bones.size(); bone++) {
        if (state.extras->bones[bone].parent == limb) {
            DrawBone(play, state, bone, gfx);
        }
    }
}

namespace {

// Skeletons whose <skeleton>_blend has been read, and the vertex resources it registered
// (kept loaded so the registered addresses stay valid).
std::unordered_map<std::string, std::vector<std::shared_ptr<Ship::IResource>>> sBlendSkeletons;

// Registers a skeleton's blended vertices with the interpreter: XBL1, u32 resource count, then per
// vertex resource its path, u32 entry count and entries (u16 vertex, u16 second bone's matrix
// slot, u8 weight /255, pad, s16 position[3] in that bone's space).
void LoadBlends(const std::string& skeletonPath) {
    if (sBlendSkeletons.contains(skeletonPath)) {
        return;
    }
    auto& kept = sBlendSkeletons[skeletonPath];
    auto data = ReadBlob(skeletonPath + "_blend");
    if (data.size() < 8 || std::memcmp(data.data(), "XBL1", 4) != 0) {
        return;
    }
    auto manager = Ship::Context::GetRawInstance()->GetResourceManager();
    Reader reader(data);
    reader.Read<uint32_t>();
    uint32_t resources = reader.Read<uint32_t>();
    for (uint32_t r = 0; r < resources && reader.Ok(); r++) {
        std::string path = StripOtr(reader.ReadString());
        uint32_t count = reader.Read<uint32_t>();
        if (!reader.Has((size_t)count * 12)) {
            return;
        }
        std::shared_ptr<Ship::IResource> vertices;
        if (manager->GetArchiveManager()->HasFile(path)) {
            vertices = manager->LoadResource(path);
        }
        size_t vertexCount = vertices != nullptr ? vertices->GetPointerSize() / sizeof(Fast::F3DVtx) : 0;
        std::vector<Fast::VertexBlend> blends(vertexCount);
        for (uint32_t i = 0; i < count; i++) {
            uint16_t index = reader.Read<uint16_t>();
            Fast::VertexBlend blend;
            blend.slot = reader.Read<uint16_t>();
            blend.weight = reader.Read<uint8_t>();
            reader.Read<uint8_t>();
            blend.pos[0] = reader.Read<int16_t>();
            blend.pos[1] = reader.Read<int16_t>();
            blend.pos[2] = reader.Read<int16_t>();
            if (index < blends.size()) {
                blends[index] = blend;
            }
        }
        if (vertexCount != 0 && vertices->GetRawPointer() != nullptr) {
            Fast::RegisterVertexBlends(vertices->GetRawPointer(), std::move(blends));
            kept.push_back(vertices);
        }
    }
}

} // namespace

extern "C" void ExtraBones_RegisterSkin(Skin* skin) {
    if (skin == nullptr || skin->skeletonHeader == nullptr || skin->vtxTable == nullptr) {
        return;
    }
    SkinLimb** skeleton = (SkinLimb**)Lib_SegmentedToVirtual(skin->skeletonHeader->segment);
    for (s32 limb = 0; limb < skin->limbCount; limb++) {
        SkinLimbVtx* entry = &skin->vtxTable[limb];
        if (entry->buf[0] == nullptr) {
            continue;
        }
        SkinLimb* skinLimb = (SkinLimb*)Lib_SegmentedToVirtual(skeleton[limb]);
        auto* data = (SkinAnimatedLimbData*)Lib_SegmentedToVirtual(skinLimb->segment);
        auto* modifications = (SkinLimbModif*)Lib_SegmentedToVirtual(data->limbModifications);
        std::vector<std::vector<Fast::SkinInfluence>> perVertex(data->totalVtxCount);
        for (s32 m = 0; m < data->limbModifCount; m++) {
            SkinLimbModif* modification = &modifications[m];
            auto* vertices = (SkinVertex*)Lib_SegmentedToVirtual(modification->skinVertices);
            auto* transforms = (SkinTransformation*)Lib_SegmentedToVirtual(modification->limbTransformations);
            std::vector<Fast::SkinInfluence> influences;
            for (s32 t = 0; t < modification->transformCount; t++) {
                Fast::SkinInfluence influence;
                influence.slot = transforms[t].limbIndex;
                // A single transform always counts fully, as in Skin_ApplyLimbModifications.
                influence.weight = modification->transformCount == 1 ? 1.0f : transforms[t].scale * 0.01f;
                influence.pos[0] = transforms[t].x;
                influence.pos[1] = transforms[t].y;
                influence.pos[2] = transforms[t].z;
                if (influence.slot < skin->limbCount) {
                    influences.push_back(influence);
                }
            }
            for (s32 v = 0; v < modification->vtxCount; v++) {
                if (vertices[v].index < perVertex.size()) {
                    perVertex[vertices[v].index] = influences;
                }
            }
        }
        std::vector<uint32_t> starts{ 0 };
        std::vector<Fast::SkinInfluence> flat;
        for (auto& influences : perVertex) {
            flat.insert(flat.end(), influences.begin(), influences.end());
            starts.push_back((uint32_t)flat.size());
        }
        for (Vtx* buffer : entry->buf) {
            Fast::RegisterSkinVertices(buffer, starts, flat);
        }
    }
}

extern "C" void ExtraBones_UnregisterSkin(Skin* skin) {
    if (skin == nullptr || skin->vtxTable == nullptr) {
        return;
    }
    for (s32 limb = 0; limb < skin->limbCount; limb++) {
        for (Vtx* buffer : skin->vtxTable[limb].buf) {
            if (buffer != nullptr) {
                Fast::UnregisterSkinVertices(buffer);
            }
        }
    }
}

extern "C" void ExtraBones_RegisterSkelAnime(SkelAnime* skelAnime, const char* skeletonPath) {
    if (skeletonPath == nullptr) {
        sSkelAnimes.erase(skelAnime);
        return;
    }
    std::string path = StripOtr(skeletonPath);
    // Alternate-asset skeletons keep the vanilla path's extra bones.
    if (path.starts_with(Ship::IResource::gAltAssetPrefix)) {
        path = path.substr(Ship::IResource::gAltAssetPrefix.length());
    }
    sSkelAnimes[skelAnime] = path;
    LoadBlends(path);
}

extern "C" void ExtraBones_End(void) {
    if (!sDraws.empty()) {
        sDraws.pop_back();
    }
}
