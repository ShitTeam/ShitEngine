#pragma once

#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimatorTransition() {
    Shit::ReflectType("AnimatorTransition", sizeof(AnimatorTransition), "Shit::AnimatorTransition")
        .Field("fromState",
            &Shit::AnimatorTransition::fromState, "int")
        .Field("toState",
            &Shit::AnimatorTransition::toState, "int")
        .Field("conditions",
            &Shit::AnimatorTransition::conditions, "int")
        .Field("exitTime",
            &Shit::AnimatorTransition::exitTime, "float")
        .Factory<AnimatorTransition>()
        .Register<AnimatorTransition>();
    return true;
}

} // namespace Shit
