#pragma once

#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimatorParameter() {
    Shit::ReflectType("AnimatorParameter", sizeof(AnimatorParameter), "Shit::AnimatorParameter")
        .Field("name",
            &Shit::AnimatorParameter::name, "std::string")
        .Field("type",
            &Shit::AnimatorParameter::type, "AnimatorParamType")
        .Field("floatValue",
            &Shit::AnimatorParameter::floatValue, "float")
        .Field("boolValue",
            &Shit::AnimatorParameter::boolValue, "bool")
        .Factory<AnimatorParameter>()
        .Register<AnimatorParameter>();
    return true;
}

} // namespace Shit
