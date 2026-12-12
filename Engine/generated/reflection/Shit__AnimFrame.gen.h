#pragma once

#include <ShitEngine/Animation/AnimationClip.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimFrame() {
    Shit::ReflectType("AnimFrame", sizeof(AnimFrame), "Shit::AnimFrame")
        .Field("texturePath",
            &Shit::AnimFrame::texturePath, "std::string")
        .Field("rect",
            &Shit::AnimFrame::rect, "Rect")
        .Factory<AnimFrame>()
        .Register<AnimFrame>();
    return true;
}

} // namespace Shit
