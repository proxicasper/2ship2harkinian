#include "ExtraBones.h"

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

struct DrawState {
    void** skeleton;
    std::shared_ptr<ExtraSkeleton> extras;
    std::shared_ptr<ExtraAnimation> animation;
    f32 frame;
    Mtx* matrices;
};

std::unordered_map<std::string, std::shared_ptr<ExtraSkeleton>> sSkeletons;
std::unordered_map<std::string, std::shared_ptr<ExtraAnimation>> sAnimations;
std::vector<DrawState> sDraws;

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
    // Animation data made for a different set of extra bones is ignored.
    if (found->second != nullptr && found->second->boneCount != boneCount) {
        return nullptr;
    }
    return found->second;
}

// The skeleton's animation player drawn for `actor`: the one whose SkelAnime lives
// inside the actor (the lowest address, so Player's main body rather than its upper body).
const SOH::SkeletonPatchInfo* FindSkelAnime(void** skeleton, Actor* actor) {
    const SOH::SkeletonPatchInfo* best = nullptr;
    for (const auto& info : SOH::SkeletonPatcher::skeletons) {
        if (info.skelAnime == nullptr || info.skelAnime->skeleton != skeleton) {
            continue;
        }
        uintptr_t address = (uintptr_t)info.skelAnime;
        bool inside = actor != nullptr && address >= (uintptr_t)actor && address < (uintptr_t)actor + 0x4000;
        if (!inside) {
            continue;
        }
        if (best == nullptr || address < (uintptr_t)best->skelAnime) {
            best = &info;
        }
    }
    return best;
}

s16 LerpAngle(s16 from, s16 to, f32 weight) {
    return (s16)(from + (s16)(to - from) * weight);
}

Vec3s BoneRotation(const DrawState& state, size_t bone) {
    const ExtraBone& extra = state.extras->bones[bone];
    if (state.animation == nullptr) {
        return extra.rest;
    }
    const ExtraAnimation& animation = *state.animation;
    f32 frame = std::fmax(0.0f, state.frame);
    s32 first = (s32)frame;
    f32 weight = frame - first;
    if (first >= animation.frameCount) {
        first = animation.frameCount - 1;
        weight = 0.0f;
    }
    s32 second = first + 1 < animation.frameCount ? first + 1 : first;
    const s16* a = &animation.rotations[((size_t)first * animation.boneCount + bone) * 3];
    const s16* b = &animation.rotations[((size_t)second * animation.boneCount + bone) * 3];
    return { LerpAngle(a[0], b[0], weight), LerpAngle(a[1], b[1], weight), LerpAngle(a[2], b[2], weight) };
}

void DrawBone(PlayState* play, const DrawState& state, size_t bone) {
    const ExtraBone& extra = state.extras->bones[bone];
    Vec3f pos = { (f32)extra.pos.x, (f32)extra.pos.y, (f32)extra.pos.z };
    Vec3s rot = BoneRotation(state, bone);

    // Called from inside the skeleton's own OPEN_DISPS, so write to the list directly.
    Gfx*& opa = play->state.gfxCtx->polyOpa.p;
    Matrix_Push();
    Matrix_TranslateRotateZYX(&pos, &rot);
    // Every extra bone gets its matrix slot, so new meshes can use any of them.
    Mtx* matrix = &state.matrices[bone];
    Matrix_ToMtx(matrix);
    if (extra.displayList != nullptr) {
        gSPMatrix(opa++, matrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(opa++, extra.displayList);
    }
    for (size_t child = bone + 1; child < state.extras->bones.size(); child++) {
        if (state.extras->bones[child].parent == -(s16)(bone + 1)) {
            DrawBone(play, state, child);
        }
    }
    Matrix_Pop();
}

} // namespace

extern "C" s32 ExtraBones_Begin(void** skeleton, Actor* actor) {
    DrawState state = { skeleton, nullptr, nullptr, 0.0f, nullptr };
    const SOH::SkeletonPatchInfo* info = FindSkelAnime(skeleton, actor);
    if (info != nullptr) {
        state.extras = LoadSkeleton(info->vanillaSkeletonPath);
        void* animation = info->skelAnime->animation;
        if (state.extras != nullptr && animation != nullptr && ResourceMgr_OTRSigCheck((char*)animation)) {
            state.animation = LoadAnimation(StripOtr((const char*)animation), state.extras->bones.size());
            state.frame = info->skelAnime->curFrame;
        }
    }
    sDraws.push_back(state);
    return state.extras != nullptr ? (s32)state.extras->bones.size() : 0;
}

extern "C" void ExtraBones_SetMatrices(Mtx* extraMatrices) {
    if (!sDraws.empty()) {
        sDraws.back().matrices = extraMatrices;
    }
}

extern "C" void ExtraBones_DrawChildren(PlayState* play, void** skeleton, s32 limb) {
    if (sDraws.empty()) {
        return;
    }
    const DrawState& state = sDraws.back();
    if (state.skeleton != skeleton || state.extras == nullptr || state.matrices == nullptr) {
        return;
    }
    for (size_t bone = 0; bone < state.extras->bones.size(); bone++) {
        if (state.extras->bones[bone].parent == limb) {
            DrawBone(play, state, bone);
        }
    }
}

extern "C" void ExtraBones_End(void) {
    if (!sDraws.empty()) {
        sDraws.pop_back();
    }
}
