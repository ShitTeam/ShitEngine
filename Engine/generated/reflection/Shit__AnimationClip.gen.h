#pragma once

#include <ShitEngine/Animation/AnimationClip.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimationClip() {
    Shit::ReflectType("AnimationClip", sizeof(AnimationClip), "Shit::AnimationClip")
        .Field("name",
            &Shit::AnimationClip::name, "std::string")
        .Field("texturePath",
            &Shit::AnimationClip::texturePath, "std::string")
        .Field("rows",
            &Shit::AnimationClip::rows, "int")
        .Field("cols",
            &Shit::AnimationClip::cols, "int")
        .Field("frameWidth",
            &Shit::AnimationClip::frameWidth, "float")
        .Field("frameHeight",
            &Shit::AnimationClip::frameHeight, "float")
        .Field("margin",
            &Shit::AnimationClip::margin, "float")
        .Field("spacing",
            &Shit::AnimationClip::spacing, "float")
        .Field("duration",
            &Shit::AnimationClip::duration, "float")
        .Field("loop",
            &Shit::AnimationClip::loop, "bool")
        .Field("isDefault",
            &Shit::AnimationClip::isDefault, "bool")
        .Field("frames",
            &Shit::AnimationClip::frames, "std::vector<int>")
        .Field("frameDurations",
            &Shit::AnimationClip::frameDurations, "std::vector<float>")
        .Field("frameSprites",
            &Shit::AnimationClip::frameSprites, "std::vector<AnimFrame>")
        .Factory<AnimationClip>()
        .Register<AnimationClip>();
    return true;
}

} // namespace Shit
