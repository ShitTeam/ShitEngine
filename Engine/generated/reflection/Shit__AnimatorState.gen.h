#pragma once

#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimatorState() {
    Shit::ReflectType("AnimatorState", sizeof(AnimatorState), "Shit::AnimatorState")
        .Field("name",
            &Shit::AnimatorState::name, "std::string")
        .Field("assetPath",
            &Shit::AnimatorState::assetPath, "std::string")
        .Meta(Shit::FieldMeta{.assetType = AssetType::Animation})
        .Field("isEntry",
            &Shit::AnimatorState::isEntry, "bool")
        .Field("graphX",
            &Shit::AnimatorState::graphX, "float")
        .Field("graphY",
            &Shit::AnimatorState::graphY, "float")
        .Factory<AnimatorState>()
        .Register<AnimatorState>();
    return true;
}

} // namespace Shit
